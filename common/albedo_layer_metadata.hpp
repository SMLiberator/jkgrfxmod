#pragma once
// Shared validation for script.json compilation and metadata.json loading.
#include "material.hpp"
#include <cmath>
#include <stdexcept>
#include <string>

namespace jkgm {
template<class Json>
void read_albedo_layer_metadata(Json const &doc,material &out) {
    auto fail=[](char const *key) {
        throw std::runtime_error(std::string("Invalid albedo layer property: ")+key);
    };
    auto number=[&](Json const &v,char const *key) {
        if(!v.is_number())fail(key);
        float const n=static_cast<float>(v);
        if(!std::isfinite(n))fail(key);
        return n;
    };
    auto vector2=[&](char const *key,point<2,float> &value,bool scalar) {
        if(!doc.contains(key))return;
        auto const &v=doc[key];
        if(scalar && v.is_number()) {
            float const n=number(v,key);
            value=make_point(n,n);
            return;
        }
        if(!v.is_array() || v.size()!=2)fail(key);
        value=make_point(number(v[0],key),number(v[1],key));
    };
    auto mapping=[&](char const *key,material_albedo_mapping &value) {
        if(!doc.contains(key))return;
        auto const &v=doc[key];
        if(!v.is_string())fail(key);
        auto const s=static_cast<std::string>(v);
        if(s=="uv")value=material_albedo_mapping::uv;
        else if(s=="world_planar")value=material_albedo_mapping::world_planar;
        else if(s=="local_planar")value=material_albedo_mapping::local_planar;
        else fail(key);
    };
    mapping("albedo_mapping",out.albedo_mapping);
    mapping("albedo_mapping2",out.albedo_mapping2);
    vector2("albedo_scale",out.albedo_scale,true);
    vector2("albedo_scale2",out.albedo_scale2,true);
    vector2("albedo_offset",out.albedo_offset,false);
    vector2("albedo_offset2",out.albedo_offset2,false);
    vector2("albedo_scroll2",out.albedo_scroll2,false);
    if(doc.contains("albedo_map2") &&
       (!doc["albedo_map2"].is_string() ||
        static_cast<std::string>(doc["albedo_map2"]).empty()))fail("albedo_map2");
    if(doc.contains("albedo_factor2")) {
        auto const &v=doc["albedo_factor2"];
        if(!v.is_array() || v.size()!=4)fail("albedo_factor2");
        float const r=number(v[0],"albedo_factor2"),g=number(v[1],"albedo_factor2"),
                    b=number(v[2],"albedo_factor2"),a=number(v[3],"albedo_factor2");
        if(r<0.0f || g<0.0f || b<0.0f || a<0.0f || a>1.0f)
            fail("albedo_factor2");
        out.albedo_factor2=color(r,g,b,a);
    }
    if(doc.contains("albedo_blend2")) {
        auto const &v=doc["albedo_blend2"];
        if(!v.is_string())fail("albedo_blend2");
        auto const s=static_cast<std::string>(v);
        if(s=="multiply")out.albedo_blend2=material_albedo_blend::multiply;
        else if(s=="detail")out.albedo_blend2=material_albedo_blend::detail;
        else if(s=="add")out.albedo_blend2=material_albedo_blend::add;
        else if(s=="mix")out.albedo_blend2=material_albedo_blend::mix;
        else fail("albedo_blend2");
    }
}
} // namespace jkgm
