#pragma once
// JKGM(5): relocate the transient compiler label table, not the runtime
// COG symbol table. All eight references verified in the supplied PE.
#include "native_cog_vm_fast_hook.hpp"
#include <array>
#include <cstdint>
#include <cstring>

namespace jkgm::native_cog_labels {
using cog_vm_fast::patch;
inline constexpr uint32_t capacity=65536U;
inline std::array<int32_t,capacity> labels{};
inline patch<5> clear_count{0x004fcc9eU,{0xb9,0x00,0x02,0x00,0x00}};
inline patch<5> clear_base{0x004fcca6U,{0xbf,0x10,0x55,0x85,0x00}};
inline std::array<patch<7>,7> references{{
    {0x004fcfd1U,{0x8b,0x14,0x95,0x10,0x55,0x85,0x00}},
    {0x004fd068U,{0x89,0x1c,0x8d,0x10,0x55,0x85,0x00}},
    {0x004fd0d2U,{0x89,0x0c,0x85,0x10,0x55,0x85,0x00}},
    {0x004fd1beU,{0x8b,0x04,0x85,0x10,0x55,0x85,0x00}},
    {0x004fdbe1U,{0x89,0x0c,0x85,0x10,0x55,0x85,0x00}},
    {0x004fdc4aU,{0x89,0x04,0xb5,0x10,0x55,0x85,0x00}},
    {0x004fdd21U,{0x8b,0x0c,0x8d,0x10,0x55,0x85,0x00}}
}};
inline patch<5> parser_call{0x004fd048U,{0xe8,0x83,0xf1,0x00,0x00}};
inline int __cdecl checked_parse() {
    // yyparse allocates labels but does not index the label table.
    // Returning nonzero takes the native parse-failure cleanup path,
    // before label generation or bytecode emission.
    int const status=reinterpret_cast<int(__cdecl*)()>(0x0050c1d0U)();
    if(status)return status;
    uint32_t const next=*reinterpret_cast<uint32_t const*>(0x0054c860U);
    if(next>capacity) {
        LOG_ERROR("COG compiler label limit exceeded: used=",next-1U,
                  " capacity=",capacity-1U);
        return 1;
    }
    return 0;
}
inline void uninstall() {
    parser_call.uninstall();
    for(auto &p:references)p.uninstall();
    clear_base.uninstall();
    clear_count.uninstall();
}
inline void install() {
    if(clear_count.active)return;
    // Verify entire instruction encodings before any writes.
    patch<10> const init{0x004fccb4U,{0xc7,0x05,0x60,0xc8,0x54,0x00,0x01,0x00,0x00,0x00}};
    // Actual JKGM(5) prologue has no PUSH EBP. Include the next complete
    // instruction to retain a strong executable signature.
    patch<12> const yy{0x0050c1d0U,{0x51,0x53,0x56,0x57,0x83,0xcf,0xff,
                                    0xba,0x80,0x9e,0x88,0x00}};
    bool ok=reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))==0x00400000U;
    if(!ok)
        LOG_WARNING("COG compiler label expansion: unexpected executable base (expected 0x00400000)");
    // Report every mismatch, rather than short-circuiting after the first.
    auto verify=[&](auto const &p,char const* name) {
        if(!p.matches(p.original)) {
            LOG_WARNING("COG compiler label expansion signature mismatch: ",name,
                        " address(decimal)=",p.address);
            ok=false;
        }
    };
    verify(init,"label counter initialization (0x004fccb4)");
    verify(yy,"parser entry (0x0050c1d0)");
    verify(clear_count,"label clear count (0x004fcc9e)");
    verify(clear_base,"label clear base (0x004fcca6)");
    verify(parser_call,"parser call (0x004fd048)");
    for(auto const &p:references)verify(p,"indexed label table access");
    if(!ok) {
        LOG_WARNING("COG compiler label expansion skipped: unsupported executable");
        return;
    }
    uint32_t const base=static_cast<uint32_t>(reinterpret_cast<uintptr_t>(labels.data()));
    clear_count.replacement=clear_count.original;
    std::memcpy(clear_count.replacement.data()+1,&capacity,4);
    clear_base.replacement=clear_base.original;
    std::memcpy(clear_base.replacement.data()+1,&base,4);
    for(auto &p:references) {
        p.replacement=p.original;
        std::memcpy(p.replacement.data()+3,&base,4);
    }
    parser_call.replacement=parser_call.original;
    uint32_t const rel=uint32_t(reinterpret_cast<uintptr_t>(&checked_parse)-(parser_call.address+5U));
    std::memcpy(parser_call.replacement.data()+1,&rel,4);
    ok=clear_count.install()&&clear_base.install();
    for(auto &p:references)if(ok)ok=p.install();
    if(ok)ok=parser_call.install();
    if(!ok) {
        uninstall();
        LOG_WARNING("COG compiler label expansion failed; original capacity retained");
        return;
    }
    LOG_INFO("COG compiler labels: capacity=",capacity," usable=",capacity-1U,
             " bounds_check=before_codegen");
}
}
