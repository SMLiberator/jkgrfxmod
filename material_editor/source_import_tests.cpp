#include "source_import.hpp"
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs=std::filesystem;
using editor_source::Document;
void require(bool success,const char *message) {
    if(!success)throw std::runtime_error(message);
}
int main() {
    const auto temporary=fs::temp_directory_path()/
        ("jkgm_script_import_"+std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    struct Cleanup {
        fs::path path;
        ~Cleanup(){std::error_code ec;fs::remove_all(path,ec);}
    } cleanup{temporary};
    try {
        fs::create_directories(temporary);
        const std::array<std::uint8_t,16> pixels={
            255,255,255,128, 255,0,0,255,
            0,255,0,0, 255,255,255,255
        };
        const auto image=editor_images::fromRGBA(
            pixels.data(),2,2,4,editor_images::Role::Albedo,true);
        const auto png=editor_images::png(image);
        {
            std::ofstream out(temporary/"shared.png",std::ios::binary);
            out.write(reinterpret_cast<const char *>(png.data()),
                      static_cast<std::streamsize>(png.size()));
        }
        Document source={
            {"name","Imported pack"},{"description","Sample"},
            {"roughness",0.3},{"emissive_factor",{2,1,0}},
            {"matcap_lighting_influence",0.6},
            {"materials",Document::array({
                {{"name","one"},{"replaces",Document::array({"mat/one.mat"})},
                 {"albedo_map","shared.png"}},
                {{"name","two"},{"replaces",Document::array({"mat/two.mat"})},
                 {"matcap_lighting_influence",0.2},
                 {"albedo_map","shared.png"},
                 {"albedo_map2","shared.png"},
                 {"albedo_mapping","world_planar"},
                 {"albedo_scale",4},
                 {"albedo_mapping2","local_planar"},
                 {"albedo_scale2",{0.2,0.1}},
                 {"albedo_factor2",{1,0.5,1,0.4}},
                 {"albedo_blend2","mix"}},
                {{"name","broken"},{"replaces",Document::array({"mat/missing.mat"})},
                 {"albedo_map","missing.png"}}
            })}
        };
        NativeMatSource assets;
        auto result=editor_import::compile(source,temporary/"script.json",assets);
        require(result.metadata["materials"].size()==3,
                "Failed material must not abort or disappear");
        require(result.metadata["name"]=="Imported pack",
                "Pack name lost");
        const auto &a=result.metadata["materials"][0];
        const auto &b=result.metadata["materials"][1];
        require(a["roughness"]==0.3&&b["emissive_factor"]==
                Document::array({2,1,0}),"Source defaults not resolved");
        require(!a.contains("matcap_lighting_influence")&&
                b["matcap_lighting_influence"]==0.2,
                "Import must preserve local MatCap lighting while matching legacy defaults");
        require(a["replaces"][0]["name"]=="mat/one.mat"&&
                a["replaces"][0]["cel"]==0,"Source MAT not compiled");
        const auto one=a["albedo_map"].get<std::string>();
        require(one==b["albedo_map"].get<std::string>()&&
                one==b["albedo_map2"].get<std::string>(),
                "Repeated source PNG should be deduplicated across albedo layers");
        require(b["albedo_mapping"]=="world_planar"&&
                b["albedo_mapping2"]=="local_planar"&&
                b["albedo_scale"]==4&&b["albedo_blend2"]=="mix",
                "Independent source albedo mapping/blend properties must survive import");
        require(result.images.size()==1,
                "One shared source PNG must be staged just once");
        require(result.images.at(one)->premultiplied,
                "Imported color texture should be premultiplied");
        require(result.missingImages.size()==1,
                "Missing imported PNG must be flagged");
        require(result.issues.size()>=4,
                "Missing MAT and PNG diagnostics were not collected");
        require(!fs::exists(temporary/fs::u8path(one)),
                "Import must not write PNGs to disk");

        // The compiled document is independent of the source. Repairs can
        // be made in the normal editor, then signature refresh occurs on Save.
        result.metadata["materials"][2].erase("albedo_map");
        require(source["materials"][2]["albedo_map"]=="missing.png",
                "Source JSON must remain untouched");
        std::cout<<"Source import tests passed\n";
        return 0;
    } catch(const std::exception &e) {
        std::cerr<<"Source import tests failed: "<<e.what()<<"\n";
        return 1;
    }
}
