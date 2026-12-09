#pragma once
// Metadata-compatible authored albedo layer controls. Matches the parser and
// sampling conventions in experimental/common/albedo_layer_metadata.hpp.
#include "source_pack.hpp"
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>

namespace editor_albedo {
using editor_source::Document;
struct Layers {
    int primaryMapping=0, secondaryMapping=0, blend=0;
    std::array<float,2> primaryScale{1,1},primaryOffset{0,0};
    std::array<float,2> secondaryScale{1,1},secondaryOffset{0,0};
    std::array<float,2> secondaryScroll{0,0};
    std::array<float,4> secondaryFactor{1,1,1,1};
    bool secondaryEnabled=false;
};
inline float finite(const Document &value,const char *key) {
    if(!value.is_number())throw std::runtime_error(
        std::string("Invalid albedo layer property: ")+key);
    const double n=value.get<double>();
    if(!std::isfinite(n)||n>3.402823466e38||n<-3.402823466e38)
        throw std::runtime_error(std::string("Invalid albedo layer property: ")+key);
    return float(n);
}
inline std::array<float,2> pair(const Document &mat,const char *key,
                                std::array<float,2> fallback,bool scalar) {
    if(!mat.contains(key))return fallback;
    const auto &value=mat[key];
    if(scalar&&value.is_number()) {
        const float n=finite(value,key);
        return {n,n};
    }
    if(!value.is_array()||value.size()!=2)
        throw std::runtime_error(std::string("Invalid albedo layer property: ")+key);
    return {finite(value[0],key),finite(value[1],key)};
}
inline int choice(const Document &mat,const char *key,
                  const std::array<const char*,4> &values,int count) {
    if(!mat.contains(key))return 0;
    if(!mat[key].is_string())
        throw std::runtime_error(std::string("Invalid albedo layer property: ")+key);
    const std::string v=mat[key].get<std::string>();
    for(int i=0;i<count;++i)if(v==values[i])return i;
    throw std::runtime_error(std::string("Invalid albedo layer property: ")+key);
}
inline Layers read(const Document &mat) {
    Layers out;
    static constexpr std::array<const char*,4> mappings={{
        "uv","world_planar","local_planar",nullptr}};
    static constexpr std::array<const char*,4> blends={{
        "multiply","detail","add","mix"}};
    out.primaryMapping=choice(mat,"albedo_mapping",mappings,3);
    out.secondaryMapping=choice(mat,"albedo_mapping2",mappings,3);
    out.blend=choice(mat,"albedo_blend2",blends,4);
    out.primaryScale=pair(mat,"albedo_scale",{1,1},true);
    out.primaryOffset=pair(mat,"albedo_offset",{0,0},false);
    out.secondaryScale=pair(mat,"albedo_scale2",{1,1},true);
    out.secondaryOffset=pair(mat,"albedo_offset2",{0,0},false);
    out.secondaryScroll=pair(mat,"albedo_scroll2",{0,0},false);
    if(mat.contains("albedo_map2")) {
        if(!mat["albedo_map2"].is_string()||
           mat["albedo_map2"].get<std::string>().empty())
            throw std::runtime_error("Invalid albedo layer property: albedo_map2");
        out.secondaryEnabled=true;
    }
    if(mat.contains("albedo_factor2")) {
        const auto &v=mat["albedo_factor2"];
        if(!v.is_array()||v.size()!=4)
            throw std::runtime_error("Invalid albedo layer property: albedo_factor2");
        for(int i=0;i<4;++i)
            out.secondaryFactor[i]=finite(v[i],"albedo_factor2");
        if(out.secondaryFactor[0]<0||out.secondaryFactor[1]<0||
           out.secondaryFactor[2]<0||out.secondaryFactor[3]<0||
           out.secondaryFactor[3]>1)
            throw std::runtime_error("Invalid albedo layer property: albedo_factor2");
    }
    return out;
}
} // namespace editor_albedo
