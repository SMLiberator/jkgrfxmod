#pragma once
#include "grading.hpp"
#include <cstdint>
#include <vector>

namespace grading {
// Minimal lossless RGB PNG writer. Stored DEFLATE blocks avoid another
// dependency and preserve actual 16-bit samples; no gamma/ICC chunks.
using Bytes=std::vector<uint8_t>;
inline void be32(Bytes& out,uint32_t v){for(int s=24;s>=0;s-=8)out.push_back(uint8_t(v>>s));}
inline uint32_t crc32(uint8_t const* p,size_t n){
    uint32_t crc=~0u;
    while(n--){crc^=*p++;for(int k=0;k<8;++k)crc=(crc>>1)^(0xedb88320u&uint32_t(0-int(crc&1)));}
    return ~crc;
}
inline void chunk(Bytes& out,char const* name,Bytes const& data){
    be32(out,uint32_t(data.size()));size_t start=out.size();
    out.insert(out.end(),name,name+4);out.insert(out.end(),data.begin(),data.end());
    be32(out,crc32(out.data()+start,out.size()-start));
}
inline Bytes png(jkgm::color_lut_data const& lut,int bits){
    int n=lut.size;if(n<2||n>128||(bits!=8&&bits!=16)||lut.rgba.size()!=size_t(n)*n*n*4)throw std::runtime_error("Invalid LUT.");
    Bytes raw;raw.reserve(size_t(n)*n*n*3*(bits/8)+n);
    for(int row=0;row<n;++row){
        raw.push_back(0);
        int g=n-1-row;
        for(int b=0;b<n;++b)for(int r=0;r<n;++r){
            size_t i=(size_t(b)*n*n+g*n+r)*4;
            for(int k=0;k<3;++k){
                auto v=lut.rgba[i+k];
                if(bits==16){raw.push_back(uint8_t(v>>8));raw.push_back(uint8_t(v));}
                else raw.push_back(uint8_t((uint32_t(v)+128)/257));
            }
        }
    }
    Bytes z{0x78,0x01};
    for(size_t offset=0;offset<raw.size();){
        uint16_t count=uint16_t(std::min<size_t>(65535,raw.size()-offset));
        z.push_back(offset+count==raw.size()?1:0);
        uint16_t inv=uint16_t(~count);
        z.push_back(uint8_t(count));z.push_back(uint8_t(count>>8));z.push_back(uint8_t(inv));z.push_back(uint8_t(inv>>8));
        z.insert(z.end(),raw.begin()+offset,raw.begin()+offset+count);offset+=count;
    }
    uint32_t a=1,b=0;
    for(auto v:raw){a=(a+v)%65521u;b=(b+a)%65521u;}
    be32(z,(b<<16)|a);
    Bytes out{137,80,78,71,13,10,26,10},header;
    be32(header,uint32_t(n*n));be32(header,uint32_t(n));
    header.insert(header.end(),{uint8_t(bits),2,0,0,0});
    chunk(out,"IHDR",header);chunk(out,"IDAT",z);chunk(out,"IEND",{});
    return out;
}
}
