#pragma once
// The JKGM(5) DSS_SYNCCOG wire payload is at most 2048 bytes.
// Existing values occupy a type byte plus 4 data bytes (12 for vectors).
// Runtime strings use an otherwise impossible non-LAA 32-bit pointer
// prefix, with a payload-relative offset to a trailing NUL-terminated copy.
// Offset zero represents an empty string. No host pointer is persisted.
#include <cstdint>
#include <cstddef>
#include <cstring>

namespace jkgm::cog_string_state {
inline constexpr size_t capacity=2048U, max_chars=128U;
inline constexpr uint32_t tag=0xf7430000U, mask=0xffff0000U;
inline uint32_t read32(void const* p) noexcept {
    uint32_t v=0;std::memcpy(&v,p,4);return v;
}
inline void write32(void* p,uint32_t v) noexcept {std::memcpy(p,&v,4);}
struct layout {
    size_t types=0,values=0,end=0;
};
inline bool inspect(uint8_t const* p,size_t size,uint32_t count,layout &out) noexcept {
    if(!p || size<12U || size>capacity || count>256U)return false;
    size_t const header=12U+(read32(p+4)?28U:0U)+
        ((read32(p+8)&4U)?8U:0U)+((read32(p+8)&8U)?4U:0U);
    if(header>size || count>size-header)return false;
    size_t end=header+count;
    for(uint32_t i=0;i<count;++i) {
        size_t const width=p[header+i]==5U?12U:4U;
        if(width>size-end)return false;
        end+=width;
    }
    out={header,header+count,end};
    return true;
}
inline bool tagged(uint32_t v) noexcept {return (v&mask)==tag;}
inline uint32_t append(uint8_t* p,size_t &size,char const* text,size_t length) noexcept {
    if(!length)return tag;
    if(!p || !text || length>max_chars || size>capacity ||
       length+1U>capacity-size)return tag;
    uint32_t const result=tag|static_cast<uint32_t>(size);
    std::memcpy(p+size,text,length);
    p[size+length]=0;
    size+=length+1U;
    return result;
}
inline char const* decode(uint8_t const* p,size_t size,size_t base_end,uint32_t v) noexcept {
    if(!tagged(v))return nullptr;
    size_t const at=v&0xffffU;
    if(!at)return "";
    if(!p || size>capacity || at<base_end || at>=size)return "";
    size_t const remaining=size-at;
    size_t const search=remaining<max_chars+1U?remaining:max_chars+1U;
    if(!std::memchr(p+at,0,search))return "";
    return reinterpret_cast<char const*>(p+at);
}
}
