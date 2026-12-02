#pragma once
// Read-only native JKGM visibility diagnostics. Addresses, x86 cdecl ABI,
// entry bytes and direct call sites verified against jkgm(5).exe.
// The secondary sector-discovery loop is inlined in sithRender_Draw.
#include "base/log.hpp"
#include "native_visibility_aperture.hpp"
#include <windows.h>
#include <detours/detours.h>
#include <array>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>

namespace jkgm::native_visibility_profile {
using clock=std::chrono::steady_clock;
inline bool enabled=false, aperture_audit=false;
namespace aperture_policy=native_visibility_aperture;
constexpr uintptr_t draw_addr=0x004C65D0U, visible_addr=0x004C6850U,
    thing_addr=0x004C7910U, lights_addr=0x004C7B90U, clip_addr=0x00447CB0U;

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
        thing_roots=0,thing_ns=0,
        lights_calls=0,lights_ns=0,clip_calls=0,clip_ns=0,
        clip_nondegenerate=0,clip_degenerate=0,clip_unknown=0;
    visits visible{},things{};
    uint64_t clip_timed=0,aperture_exact=0,aperture_contained=0,
        aperture_misses=0,aperture_unavailable=0,aperture_evictions=0,
        aperture_distance_limited=0,
        candidate_branches=0,candidate_new_sectors=0,
        candidate_zero_new_branches=0,candidate_zero_new_visits=0,
        candidate_zero_new_clips=0;
};
struct thread_state {
    sample data{};
    visited_set visible_seen{},thing_seen{};
    unsigned draw_depth=0,visible_depth=0,thing_depth=0;
    aperture_policy::completed_cache completed{};
    bool audit_ready=false, candidate_active=false;
    uint32_t clip_rng=0x12345678U;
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
// 13 dwords copied at 0x4c68cc; 0x443a80 initializes the first
// three and final six dwords. Do not read uninitialized orthographic slots.
// 0x447d18 selects the perspective clip path for projectType==1.
// 0x4c6dd9 tests render flag 4 before the accumulated-distance limit.
inline bool read_aperture(void const *frustum,float distance,
                          aperture_policy::aperture &a) {
    auto const camera=*reinterpret_cast<uintptr_t const*>(0x0073A418U);
    if(!frustum || !camera || *reinterpret_cast<uint32_t const*>(camera)!=1U)
        return false;
    auto const *bytes=static_cast<unsigned char const*>(frustum);
    std::memcpy(&a.clip_far,bytes,4);
    float planes[2],sides[6];
    std::memcpy(planes,bytes+4,sizeof(planes));
    std::memcpy(sides,bytes+0x1c,sizeof(sides));
    a.near_plane=planes[0]; a.far_plane=planes[1];
    a.top=sides[0]; a.bottom=sides[1]; a.left=sides[2];
    a.right=sides[3]; a.near_top=sides[4]; a.near_left=sides[5];
    a.distance_limited=(*reinterpret_cast<uint32_t const*>(0x008EC2A4U)&4U)!=0;
    a.distance=a.distance_limited?distance:0.0f;
    return aperture_policy::valid(a);
}
inline void __cdecl visible(void *sector,void *frustum,float distance) {
    if(!state.draw_depth) { real_visible(sector,frustum,distance); return; }
    auto &d=state.data;
    bool const root=state.visible_depth++==0U;
    auto const start=root?clock::now():clock::time_point{};
    if(root && aperture_audit) {
        state.audit_ready=state.completed.reset();
        state.candidate_active=false;
    }
    auto const old_unique=d.visible.unique,old_unknown=d.visible.unknown;
    auto const old_calls=d.visible.calls,old_clips=d.clip_calls;
    state.visible_seen.record(d.visible,sector,state.visible_depth);
    aperture_policy::aperture a{};
    aperture_policy::completed_cache::slot *slot=nullptr;
    bool outer_candidate=false;
    if(aperture_audit) {
        auto result=aperture_policy::match::unavailable;
        if(state.audit_ready && read_aperture(frustum,distance,a)) {
            if(a.distance_limited)++d.aperture_distance_limited;
            slot=state.completed.lookup(reinterpret_cast<uintptr_t>(sector));
            result=state.completed.find(slot,a);
        }
        switch(result) {
        case aperture_policy::match::exact: ++d.aperture_exact; break;
        case aperture_policy::match::contained: ++d.aperture_contained; break;
        case aperture_policy::match::none: ++d.aperture_misses; break;
        default: ++d.aperture_unavailable; break;
        }
        outer_candidate=!state.candidate_active &&
            (result==aperture_policy::match::exact ||
             result==aperture_policy::match::contained);
        if(outer_candidate)state.candidate_active=true;
    }
    real_visible(sector,frustum,distance);
    if(slot && state.completed.complete(slot,a))++d.aperture_evictions;
    if(outer_candidate) {
        ++d.candidate_branches;
        d.candidate_new_sectors+=d.visible.unique-old_unique;
        if(d.visible.unique==old_unique && d.visible.unknown==old_unknown) {
            ++d.candidate_zero_new_branches;
            d.candidate_zero_new_visits+=d.visible.calls-old_calls;
            d.candidate_zero_new_clips+=d.clip_calls-old_clips;
        }
        state.candidate_active=false;
    }
    --state.visible_depth;
    if(root) { ++d.visible_roots; d.visible_ns+=elapsed(start); }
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
    // Pseudorandom 1/64 timing sample avoids a clock pair for every clip,
    // without systematically selecting the same portal in a repeated path.
    auto &rng=state.clip_rng;
    rng^=rng<<13U; rng^=rng>>17U; rng^=rng<<5U;
    bool const timed=(rng&63U)==0U;
    auto const start=timed?clock::now():clock::time_point{};
    real_clip(frustum,geo,light,tex,src,dst,uv);
    auto &d=state.data;
    ++d.clip_calls;
    if(timed) { ++d.clip_timed; d.clip_ns+=elapsed(start); }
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
        " thing_walk_us_avg=",d.thing_ns/1000/n,
        " dynamic_lights_us_avg=",d.lights_ns/1000/n,
        " portal_clip_us_avg=",d.clip_timed ?
            static_cast<uint64_t>((double(d.clip_ns)/double(d.clip_timed))*
                                  double(d.clip_calls)/1000.0/double(n)) : 0U,
        " clip_timing_samples=",d.clip_timed,
        " NOTE=clip_estimated_from_1_in_64_samples;clip_within_visible;secondary_outer_loop_inlined_not_timed;root_inclusive_CPU");
    LOG_INFO("PERF native_visibility visits visible_roots=",d.visible_roots,
        " visible_calls=",d.visible.calls," visible_unique_per_draw_sum=",d.visible.unique,
        " visible_repeats=",d.visible.repeats," visible_unknown=",d.visible.unknown,
        " visible_max_depth=",d.visible.max_depth,
        " thing_roots=",d.thing_roots," thing_calls=",d.things.calls,
        " thing_unique_per_draw_sum=",d.things.unique,
        " thing_repeats=",d.things.repeats," thing_unknown=",d.things.unknown,
        " thing_max_depth=",d.things.max_depth,
        " lights_calls=",d.lights_calls,
        " NOTE=window_totals;repeats_not_proof_of_redundancy");
    LOG_INFO("PERF native_visibility clips calls=",d.clip_calls,
        " nondegenerate=",d.clip_nondegenerate," degenerate=",d.clip_degenerate,
        " unknown=",d.clip_unknown," NOTE=polygon_survival_not_portal_acceptance");
    if(aperture_audit)LOG_INFO("PERF native_visibility aperture_audit exact=",d.aperture_exact,
        " contained_only=",d.aperture_contained," misses=",d.aperture_misses,
        " unavailable=",d.aperture_unavailable," history_evictions=",d.aperture_evictions,
        " distance_limited_visits=",d.aperture_distance_limited,
        " outer_candidate_branches=",d.candidate_branches,
        " candidate_new_sectors=",d.candidate_new_sectors,
        " zero_new_branches=",d.candidate_zero_new_branches,
        " zero_new_visits=",d.candidate_zero_new_visits,
        " zero_new_clips=",d.candidate_zero_new_clips,
        " NOTE=window_totals;completed_root_local_history;no_nested_double_count;not_proof_of_safe_skip");
    state.data={}; state.frames=0; state.start=now;
}

// Verify existing native-hook signature checks, the executable mapping and
// verified instruction bytes and call sites before touching five entrypoints.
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
template<size_t N>
inline bool entry_matches(uintptr_t addr,unsigned char const (&bytes)[N]) {
    return executable_span(addr,addr+N) &&
        std::memcmp(reinterpret_cast<void const*>(addr),bytes,N)==0;
}
inline bool direct_call_matches(uintptr_t addr,uintptr_t target) {
    if(!executable_span(addr,addr+5U))return false;
    auto const *code=reinterpret_cast<unsigned char const*>(addr);
    if(code[0]!=0xe8U)return false;
    int32_t rel=0; std::memcpy(&rel,code+1U,sizeof(rel));
    return uintptr_t(int64_t(addr+5U)+rel)==target;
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
    // Full initial instructions from the supplied JKGM executable.
    constexpr unsigned char draw_entry[]={0xa1,0xa8,0xc2,0x8e,0x00,0x83,0xec,0x0c};
    constexpr unsigned char visible_entry[]={0x55,0x8b,0xec,0x83,0xec,0x74,0x8b,0x4d,0x08};
    constexpr unsigned char thing_entry[]={0x83,0xec,0x0c,0xa1,0xb8,0xe5,0x8e,0x00};
    constexpr unsigned char lights_entry[]={0x81,0xec,0x40,0x01,0x00,0x00,0xa1,0x10,0x3a,0x83,0x00};
    constexpr unsigned char clip_entry[]={0x8b,0x44,0x24,0x08,0x83,0xec,0x14,0x83,0xf8,0x04};
    require(entry_matches(draw_addr,draw_entry),"draw entry 0x004C65D0");
    require(entry_matches(visible_addr,visible_entry),"visible entry 0x004C6850");
    require(entry_matches(thing_addr,thing_entry),"thing entry 0x004C7910");
    require(entry_matches(lights_addr,lights_entry),"lights entry 0x004C7B90");
    require(entry_matches(clip_addr,clip_entry),"clip entry 0x00447CB0");
    require(direct_call_matches(0x004C6791U,visible_addr),"draw -> visible");
    require(direct_call_matches(0x004C67DEU,thing_addr),"draw (inlined secondary) -> thing");
    require(direct_call_matches(0x004C680CU,lights_addr),"draw -> lights");
    require(direct_call_matches(0x004C6E01U,visible_addr),"visible -> visible");
    require(direct_call_matches(0x004C6C3CU,clip_addr),"visible -> clip");
    require(direct_call_matches(0x004C7B77U,thing_addr),"thing -> thing");
    if(!verified) {
        LOG_WARNING("Native visibility profiler skipped: executable/call topology not verified");
        return false;
    }
    bool audit=false;
    {
        // Always attempt the aperture audit with profiling enabled. Keep its
        // layout checks independent so unsupported images retain basic profiling.
        constexpr unsigned char copy52[]={0xb9,0x0d,0x00,0x00,0x00,0x8b,0xfa,0xf3,0xa5};
        constexpr unsigned char project[]={0x8b,0x0d,0x18,0xa4,0x73,0x00,0x56,0x83,0x39,0x01};
        constexpr unsigned char dist_flag[]={0xf6,0x05,0xa4,0xc2,0x8e,0x00,0x04};
        constexpr unsigned char frustum_depth[]={0x8b,0x50,0x48,0x8b,0x32,0x8b,0x7a,0x04,0x8b,0x52,0x08};
        audit=entry_matches(0x004C68CCU,copy52) &&
            entry_matches(0x00447D11U,project) &&
            entry_matches(0x004C6DD9U,dist_flag) &&
            entry_matches(0x00443B18U,frustum_depth);
        if(!audit)LOG_WARNING("Native visibility aperture audit disabled: layout signature mismatch");
    }
    aperture_audit=audit;
    enabled=change_hooks(true);
    if(enabled)LOG_INFO("Native visibility profiler attached (verified JKGM; five hooks; diagnostic only) aperture_audit=",aperture_audit);
    else LOG_WARNING("Native visibility profiler Detours transaction failed");
    return enabled;
}
inline void uninstall() { if(enabled && change_hooks(false))enabled=false; }
} // namespace jkgm::native_visibility_profile
