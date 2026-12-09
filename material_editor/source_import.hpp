#pragma once
// Legacy script.json import is deliberately separate from the compiled editor.
// Import has no output-path dependency and never writes to disk.
#include "source_pack.hpp"
#include "albedo_layers.hpp"
#include "editor_image.hpp"
#include "native_mat.hpp"
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace editor_import {
using editor_source::Document;
namespace fs=std::filesystem;

struct Issue {
    int materialIndex=-1; // -1 is a pack-level problem
    std::string material;
    std::string field;
    std::string message;
};
struct Result {
    Document metadata;
    std::map<std::string,std::shared_ptr<const editor_images::Image>> images;
    std::set<std::string> missingImages;
    std::vector<Issue> issues;
    size_t successfulMaterials=0;
};

inline editor_images::Role imageRole(const std::string &key) {
    if(key=="albedo_map"||key=="albedo_map2")
        return editor_images::Role::Albedo;
    if(key=="emissive_map"||key=="matcap_map"||key=="environment_map")
        return editor_images::Role::Color;
    if(key=="displacement_map")return editor_images::Role::Height;
    return editor_images::Role::Data;
}

inline Result compile(const Document &source,const fs::path &script,
                      const NativeMatSource &assets) {
    if(!source.is_object()||!source.contains("materials")||
       !source["materials"].is_array())
        throw std::runtime_error("Invalid source pack: missing materials array.");
    Result out;
    out.metadata=editor_source::newCompiledPack();
    for(const char *field:{"name","description","comment"}) {
        if(source.contains(field)&&source[field].is_string())
            out.metadata[field]=source[field];
        else if(std::string(field)!="comment" && source.contains(field))
            out.issues.push_back({-1,"Pack",field,"Expected a text value."});
    }
    // Source-pack defaults are resolved into each material; they do not
    // become a second editing mode in the resulting metadata.
    const fs::path base=script.parent_path();
    std::map<std::pair<std::string,int>,std::string> converted;
    std::set<std::string> usedNames;
    auto convert=[&](const std::string &sourceName,const std::string &key,
                     const std::string &targetName,int index,
                     const std::string &label)->std::string {
        // Reserve a stable pack-local reference even on errors so the
        // document remains editable; no output files are created here.
        auto name=targetName;
        for(int suffix=2;usedNames.count(editor_source::lowerAscii(name));++suffix)
            name=fs::u8path(targetName).stem().u8string()+"-"+std::to_string(suffix)+".png";
        usedNames.insert(editor_source::lowerAscii(name));
        try {
            if(sourceName.empty())throw std::runtime_error("Image filename is empty.");
            fs::path input=fs::u8path(sourceName);
            if(input.is_relative())input=base/input;
            input=fs::absolute(input).lexically_normal();
            const auto cacheKey=std::make_pair(
                editor_source::lowerAscii(input.generic_u8string()),
                static_cast<int>(imageRole(key)));
            const auto known=converted.find(cacheKey);
            if(known!=converted.end())return known->second;
            auto staged=std::make_shared<const editor_images::Image>(
                editor_images::load(input,imageRole(key),false));
            out.images.emplace(name,std::move(staged));
            converted.emplace(cacheKey,name);
        } catch(const std::exception &e) {
            out.missingImages.insert(name);
            out.issues.push_back({index,label,key,
                "Could not load '"+sourceName+"': "+e.what()});
        }
        return name;
    };
    if(source.contains("environment_map")) {
        if(source["environment_map"].is_string()) {
            out.metadata["environment_map"]=convert(
                source["environment_map"].get<std::string>(),
                "environment_map","environment.png",-1,"Pack");
        } else out.issues.push_back(
            {-1,"Pack","environment_map","Expected an image filename."});
    }
    if(source.contains("images")) {
        if(!source["images"].is_array())out.issues.push_back(
            {-1,"Pack","images","Image registry must be an array."});
        else {
            out.metadata["images"]=Document::array();
            std::set<int> ids;
            for(const auto &image:source["images"]) {
                if(!image.is_object()||!image.contains("id")||
                   !image["id"].is_number_integer()||!image.contains("file")||
                   !image["file"].is_string()) {
                    out.issues.push_back({-1,"Pack","images",
                        "Invalid registered image (expected id and file)."});
                    continue;
                }
                const auto id=image["id"].get<std::int64_t>();
                if(id<0||id>65535||!ids.insert(int(id)).second) {
                    out.issues.push_back({-1,"Pack","images",
                        "Duplicate or invalid registered image ID."});
                    continue;
                }
                const std::string ref=convert(
                    image["file"].get<std::string>(),"albedo_map",
                    "image_"+std::to_string(id)+".png",-1,"Pack image "+std::to_string(id));
                out.metadata["images"].push_back({{"id",id},{"file",ref}});
            }
        }
    }
    const char *imageFields[]={
        "albedo_map","albedo_map2","emissive_map","normal_map","normal_map2",
        "surface_map","matcap_map","matcap_surface_map",
        "clearcoat_surface_map","clearcoat_normal_map",
        "displacement_map","reflection_surface_map"
    };
    size_t index=0;
    for(const auto &raw:source["materials"]) {
        const int slot=static_cast<int>(index++);
        std::string label="Material "+std::to_string(index);
        Document mat=Document::object();
        if(raw.is_object()) {
            if(raw.contains("name")&&raw["name"].is_string())
                label=raw["name"].get<std::string>();
            else out.issues.push_back({slot,label,"name",
                "Material name is missing or not text."});
            try {mat=editor_source::effectiveMaterial(
                    source,raw,editor_source::Kind::Source);}
            catch(const std::exception &e) {
                out.issues.push_back({slot,label,"defaults",e.what()});
                mat=raw;
            }
        } else out.issues.push_back(
            {slot,label,"material","Expected a material object."});
        if(label.empty())label="Material "+std::to_string(index);
        // Preserve the entry even when invalid; give it a unique editable name.
        const std::string sourceLabel=label;
        const auto lower=editor_source::lowerAscii(label);
        if(lower.empty()||usedNames.count("material:"+lower)||
           label.find_first_of("<>:\"/\\|?*")!=std::string::npos) {
            label="imported_material_"+std::to_string(index);
            out.issues.push_back({slot,label,"name",
                "Invalid or duplicate material name '"+sourceLabel+"'."});
        }
        usedNames.insert("material:"+editor_source::lowerAscii(label));
        mat["name"]=label;
        mat.erase("use_original_albedo");
        // Compile replacement tuples into {name,cel} and generate signatures
        // independently for each material, without aborting the rest.
        mat["replaces"]=Document::array();
        mat["replaces_signatures"]=Document::array();
        bool replacementError=false;
        std::set<std::string> signatures;
        if(!raw.is_object()||!raw.contains("replaces")||
           !raw["replaces"].is_array()||raw["replaces"].empty()) {
            replacementError=true;
            out.issues.push_back({slot,label,"replaces","No MAT replacements defined."});
        } else {
            for(const auto &entry:raw["replaces"]) {
                editor_source::MatReplacement replacement;
                if(!editor_source::readMatReplacement(
                        entry,editor_source::Kind::Source,replacement)||
                   replacement.name.empty()) {
                    replacementError=true;
                    out.issues.push_back({slot,label,"replaces","Invalid MAT replacement."});
                    continue;
                }
                mat["replaces"].push_back(
                    {{"name",replacement.name},{"cel",replacement.cel}});
                std::vector<std::string> hashes;
                std::string error;
                if(!assets.signatures(replacement.name,replacement.cel,hashes,error)) {
                    replacementError=true;
                    out.issues.push_back({slot,label,"replaces",
                        replacement.name+": "+error});
                } else signatures.insert(hashes.begin(),hashes.end());
            }
        }
        if(mat["replaces"].empty())
            mat["replaces"].push_back({{"name",""},{"cel",0}});
        if(!replacementError)
            for(const auto &hash:signatures)
                mat["replaces_signatures"].push_back(hash);
        for(const char *field:imageFields) {
            if(!mat.contains(field))continue;
            if(!mat[field].is_string()) {
                out.issues.push_back({slot,label,field,"Expected an image filename."});
                mat.erase(field);
                continue;
            }
            // Unique names use an index, not an unchecked user filename.
            const std::string target="import_"+std::to_string(index)+
                "_"+field+".png";
            mat[field]=convert(mat[field].get<std::string>(),field,
                               target,slot,label);
        }
        try {
            editor_albedo::read(mat);
        } catch(const std::exception &e) {
            out.issues.push_back({slot,label,"albedo layers",e.what()});
        }
        if(mat.contains("keep_albedo")) {
            if(!mat["keep_albedo"].is_boolean()) {
                out.issues.push_back({slot,label,"keep_albedo",
                    "Expected a true/false value."});
                mat.erase("keep_albedo");
            } else if(mat["keep_albedo"]==true&&mat.contains("albedo_map"))
                out.issues.push_back({slot,label,"albedo_map",
                    "Albedo map conflicts with Keep original MAT albedo."});
        }
        out.metadata["materials"].push_back(std::move(mat));
        if(!replacementError)++out.successfulMaterials;
    }
    return out;
}
} // namespace editor_import
