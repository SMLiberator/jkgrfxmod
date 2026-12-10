#pragma once
#include "grading.hpp"
#include "common/json_incl.hpp"
#include <string>
#include <limits>
namespace grading {
using Json=nlohmann::json;
// Fingerprint the decoded LUT, independent of PNG compression and metadata.
// The companion is never silently applied to a changed external LUT.
inline std::string lutFingerprint(jkgm::color_lut_data const& lut,int bits){
    uint64_t h=14695981039346656037ULL;
    auto byte=[&](uint8_t v){h^=v;h*=1099511628211ULL;};
    byte(uint8_t(lut.size));byte(uint8_t(bits));
    for(auto v:lut.rgba){byte(uint8_t(v>>8));byte(uint8_t(v));}
    std::string s(16,'0');char const* digits="0123456789abcdef";
    for(int i=15;i>=0;--i){s[i]=digits[h&15];h>>=4;}return s;
}
inline std::string encodeBase(jkgm::color_lut_data const& base){
    char const* digits="0123456789abcdef";std::string out;
    out.reserve(size_t(base.size)*base.size*base.size*12);
    for(size_t i=0;i<base.rgba.size();i+=4)for(int k=0;k<3;++k){
        auto v=base.rgba[i+k];for(int shift=12;shift>=0;shift-=4)out+=digits[(v>>shift)&15];
    }
    return out;
}
inline jkgm::color_lut_data decodeBase(int n,std::string const& s){
    if(n<2||n>128||s.size()!=size_t(n)*n*n*12)throw std::runtime_error("Invalid project base LUT.");
    auto out=identity(n);size_t p=0;
    for(size_t i=0;i<out.rgba.size();i+=4)for(int k=0;k<3;++k){
        unsigned v=0;
        for(int j=0;j<4;++j){char c=s[p++];unsigned d=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:99;
            if(d>15)throw std::runtime_error("Invalid project base sample.");v=(v<<4)|d;}
        out.rgba[i+k]=uint16_t(v);
    }
    return out;
}
inline Json projectJson(Document const& d,jkgm::color_lut_data const& baked){
    auto const& a=d.adjustments;
    Json wheels=Json::array();
    for(auto const& w:a.wheels)wheels.push_back({{"hue",w.hue},{"strength",w.strength},{"luminance",w.luminance}});
    return Json{{"format","jkgm-color-grading"},{"version",2},{"resolution",d.resolution},{"bits",d.bits},
        {"baked_fingerprint",lutFingerprint(baked,d.bits)},
        {"base_size",d.base().size},{"base_rgb16_hex",encodeBase(d.base())},
        {"adjustments",{{"intensity",a.intensity},{"wheels",wheels},{"brightness",a.brightness},{"contrast",a.contrast},{"saturation",a.saturation},
        {"vibrance",a.vibrance},{"temperature",a.temperature},{"tint",a.tint},
        {"lift",a.lift},{"gamma",a.gamma},{"gain",a.gain},{"curves",a.curves},{"smooth_curves",a.smoothCurves}}}};
}
inline float checked(float v,float lo,float hi){
    if(!std::isfinite(v)||v<lo||v>hi)throw std::runtime_error("Project adjustment out of range.");
    return v;
}
inline Document loadProject(Json const& j,jkgm::color_lut_data const& baked,int bits){
    int version=j.at("version").get<int>();
    if(j.at("format")!="jkgm-color-grading"||(version!=1&&version!=2))throw std::runtime_error("Unrecognized grading project.");
    if(j.at("baked_fingerprint")!=lutFingerprint(baked,bits))throw std::runtime_error("Project does not match the LUT on disk (possibly edited externally). Move the JSON aside to open the baked LUT.");
    Document d;d.resolution=j.at("resolution").get<int>();d.bits=j.at("bits").get<int>();
    if(d.resolution!=baked.size||d.bits!=bits)throw std::runtime_error("Project output settings do not match LUT.");
    d.setBase(decodeBase(j.at("base_size").get<int>(),j.at("base_rgb16_hex").get<std::string>()));
    auto const& a=j.at("adjustments");auto& v=d.adjustments;
    if(version>=2){
        v.intensity=checked(a.at("intensity").get<float>(),0,1);
        auto const& wheels=a.at("wheels");
        if(!wheels.is_array()||wheels.size()!=3)throw std::runtime_error("Invalid color wheels.");
        for(int i=0;i<3;++i){
            auto const& w=wheels.at(i);
            v.wheels[i]={checked(w.at("hue").get<float>(),0,1),
                         checked(w.at("strength").get<float>(),0,1),
                         checked(w.at("luminance").get<float>(),-.25f,.25f)};
        }
    }
    v.brightness=checked(a.at("brightness").get<float>(),-.5f,.5f);
    v.contrast=checked(a.at("contrast").get<float>(),0,2);
    v.saturation=checked(a.at("saturation").get<float>(),0,2);
    v.vibrance=checked(a.at("vibrance").get<float>(),-1,1);
    v.temperature=checked(a.at("temperature").get<float>(),-1,1);
    v.tint=checked(a.at("tint").get<float>(),-1,1);
    v.lift=a.at("lift").get<RGB>();v.gamma=a.at("gamma").get<RGB>();v.gain=a.at("gain").get<RGB>();
    for(int k=0;k<3;++k){checked(v.lift[k],-.5f,.5f);checked(v.gamma[k],.1f,3);checked(v.gain[k],0,2);}
    v.curves=a.at("curves").get<std::array<Curve,4>>();v.smoothCurves=a.at("smooth_curves").get<std::array<bool,4>>();
    for(auto const& c:v.curves){
        if(c.size()<2||c.size()>32)throw std::runtime_error("Invalid project curve.");
        float last=-1;
        for(auto p:c){checked(p[0],0,1);checked(p[1],0,1);if(p[0]<=last)throw std::runtime_error("Unsorted project curve.");last=p[0];}
    }
    d.accept(baked);return d;
}
}
