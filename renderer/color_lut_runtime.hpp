#pragma once
#include "color_lut.hpp"
#include "animated.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <mutex>
#include <string>
#include <utility>

namespace jkgm {
inline std::string normalize_color_lut_name(std::string name) {
    if(name.empty()||name.size()>63)return {};
    for(char& c:name) {
        if(c>='A'&&c<='Z')c=char(c-'A'+'a');
        if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.'))return {};
    }
    if(name.size()>=4&&name.compare(name.size()-4,4,".lut")==0)name.resize(name.size()-4);
    if(name.empty()||name.find('.')!=std::string::npos||name.size()>59)return {};
    return name+".lut";
}
enum class color_lut_command_kind { select, clear, reset, strength };
struct color_lut_command {
    color_lut_command_kind kind;
    std::string name;
    float value=1,seconds=0;
};
class color_lut_controls {
    std::mutex mutex_;
    uint32_t world_=0;
    uint64_t generation_=0;
    std::deque<color_lut_command> pending_;
    void prepare(uint32_t world) {
        if(world_!=world){world_=world;++generation_;pending_.clear();}
    }
public:
    bool request(uint32_t world,color_lut_command c) {
        if(!world||!std::isfinite(c.seconds)||c.seconds<0||c.seconds>3600||
           !std::isfinite(c.value))return false;
        if(c.kind==color_lut_command_kind::select) {
            c.name=normalize_color_lut_name(std::move(c.name));
            if(c.name.empty())return false;
        }
        c.value=std::clamp(c.value,0.f,1.f);
        std::lock_guard<std::mutex> lock(mutex_);
        prepare(world);
        if(pending_.size()>=256)return false;
        pending_.push_back(std::move(c));return true;
    }
    struct batch { uint64_t generation; std::deque<color_lut_command> commands; };
    batch consume(uint32_t world,bool take=true) {
        std::lock_guard<std::mutex> lock(mutex_);
        prepare(world);batch result{generation_,{}};if(take)result.commands.swap(pending_);return result;
    }
    void release_world(uint32_t world) {
        std::lock_guard<std::mutex> lock(mutex_);if(world&&world==world_)prepare(0);
    }
    void observe(uint32_t world) {
        std::lock_guard<std::mutex> lock(mutex_);prepare(world);
    }
};
inline color_lut_controls& get_color_lut_controls(){static color_lut_controls c;return c;}
inline float color_lut_fade(double start,float duration,double now) {
    if(!(duration>0))return 1;
    return float(std::clamp((now-start)/duration,0.,1.));
}
using lut_rgb=std::array<float,3>;
inline lut_rgb sample_color_lut(color_lut_data const* lut,lut_rgb in) {
    if(!lut)return in;
    int n=lut->size,a[3],b[3];float t[3];
    for(int k=0;k<3;++k){float p=std::clamp(in[k],0.f,1.f)*(n-1);a[k]=int(p);b[k]=(std::min)(a[k]+1,n-1);t[k]=p-a[k];}
    lut_rgb out{};
    for(int z=0;z<2;++z)for(int y=0;y<2;++y)for(int x=0;x<2;++x){
        float w=(x?t[0]:1-t[0])*(y?t[1]:1-t[1])*(z?t[2]:1-t[2]);
        size_t i=(size_t(z?b[2]:a[2])*n*n+(y?b[1]:a[1])*n+(x?b[0]:a[0]))*4;
        for(int k=0;k<3;++k)out[k]+=w*float(lut->rgba[i+k])/65535.f;
    }
    return out;
}
inline float lut_encode_srgb(float v) {
    v=std::clamp(v,0.f,1.f);
    return v<=.0031308f?12.92f*v:1.055f*std::pow(v,1.f/2.4f)-.055f;
}
inline float lut_decode_srgb(float v) {
    v=std::clamp(v,0.f,1.f);
    return v<=.04045f?v/12.92f:std::pow((v+.055f)/1.055f,2.4f);
}
inline int fast_color_lut_size(int source,int mode) {
    // Bound the enlargement to 64^3; never downsample a larger source.
    return (mode==2||mode==5)?(std::max)(source,(std::min)(64,source*2)):source;
}
// 1/2: sqrt-shaped input, 3: original sRGB input, 4/5: uniform
// linear input. All store linear-light outputs. Interpolating converted
// outputs is not identical to converting interpolated sRGB outputs.
inline color_lut_data prepare_fast_color_lut(color_lut_data const& source,int n,int mode=1) {
    if(mode==3 && n==source.size){
        auto out=source;
        for(size_t i=0;i<out.rgba.size();i+=4)
            for(int k=0;k<3;++k)
                out.rgba[i+k]=uint16_t(std::lround(lut_decode_srgb(float(source.rgba[i+k])/65535.f)*65535.f));
        return out;
    }
    color_lut_data out;out.size=n;out.rgba.resize(size_t(n)*n*n*4);
    std::vector<float> inputs(n);
    for(int i=0;i<n;++i){
        float x=float(i)/(n-1);
        inputs[i]=mode==3?x:lut_encode_srgb(mode<=2?x*x:x);
    }
    for(int b=0;b<n;++b)for(int g=0;g<n;++g)for(int r=0;r<n;++r){
        auto v=sample_color_lut(&source,{inputs[r],inputs[g],inputs[b]});
        size_t i=(size_t(b)*n*n+g*n+r)*4;
        for(int k=0;k<3;++k)out.rgba[i+k]=uint16_t(std::lround(lut_decode_srgb(v[k])*65535.f));
        out.rgba[i+3]=65535;
    }
    return out;
}
// A rare interrupted fade is flattened once. Equal grids preserve the
// trilinear blend up to UNORM16 rounding; differing grids are resampled.
inline color_lut_data blend_color_luts(color_lut_data const* a,color_lut_data const* b,float t) {
    int n=(std::max)(a?a->size:2,b?b->size:2);
    color_lut_data out;out.size=n;out.rgba.resize(size_t(n)*n*n*4);
    for(int z=0;z<n;++z)for(int y=0;y<n;++y)for(int x=0;x<n;++x){
        lut_rgb input{float(x)/(n-1),float(y)/(n-1),float(z)/(n-1)};
        auto u=sample_color_lut(a,input),v=sample_color_lut(b,input);
        size_t i=(size_t(z)*n*n+y*n+x)*4;
        for(int k=0;k<3;++k)out.rgba[i+k]=uint16_t(std::lround(std::clamp(u[k]+(v[k]-u[k])*t,0.f,1.f)*65535.f));
        out.rgba[i+3]=65535;
    }
    return out;
}
}
