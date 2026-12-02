#pragma once
// JKGM native AI/COG shared search. No changes to the result array,
// FOV math, type masks, adjoin material rules or DFS order.
#include "native_visibility_profile.hpp"
#include "thing_view_axes.hpp"
namespace jkgm::native_thing_view {
namespace patch=native_visibility_profile;
using clock=std::chrono::steady_clock;
using walk_fn=void(__cdecl *)(void*,float const*,float);
using norm_fn=float(__cdecl *)(float*,float const*);
inline constexpr uintptr_t walk_addr=0x004EC0E0U,normalize_addr=0x00449B00U;
inline auto const native_walk=reinterpret_cast<walk_fn>(walk_addr);
inline auto const native_normalize=reinterpret_cast<norm_fn>(normalize_addr);
inline thing_view::axes* current_axes=nullptr;
// The engine's original result/stamp globals make this search single-threaded.
inline volatile int active=0;
inline bool fast=false,profile=false,root_installed=false;
inline uint32_t full_exits=0;
inline uint64_t searches=0,elapsed_ns=0,axis_hits=0,axis_misses=0,results=0;
inline clock::time_point window{};
inline float __cdecl normalize_cached(float* dst,float const* src) {
    if(!active || !current_axes)return native_normalize(dst,src);
    return current_axes->normalize(dst,src,native_normalize);
}
inline void __cdecl walk_root(void* sector,float const* matrix,float distance) {
    thing_view::axes cache{};
    cache.matrix=matrix;
    auto* const previous=current_axes;
    int const old=active;
    current_axes=&cache;active=fast?1:0;
    auto const start=profile?clock::now():clock::time_point{};
    native_walk(sector,matrix,distance);
    active=old;current_axes=previous;
    if(!profile)return;
    auto const now=clock::now();
    if(window==clock::time_point{})window=start;
    ++searches;
    elapsed_ns+=uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(now-start).count());
    axis_hits+=cache.hits;axis_misses+=cache.misses;
    results+=*reinterpret_cast<uint32_t const*>(0x0084DEA8U);
    if(now-window<std::chrono::seconds(2))return;
    LOG_INFO("PERF native_thing_view fast=",fast," searches=",searches,
        " walk_us_avg=",elapsed_ns/1000/searches," results=",results,
        " cached_axis_normalizations=",axis_hits," native_axis_normalizations=",axis_misses,
        " full_result_exits=",full_exits,
        " NOTE=search_root_only;window_totals;axis_counts_fast_path_only");
    searches=elapsed_ns=axis_hits=axis_misses=results=0;
    full_exits=0;window=now;
}
// After the Thing linked-list iteration and after each adjoin, unwind
// immediately if the native result count reached its native capacity.
// Both hooks are outside all live x87 operations. The native epilogue
// restores the four saved callee registers; skipped stamp writes occur
// only after the result list is already complete.
inline uintptr_t thing_resume=0x004EC2D5U,adjoin_resume=0x004EC38CU,walk_exit=0x004EC392U;
constexpr unsigned char thing_original[]={0x8b,0x76,0x60,0x85,0xf6};
constexpr unsigned char adjoin_original[]={0x8b,0x76,0x10,0x85,0xf6};
__declspec(naked) inline void thing_stub() {
    __asm {
        cmp dword ptr [active],0
        je original
        push eax
        push edx
        mov eax,0084DEA8h
        mov eax,[eax]
        mov edx,0084DEB4h
        cmp eax,[edx]
        pop edx
        pop eax
        jae full
    original:
        mov esi,[esi+60h]
        test esi,esi
        jmp dword ptr [thing_resume]
    full:
        inc dword ptr [full_exits]
        jmp dword ptr [walk_exit]
    }
}
__declspec(naked) inline void adjoin_stub() {
    __asm {
        cmp dword ptr [active],0
        je original
        push eax
        push edx
        mov eax,0084DEA8h
        mov eax,[eax]
        mov edx,0084DEB4h
        cmp eax,[edx]
        pop edx
        pop eax
        jae full
    original:
        mov esi,[esi+10h]
        test esi,esi
        jmp dword ptr [adjoin_resume]
    full:
        inc dword ptr [full_exits]
        jmp dword ptr [walk_exit]
    }
}
struct call_patch {
    uintptr_t site,target,replacement;
    bool installed=false;
    std::array<unsigned char,5> bytes(uintptr_t dst) const {
        std::array<unsigned char,5> code{0xe8,0,0,0,0};
        uint32_t const rel=uint32_t(dst)-uint32_t(site+5U);
        std::memcpy(code.data()+1,&rel,4);
        return code;
    }
    bool change(bool attach) {
        if(!patch::executable_span(site,site+5U))return false;
        auto const expected=bytes(attach?target:replacement);
        auto const next=bytes(attach?replacement:target);
        auto* dst=reinterpret_cast<void*>(site);
        if(std::memcmp(dst,expected.data(),5)!=0)return false;
        DWORD previous=0,ignored=0;
        if(!VirtualProtect(dst,5,PAGE_EXECUTE_READWRITE,&previous))return false;
        std::memcpy(dst,next.data(),5);
        FlushInstructionCache(GetCurrentProcess(),dst,5);
        if(!VirtualProtect(dst,5,previous,&ignored))
            LOG_WARNING("Native Thing view patch page protection restore failed");
        installed=attach;return true;
    }
};
inline call_patch root{0x004EBAA8U,walk_addr,reinterpret_cast<uintptr_t>(walk_root)};
inline std::array<call_patch,3> norms{{
    {0x004EC19EU,normalize_addr,reinterpret_cast<uintptr_t>(normalize_cached)},
    {0x004EC1AEU,normalize_addr,reinterpret_cast<uintptr_t>(normalize_cached)},
    {0x004EC1C1U,normalize_addr,reinterpret_cast<uintptr_t>(normalize_cached)}
}};
inline bool thing_patched=false,adjoin_patched=false;
inline void uninstall() {
    active=0;fast=false;
    if(adjoin_patched && patch::set_jump(0x004EC387U,adjoin_original,adjoin_stub,false))adjoin_patched=false;
    if(thing_patched && patch::set_jump(0x004EC2D0U,thing_original,thing_stub,false))thing_patched=false;
    for(auto& n:norms)if(n.installed && !n.change(false))
        LOG_WARNING("Native Thing view normalization call restore failed");
    if(root.installed && !root.change(false))
        LOG_WARNING("Native Thing view root call restore failed");
    if(thing_patched || adjoin_patched)LOG_WARNING("Native Thing view early-exit restore failed");
}
inline bool install(bool known,bool requested,bool profiling) {
    if(!requested && !profiling)return false;
    constexpr unsigned char root_entry[]={0xd9,0x44,0x24,0x0c,0xd8,0x1d,0x60,0x30,0x52,0};
    constexpr unsigned char walk_entry[]={0xa1,0xb8,0xe5,0x8e,0,0x83,0xec,0x34,0x53};
    constexpr unsigned char norm_entry[]={0x51,0x8b,0x4c,0x24,0x0c,0xd9,0x41,0x04};
    constexpr unsigned char epilogue[]={0x5f,0x5e,0x5d,0x5b,0x83,0xc4,0x34,0xc3};
    constexpr unsigned char thing_next[]={0x0f,0x85,0x56,0xfe,0xff,0xff};
    constexpr unsigned char adjoin_next[]={0x0f,0x85,0x6f,0xff,0xff,0xff};
    constexpr unsigned char axis_code[]={0x8d,0x4f,0x18,0x8d,0x54,0x24,0x20,0x51,0x52,0xdd,0xd8,0xe8,0x5d,0xd9,0xf5,0xff,0x83,0xc4,0x08,0x8d,0x44,0x24,0x2c,0xdd,0xd8,0x57,0x50,0xe8,0x4d,0xd9,0xf5,0xff,0x83,0xc4,0x08,0x8d,0x4f,0x0c,0x8d,0x54,0x24,0x38,0x51,0x52,0xdd,0xd8,0xe8,0x3a,0xd9,0xf5,0xff};
    constexpr unsigned char discard_last[]={0xd9,0x44,0x24,0x28,0xd9,0x44,0x24,0x2c,0xd9,0x44,0x24,0x34,0xd9,0x44,0x24,0x38,0xd9,0x44,0x24,0x40,0xd9,0xcd,0xdd,0xd8};
    constexpr unsigned char count_write[]={0xa1,0xa8,0xde,0x84,0,0x8b,0x0d,0xb4,0xde,0x84,0,0x3b,0xc1};
    if(!known || reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))!=0x00400000U ||
       !patch::entry_matches(0x004EB9F0U,root_entry) ||
       !patch::entry_matches(walk_addr,walk_entry) ||
       !patch::direct_call_matches(root.site,walk_addr) ||
       !patch::direct_call_matches(0x004EC37FU,walk_addr)) {
        LOG_WARNING("Native Thing view hooks disabled: root signature mismatch");return false;
    }
    profile=profiling;
    if(!root.change(true))return false;
    if(requested) {
        bool ok=patch::entry_matches(normalize_addr,norm_entry) &&
            patch::entry_matches(0x004EC193U,axis_code) &&
            patch::entry_matches(0x004EC1C6U,discard_last) &&
            patch::entry_matches(0x004EC2A6U,count_write) &&
            patch::entry_matches(walk_exit,epilogue) &&
            patch::entry_matches(thing_resume,thing_next) &&
            patch::entry_matches(adjoin_resume,adjoin_next) &&
            patch::entry_matches(0x004EC2D0U,thing_original) &&
            patch::entry_matches(0x004EC387U,adjoin_original);
        for(auto& n:norms)if(ok)ok=n.change(true);
        if(ok)ok=thing_patched=patch::set_jump(0x004EC2D0U,thing_original,thing_stub,true);
        if(ok)ok=adjoin_patched=patch::set_jump(0x004EC387U,adjoin_original,adjoin_stub,true);
        if(!ok){uninstall();LOG_WARNING("Native Thing view optimization disabled: verification or patch failed");return false;}
        fast=true;
    }
    LOG_INFO("Native Thing view search hook attached fast=",fast," profiling=",profile,
        " NOTE=COG_and_native_AI;root_local_normalization;result_capacity_exit");
    return true;
}
}
