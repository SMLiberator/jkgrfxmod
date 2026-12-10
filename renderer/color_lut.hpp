#pragma once
// Shared file contract for the renderer and eventual editor. No GL/native
// dependencies here: decode the numerical PNG samples without color management.
#include "common/stb_image.h"
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace jkgm {
struct color_lut_data {
    int size=0;
    // GL volume order: R fastest, then G, then B. Four channels guarantee
    // aligned rows; alpha is unused. UNORM16 preserves all PNG sample bits.
    std::vector<uint16_t> rgba;
};

inline bool decode_color_lut(std::vector<uint8_t> const& bytes,color_lut_data& out)
{
    out={};
    constexpr uint8_t signature[]={137,80,78,71,13,10,26,10};
    if(bytes.size()<33 || bytes.size()>32U*1024U*1024U ||
       std::memcmp(bytes.data(),signature,sizeof(signature))!=0 ||
       std::memcmp(bytes.data()+12,"IHDR",4)!=0 ||
       (bytes[24]!=8 && bytes[24]!=16) ||
       (bytes[25]!=2 && bytes[25]!=6))return false;
    int w=0,h=0,c=0;
    int const length=int(bytes.size());
    // Validate dimensions BEFORE decoding to bound allocations.
    if(!stbi_info_from_memory(bytes.data(),length,&w,&h,&c) ||
       h<2 || h>128 || w!=h*h)return false;
    int const n=h;
    // stb promotes 8-bit samples to 16-bit by byte replication.
    std::unique_ptr<stbi_us,decltype(&stbi_image_free)> pixels(
        stbi_load_16_from_memory(bytes.data(),length,&w,&h,&c,STBI_rgb_alpha),
        &stbi_image_free);
    if(!pixels || h!=n || w!=n*n)return false;
    out.rgba.resize(size_t(n)*n*n*4);
    // PNG origin is top-left. In each horizontal blue slice red increases
    // left-to-right and green increases bottom-to-top.
    for(int b=0;b<n;++b)
        for(int g=0;g<n;++g)
            for(int r=0;r<n;++r) {
                size_t const src=(size_t(n-1-g)*w+b*n+r)*4;
                size_t const dst=(size_t(b)*n*n+g*n+r)*4;
                for(int channel=0;channel<3;++channel)
                    out.rgba[dst+channel]=pixels.get()[src+channel];
                out.rgba[dst+3]=65535;
            }
    out.size=n;
    return true;
}
}
