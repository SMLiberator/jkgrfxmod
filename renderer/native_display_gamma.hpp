#pragma once

// JK 2.3 palette gamma relocation, verified against the merged jkgm(5).exe.
// Keep the engine's slider, gamma table, index, save/load and palette
// update machinery. Only the actual palette power-law conversion is bypassed.
// The original double-precision exponent is applied once to the final
// display-referred RGB, not to material uploads or lighting.
#include "engine_material_debug.hpp"
#include <atomic>
#include <cmath>
#include <cstring>
#include <cstdint>

namespace jkgm {
namespace native_display_gamma {
    constexpr uintptr_t palette_gamma_address=0x00433960U;
    constexpr uintptr_t gamma_index_address=0x0055B41CU;
    constexpr uintptr_t gamma_count_address=0x0055B420U;
    constexpr uintptr_t gamma_table_address=0x0055B424U;
    using palette_gamma_fn=void (__cdecl *)(uint8_t *,uint8_t const *,int,double);
    inline palette_gamma_fn original=reinterpret_cast<palette_gamma_fn>(palette_gamma_address);
    inline std::atomic<bool> installed{false};

    inline bool matches_executable() {
        using engine_material_debug::has_signature;
        if(reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))!=0x00400000U)
            return false;
        constexpr uint8_t converter[]={0x55,0x8b,0xec,0x83,0xe4,0xf8,0x83,0xec,
            0x0c,0x8b,0x45,0x10,0x53,0x56,0x8b,0x75};
        constexpr uint8_t table_setter[]={0x8b,0x44,0x24,0x04,0x8b,0x4c,0x24,0x08,
            0xa3,0x20,0xb4,0x55,0x00,0x89,0x0d,0x24};
        constexpr uint8_t index_store[]={0x89,0x2d,0x1c,0xb4,0x55,0x00};
        if(!has_signature(palette_gamma_address,converter,sizeof(converter)) ||
           !has_signature(0x00424100U,table_setter,sizeof(table_setter)) ||
           !has_signature(0x0042424FU,index_store,sizeof(index_store)))return false;
        // All direct calls in the verified executable are display palette
        // conversions. Verify each CALL before redirecting the shared target.
        constexpr uintptr_t callers[]={0x00422CB6U,0x00423FE0U,0x00424068U,
                                       0x00424171U,0x004242B1U};
        for(auto address:callers) {
            uint8_t bytes[5]{};
            if(!engine_material_debug::read_bytes(address,bytes,sizeof(bytes)) ||
               bytes[0]!=0xe8)return false;
            int32_t displacement=0;
            std::memcpy(&displacement,bytes+1,sizeof(displacement));
            if(uintptr_t(int64_t(address)+5+displacement)!=palette_gamma_address)
                return false;
        }
        return true;
    }
    inline void __cdecl palette_identity(uint8_t *dst,uint8_t const *src,
                                         int count,double exponent) {
        if(count==256 && dst && src) {
            std::memmove(dst,src,768);
            return;
        }
        // Keep non-palette uses of the generic color helper unchanged.
        original(dst,src,count,exponent);
    }
    inline float exponent() {
        if(!installed.load(std::memory_order_acquire))return 1.0f;
        int32_t index=0,count=0;
        uint32_t table=0;
        using engine_material_debug::read_object;
        if(!read_object(gamma_index_address,index) || index<=0 ||
           !read_object(gamma_count_address,count) || count<=0 || count>64 ||
           index>count || !read_object(gamma_table_address,table) || !table)
            return 1.0f;
        double value=1.0;
        if(!read_object(uintptr_t(table)+size_t(index-1)*sizeof(double),value) ||
           !std::isfinite(value) || value<0.05 || value>4.0)
            return 1.0f;
        return float(value);
    }
}
}
