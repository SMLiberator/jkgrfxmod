#pragma once
// Native JKGM visibility diagnostics and optional exact portal clip memo. Addresses, x86 cdecl ABI,
// entry bytes and direct call sites verified against jkgm(5).exe.
// The secondary sector-discovery loop is inlined in sithRender_Draw.
#include "base/log.hpp"
#include "native_visibility_aperture.hpp"
#include "native_visibility_clip_memo.hpp"
#include <intrin.h>
#include <windows.h>
#include <detours/detours.h>
#include <array>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>

namespace jkgm::native_visibility_profile {
using clock=std::chrono::steady_clock;
inline bool enabled=false, aperture_audit=false, profiling=false, clip_memo_enabled=false;
namespace memo_policy=native_visibility_clip_memo;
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
        lights_calls=0,lights_ns=0,clip_calls=0,
        clip_nondegenerate=0,clip_degenerate=0,clip_unknown=0;
    visits visible{},things{};
    uint64_t memo_hits=0,memo_misses=0,memo_bypass=0,memo_checks=0,memo_mismatches=0;
    uint64_t aperture_exact=0,aperture_contained=0,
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
    memo_policy::cache clip_cache{};
    bool memo_ready=false,memo_bad=false;
    unsigned memo_check_counter=0;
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
    if(state.draw_depth++==0U && profiling) {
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
    bool const root=state.visible_depth++==0U;
    if(root && clip_memo_enabled)
        state.memo_ready=!state.memo_bad && state.clip_cache.reset();
    if(!profiling) {
        real_visible(sector,frustum,distance);
        --state.visible_depth;
        return;
    }
    auto &d=state.data;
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
// The verified caller uses rdMeshinfo at fixed addresses and consumes only
// numVertices, the clip status word and the returned position array.
// The native position-only clipper resets its private scratch pointers/status
// on every invocation. Preserve the public output, never cache other modes.
inline uint32_t &clip_status() { return *reinterpret_cast<uint32_t*>(0x0082EEA4U); }
inline bool make_clip_key(void const *frustum,void const *src,memo_policy::key &k) {
    auto const camera=*reinterpret_cast<uintptr_t const*>(0x0073A418U);
    if(!frustum || !camera || *reinterpret_cast<uint32_t const*>(camera)!=1U)return false;
    auto const *s=static_cast<unsigned char const*>(src);
    std::memcpy(&k.count,s,4);
    if(!k.count || k.count>memo_policy::max_input)return false;
    auto const *indices=*reinterpret_cast<uint32_t const* const*>(s+4);
    auto const *vertices=*reinterpret_cast<uint32_t const* const*>(s+12);
    if(!indices || !vertices)return false;
    k.indices=reinterpret_cast<uintptr_t>(indices);
    auto const *planes=static_cast<unsigned char const*>(frustum);
    std::memcpy(k.planes.data(),planes,12);
    std::memcpy(k.planes.data()+3,planes+0x1c,24);
    // x86 native clip arithmetic uses x87. Do not reuse across control words.
    unsigned short cw=0;
    __asm { fnstcw cw }
    if((cw&0x3fU)!=0x3fU)return false; // unmasked exceptions: native path only
    k.control=cw;
    for(uint32_t i=0;i<k.count;++i)
        std::memcpy(k.vertices.data()+i*3U,vertices+size_t(indices[i])*3U,12);
    return true;
}
inline bool read_clip_result(void const *dst,memo_policy::result &r) {
    std::memcpy(&r.count,dst,4);
    r.status=clip_status();
    if(r.count>memo_policy::max_output)return false;
    if(r.count)std::memcpy(r.vertices.data(),reinterpret_cast<void const*>(0x0082F358U),r.count*12U);
    return true;
}
inline void restore_clip_result(void *dst,memo_policy::result const &r) {
    std::memcpy(dst,&r.count,4);
    clip_status()=r.status;
    if(r.count)std::memcpy(reinterpret_cast<void*>(0x0082F358U),r.vertices.data(),r.count*12U);
}
__declspec(noinline) inline void __cdecl clip(void const *frustum,int geo,int light,int tex,
                         void *src,void *dst,void *uv) {
    bool const portal=state.visible_depth && reinterpret_cast<uintptr_t>(_ReturnAddress())==0x004C6C41U;
    if(!portal) { real_clip(frustum,geo,light,tex,src,dst,uv); return; }
    auto &d=state.data;
    bool restored=false,executed=false;
    if(state.memo_ready && geo==2 && light==1 && tex==0 &&
        reinterpret_cast<uintptr_t>(src)==0x0082F690U &&
        reinterpret_cast<uintptr_t>(dst)==0x0082F4D8U &&
        *reinterpret_cast<uintptr_t const*>(0x0082F4E4U)==0x0082F358U) {
        memo_policy::key k{};
        if(make_clip_key(frustum,src,k)) {
            if(auto const *cached=state.clip_cache.find(k)) {
                if(profiling)++d.memo_hits;
                // Re-execute a small fraction of hits with profiling active.
                // A mismatch uses the native result and disables reuse for this thread.
                if(profiling && (++state.memo_check_counter&127U)==0U) {
                    ++d.memo_checks;
                    real_clip(frustum,geo,light,tex,src,dst,uv);
                    executed=true;
                    memo_policy::result actual{};
                    if(!read_clip_result(dst,actual) || !memo_policy::equal(*cached,actual)) {
                        ++d.memo_mismatches;
                        state.memo_bad=true; state.memo_ready=false;
                        LOG_WARNING("Native portal clip memo mismatch; reuse disabled");
                    }
                } else {
                    restore_clip_result(dst,*cached); restored=true;
                }
            } else {
                if(profiling)++d.memo_misses;
                real_clip(frustum,geo,light,tex,src,dst,uv);
                executed=true;
                memo_policy::result r{};
                if(read_clip_result(dst,r))state.clip_cache.store(k,r);
            }
        } else if(profiling)++d.memo_bypass;
    } else if(profiling && clip_memo_enabled)++d.memo_bypass;
    if(!restored && !executed)real_clip(frustum,geo,light,tex,src,dst,uv);
    if(!profiling)return;
    ++d.clip_calls;
    if(!dst) { ++d.clip_unknown; return; }
    uint32_t vertices=0; std::memcpy(&vertices,dst,sizeof(vertices));
    if(vertices>=3U)++d.clip_nondegenerate; else ++d.clip_degenerate;
}
inline void present() {
    if(!enabled || !profiling || state.draw_depth)return;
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
        " NOTE=portal_clip_counts_only;secondary_outer_loop_inlined_not_timed;root_inclusive_CPU");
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
    if(clip_memo_enabled)LOG_INFO("PERF native_visibility clip_memo hits=",d.memo_hits,
        " misses=",d.memo_misses," bypass=",d.memo_bypass,
        " replay_checks=",d.memo_checks," mismatches=",d.memo_mismatches,
        " disabled_after_mismatch=",state.memo_bad,
        " NOTE=window_totals;hits_include_sampled_native_replays");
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
    if(profiling) {
        apply(&(PVOID&)real_thing,(PVOID)thing);
        apply(&(PVOID&)real_lights,(PVOID)lights);
    }
    apply(&(PVOID&)real_clip,(PVOID)clip);
    if(err!=NO_ERROR) { DetourTransactionAbort(); return false; }
    return DetourTransactionCommit()==NO_ERROR;
}
inline bool install(bool known_native_hooks,bool profile,bool memo) {
    profiling=profile;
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
        if(profile && !audit)LOG_WARNING("Native visibility aperture audit disabled: layout signature mismatch");
    }
    aperture_audit=profile && audit;
    // Verify the precise source/destination preparation, status consumer,
    // position-only dispatch and native perspective function entry.
    constexpr unsigned char setup[]={0x8b,0x56,0x28,0x8b,0x46,0x2c,0x89,0x15,0x90,0xf6,0x82,0x00,0x8b,0x4e,0x30,0x8d,0x56,0x3c,0xa3,0x94,0xf6,0x82,0x00,0x8b,0x45,0x0c,0x52,0x68,0xd8,0xf4,0x82,0x00,0x68,0x90,0xf6,0x82,0x00,0x6a,0x00,0x6a,0x01,0x6a,0x02,0x50,0xc7,0x05,0xe4,0xf4,0x82,0x00,0x58,0xf3,0x82,0x00,0x89,0x0d,0x98,0xf6,0x82,0x00};
    constexpr unsigned char consumer[]={0xa1,0xd8,0xf4,0x82,0x00,0x8a,0x0d,0xa4,0xee,0x82,0x00,0x83,0xc4,0x1c};
    constexpr unsigned char dispatch[]={0xcb,0x7c,0x44,0x00};
    constexpr unsigned char copy_positions[]={0x8b,0x44,0x24,0x38,0x8b,0x5c,0x24,0x3c,0x8b,0x30,0x85,0xf6,0x89,0x74,0x24,0x38,0x76,0x34,0x8b,0x78,0x0c,0x8b,0x53,0x0c,0x8b,0x48,0x04};
    constexpr unsigned char perspective[]={0x8b,0x44,0x24,0x0c,0x8b,0x54,0x24,0x08,0x83,0xec,0x08,0x89,0x15,0x98,0xec,0x82,0x00,0x8d,0x0c,0x40,0x53,0x8b,0x5c,0x24,0x10,0x55,0x56,0x33,0xed,0xbe,0x20,0xed,0x82,0x00,0x3b,0xc5,0x57,0x89,0x2d,0xa4,0xee,0x82,0x00,0x89,0x35,0x8c,0xeb,0x82,0x00};
    clip_memo_enabled=memo && audit &&
        entry_matches(0x004C6C00U,setup) && entry_matches(0x004C6C41U,consumer) &&
        entry_matches(0x0044838CU,dispatch) && entry_matches(0x00447CCBU,copy_positions) &&
        direct_call_matches(0x00447D26U,0x0046ED20U) && entry_matches(0x0046ED20U,perspective);
    if(memo && !clip_memo_enabled)LOG_WARNING("Native portal clip memo disabled: layout signature mismatch");
    if(!profile && !clip_memo_enabled)return false;
    enabled=change_hooks(true);
    if(enabled)LOG_INFO("Native visibility hooks attached (verified JKGM) profiling=",profiling,
        " aperture_audit=",aperture_audit," clip_memo=",clip_memo_enabled);
    else LOG_WARNING("Native visibility profiler Detours transaction failed");
    return enabled;
}
inline void uninstall() { if(enabled && change_hooks(false))enabled=false; }
} // namespace jkgm::native_visibility_profile
