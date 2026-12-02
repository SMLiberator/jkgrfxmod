#pragma once
// Read-only native JK visibility diagnostics. Original x86 ABI from
// OpenJKDF2 sithRender.h / rdPrimit3.h, excluding added depth arguments.
#include "base/log.hpp"
#include <windows.h>
#include <detours/detours.h>
#include <array>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>

namespace jkgm::native_visibility_profile {
using clock=std::chrono::steady_clock;
inline bool enabled=false;
constexpr uintptr_t draw_addr=0x004C63B0U, visible_addr=0x004C6650U,
    secondary_addr=0x004C76B0U, thing_addr=0x004C7720U,
    lights_addr=0x004C79A0U, clip_addr=0x00447A60U;

struct visits {
    uint64_t calls=0,unique=0,repeats=0,unknown=0,max_depth=0;
};
struct visited_set {
    static constexpr size_t capacity=8192;
    struct entry { uintptr_t key=0; uint32_t epoch=0; };
    std::array<entry,capacity> slots{};
    uint32_t epoch=0;
    void reset() { if(++epoch==0U) { slots={}; epoch=1U; } }
    void record(visits &v,void const *sector,unsigned depth) {
        ++v.calls; v.max_depth=std::max(v.max_depth,uint64_t(depth));
        auto const key=reinterpret_cast<uintptr_t>(sector);
        if(key) {
            size_t const hash=(key>>4U)*uint32_t(2654435761U);
            // Bound diagnostic overhead on pathological or saturated maps.
            for(size_t i=0;i<128U;++i) {
                auto &e=slots[(hash+i)&(capacity-1U)];
                if(e.epoch!=epoch) { e={key,epoch}; ++v.unique; return; }
                if(e.key==key) { ++v.repeats; return; }
            }
        }
        ++v.unknown;
    }
};
struct sample {
    uint64_t draws=0,visible_roots=0,visible_ns=0,
        thing_roots=0,thing_ns=0,secondary_calls=0,secondary_ns=0,
        lights_calls=0,lights_ns=0,clip_calls=0,clip_ns=0,
        clip_nondegenerate=0,clip_degenerate=0,clip_unknown=0;
    visits visible{},things{};
};
struct thread_state {
    sample data{};
    visited_set visible_seen{},thing_seen{};
    unsigned draw_depth=0,visible_depth=0,thing_depth=0;
    uint64_t frames=0;
    clock::time_point start{};
};
inline thread_local thread_state state{};
inline uint64_t elapsed(clock::time_point start) {
    return static_cast<uint64_t>(std::chrono::duration_cast<
        std::chrono::nanoseconds>(clock::now()-start).count());
}

using noargs=void(__cdecl*)();
using sector_fn=void(__cdecl*)(void*,void*,float);
using thing_fn=void(__cdecl*)(void*,float,float);
using clip_fn=void(__cdecl*)(void const*,int,int,int,void*,void*,void*);
inline noargs real_draw=reinterpret_cast<noargs>(draw_addr);
inline sector_fn real_visible=reinterpret_cast<sector_fn>(visible_addr);
inline noargs real_secondary=reinterpret_cast<noargs>(secondary_addr);
inline thing_fn real_thing=reinterpret_cast<thing_fn>(thing_addr);
inline noargs real_lights=reinterpret_cast<noargs>(lights_addr);
inline clip_fn real_clip=reinterpret_cast<clip_fn>(clip_addr);
inline void __cdecl draw() {
    if(state.draw_depth++==0U) {
        ++state.data.draws;
        state.visible_seen.reset(); state.thing_seen.reset();
    }
    real_draw();
    --state.draw_depth;
}
inline void __cdecl visible(void *sector,void *frustum,float distance) {
    if(!state.draw_depth) { real_visible(sector,frustum,distance); return; }
    auto &d=state.data;
    bool const root=state.visible_depth++==0U;
    auto const start=root?clock::now():clock::time_point{};
    state.visible_seen.record(d.visible,sector,state.visible_depth);
    real_visible(sector,frustum,distance);
    --state.visible_depth;
    if(root) { ++d.visible_roots; d.visible_ns+=elapsed(start); }
}
inline void __cdecl secondary() {
    if(!state.draw_depth) { real_secondary(); return; }
    auto const start=clock::now();
    real_secondary();
    ++state.data.secondary_calls; state.data.secondary_ns+=elapsed(start);
}
inline void __cdecl thing(void *sector,float distance,float extra) {
    if(!state.draw_depth) { real_thing(sector,distance,extra); return; }
    auto &d=state.data;
    bool const root=state.thing_depth++==0U;
    auto const start=root?clock::now():clock::time_point{};
    state.thing_seen.record(d.things,sector,state.thing_depth);
    real_thing(sector,distance,extra);
    --state.thing_depth;
    if(root) { ++d.thing_roots; d.thing_ns+=elapsed(start); }
}
inline void __cdecl lights() {
    if(!state.draw_depth) { real_lights(); return; }
    auto const start=clock::now(); real_lights();
    ++state.data.lights_calls; state.data.lights_ns+=elapsed(start);
}
inline void __cdecl clip(void const *frustum,int geo,int light,int tex,
                         void *src,void *dst,void *uv) {
    if(!state.visible_depth) { real_clip(frustum,geo,light,tex,src,dst,uv); return; }
    auto const start=clock::now();
    real_clip(frustum,geo,light,tex,src,dst,uv);
    auto &d=state.data;
    ++d.clip_calls; d.clip_ns+=elapsed(start);
    // rdMeshinfo begins with numVertices. Survival isn't acceptance:
    // the native near-plane rule may traverse a degenerate clipped polygon.
    if(!dst) { ++d.clip_unknown; return; }
    uint32_t vertices=0; std::memcpy(&vertices,dst,sizeof(vertices));
    if(vertices>=3U)++d.clip_nondegenerate; else ++d.clip_degenerate;
}
inline void present() {
    if(!enabled || state.draw_depth)return;
    auto const now=clock::now();
    if(state.start==clock::time_point{}) {
        state.data={}; state.start=now; return;
    }
    ++state.frames;
    if(now-state.start<std::chrono::seconds(2))return;
    auto const &d=state.data; auto const n=state.frames;
    LOG_INFO("PERF native_visibility frames=",n," draws=",d.draws,
        " visible_us_avg=",d.visible_ns/1000/n,
        " secondary_us_avg=",d.secondary_ns/1000/n,
        " thing_walk_us_avg=",d.thing_ns/1000/n,
        " dynamic_lights_us_avg=",d.lights_ns/1000/n,
        " portal_clip_us_avg=",d.clip_ns/1000/n,
        " NOTE=clip_within_visible;thing_walk_within_secondary;root_inclusive_CPU");
    LOG_INFO("PERF native_visibility visits visible_roots=",d.visible_roots,
        " visible_calls=",d.visible.calls," visible_unique_per_draw_sum=",d.visible.unique,
        " visible_repeats=",d.visible.repeats," visible_unknown=",d.visible.unknown,
        " visible_max_depth=",d.visible.max_depth,
        " thing_roots=",d.thing_roots," thing_calls=",d.things.calls,
        " thing_unique_per_draw_sum=",d.things.unique,
        " thing_repeats=",d.things.repeats," thing_unknown=",d.things.unknown,
        " thing_max_depth=",d.things.max_depth,
        " secondary_calls=",d.secondary_calls," lights_calls=",d.lights_calls,
        " NOTE=window_totals;repeats_not_proof_of_redundancy");
    LOG_INFO("PERF native_visibility clips calls=",d.clip_calls,
        " nondegenerate=",d.clip_nondegenerate," degenerate=",d.clip_degenerate,
        " unknown=",d.clip_unknown," NOTE=polygon_survival_not_portal_acceptance");
    state.data={}; state.frames=0; state.start=now;
}

// Verify existing native-hook signature checks, the executable mapping and
// expected direct-call relationships before touching the six entrypoints.
inline bool executable_span(uintptr_t begin,uintptr_t end) {
    if(end<=begin)return false;
    MEMORY_BASIC_INFORMATION region{};
    if(!VirtualQuery(reinterpret_cast<void const*>(begin),&region,sizeof(region)) ||
       region.State!=MEM_COMMIT ||
       reinterpret_cast<uintptr_t>(region.AllocationBase)!=0x00400000U ||
       (region.Protect&(PAGE_GUARD|PAGE_NOACCESS)))return false;
    auto const protect=region.Protect&0xffU;
    if(protect!=PAGE_EXECUTE_READ && protect!=PAGE_EXECUTE_READWRITE &&
       protect!=PAGE_EXECUTE_WRITECOPY)return false;
    return end<=reinterpret_cast<uintptr_t>(region.BaseAddress)+region.RegionSize;
}
inline bool has_direct_call(uintptr_t begin,uintptr_t end,uintptr_t target) {
    if(!executable_span(begin,end))return false;
    auto const *code=reinterpret_cast<unsigned char const*>(begin);
    for(uintptr_t i=0;i+5U<=end-begin;++i) {
        if(code[i]!=0xe8U)continue;
        int32_t rel=0; std::memcpy(&rel,code+i+1U,sizeof(rel));
        if(uintptr_t(int64_t(begin+i+5U)+rel)==target)return true;
    }
    return false;
}
inline bool entry_unpatched(uintptr_t addr) {
    if(!executable_span(addr,addr+8U))return false;
    auto const *p=reinterpret_cast<unsigned char const*>(addr);
    return p[0]!=0xe9U && p[0]!=0xebU && p[0]!=0xccU &&
           p[0]!=0xc3U && p[0]!=0x00U && !(p[0]==0xffU && p[1]==0x25U);
}
inline bool change_hooks(bool attach) {
    LONG err=DetourTransactionBegin();
    if(err!=NO_ERROR)return false;
    err=DetourUpdateThread(GetCurrentThread());
    auto apply=[&](PVOID *original,PVOID hook) {
        if(err==NO_ERROR)err=attach?DetourAttach(original,hook):
                                   DetourDetach(original,hook);
    };
    apply(&(PVOID&)real_draw,(PVOID)draw);
    apply(&(PVOID&)real_visible,(PVOID)visible);
    apply(&(PVOID&)real_secondary,(PVOID)secondary);
    apply(&(PVOID&)real_thing,(PVOID)thing);
    apply(&(PVOID&)real_lights,(PVOID)lights);
    apply(&(PVOID&)real_clip,(PVOID)clip);
    if(err!=NO_ERROR) { DetourTransactionAbort(); return false; }
    return DetourTransactionCommit()==NO_ERROR;
}
inline bool install(bool known_native_hooks) {
    bool verified=true;
    auto require=[&](bool ok,char const *name) {
        if(!ok) {
            LOG_WARNING("Native visibility verification failed: ",name);
            verified=false;
        }
    };
    require(known_native_hooks,"known native hook signatures");
    require(reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))==0x00400000U,
            "EXE image base 0x00400000");
    require(entry_unpatched(draw_addr),"draw entry 0x004C63B0");
    require(entry_unpatched(visible_addr),"visible entry 0x004C6650");
    require(entry_unpatched(secondary_addr),"secondary entry 0x004C76B0");
    require(entry_unpatched(thing_addr),"thing entry 0x004C7720");
    require(entry_unpatched(lights_addr),"lights entry 0x004C79A0");
    require(entry_unpatched(clip_addr),"clip entry 0x00447A60");
    require(has_direct_call(draw_addr,visible_addr,visible_addr),"draw -> visible");
    require(has_direct_call(draw_addr,visible_addr,secondary_addr),"draw -> secondary");
    require(has_direct_call(draw_addr,visible_addr,lights_addr),"draw -> lights");
    require(has_direct_call(visible_addr,0x004C6C40U,visible_addr),"visible -> visible");
    require(has_direct_call(visible_addr,0x004C6C40U,clip_addr),"visible -> clip");
    require(has_direct_call(secondary_addr,thing_addr,thing_addr),"secondary -> thing");
    require(has_direct_call(thing_addr,lights_addr,thing_addr),"thing -> thing");
    if(!verified) {
        LOG_WARNING("Native visibility profiler skipped: executable/call topology not verified");
        return false;
    }
    enabled=change_hooks(true);
    if(enabled)LOG_INFO("Native visibility profiler attached (diagnostic only)");
    else LOG_WARNING("Native visibility profiler Detours transaction failed");
    return enabled;
}
inline void uninstall() { if(enabled && change_hooks(false))enabled=false; }
} // namespace jkgm::native_visibility_profile
