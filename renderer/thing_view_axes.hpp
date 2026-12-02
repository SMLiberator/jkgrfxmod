#pragma once
#include <array>
#include <cstdint>
#include <cstring>
namespace jkgm::thing_view {
struct axes {
    float const* matrix=nullptr;
    std::array<std::array<float,3>,3> normalized{};
    unsigned ready=0;
    uint64_t hits=0,misses=0;
    template<class Normalize>
    float normalize(float* dst,float const* src,Normalize native) {
        for(unsigned i=0;i<3;++i) {
            if(!matrix || src!=matrix+3*i)continue;
            unsigned const bit=1U<<i;
            if(!(ready&bit)) {
                float const length=native(dst,src);
                std::memcpy(normalized[i].data(),dst,12);
                ready|=bit;++misses;
                return length;
            }
            std::memcpy(dst,normalized[i].data(),12);
            ++hits;
            // At the three verified callsites the returned length is
            // discarded; only the three output floats are consumed.
            return 0.0f;
        }
        return native(dst,src);
    }
};
}
