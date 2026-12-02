#pragma once
// Native JKGM visibility diagnostics and optional exact portal clip memo. Addresses, x86 cdecl ABI,
// entry bytes and direct call sites verified against jkgm(5).exe.
// The secondary sector-discovery loop is inlined in sithRender_Draw.
#include "base/log.hpp"
#include "native_visibility_aperture.hpp"
#include "native_visibility_clip_memo.hpp"
#include "native_visibility_simple.hpp"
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
namespace simple_policy=native_visibility_simple;
inline int simple_mode=0;
inline bool prepared_frustum_enabled=false, temporal_clip_memo_enabled=false;
inline bool early_duplicates_enabled=false, outcodes_enabled=false,world_bounds_enabled=false;
// Native renderer uses shared globals and is single-threaded. Only nonzero
// during the primary work queue, never during the secondary Thing walk.
inline volatile int simple_active_mode=0;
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
    uint64_t native_visible_list_sum=0,native_thing_list_sum=0,native_light_list_sum=0;
    uint64_t simple_roots=0,simple_fallback_roots=0,simple_queued=0,
        simple_duplicates=0,simple_invalid=0,simple_bounds_accept=0,
        simple_bounds_reject=0,simple_native_clips=0,simple_connectivity=0;
    uint64_t simple_early_duplicates=0, outcode_accept=0,outcode_reject=0,
        outcode_checks=0,outcode_mismatches=0;
    uint64_t world_bounds_hits=0,world_bounds_misses=0,world_bounds_accept=0,
        world_bounds_reject=0,world_bounds_fallback=0,world_bounds_checks=0,world_bounds_mismatches=0;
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
    simple_policy::queue simple_queue{};
    aperture_policy::aperture simple_aperture{};
    void const *simple_frustum=nullptr;
    bool temporal_memo_initialized=false;
    simple_policy::world_bounds_cache world_bounds{};
    simple_policy::world_to_camera world_transform{};
    uintptr_t bounds_world=0;
    simple_policy::point const *bounds_vertices=nullptr;
    uint32_t bounds_vertex_count=0;
    bool bounds_ready=false,bounds_bad=false;
    unsigned bounds_check_counter=0;
    int bounds_audit=0;
    bool outcode_bad=false;
    unsigned outcode_check_counter=0;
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
    auto const saved_simple=simple_active_mode;
    if(state.draw_depth)simple_active_mode=0;
    if(state.draw_depth++==0U && profiling) {
        ++state.data.draws;
        state.visible_seen.reset(); state.thing_seen.reset();
    }
    real_draw();
    if(profiling && state.draw_depth==1U) {
        state.data.native_visible_list_sum+=*reinterpret_cast<uint32_t const*>(0x00831938U);
        state.data.native_thing_list_sum+=*reinterpret_cast<uint32_t const*>(0x0082F688U);
        state.data.native_light_list_sum+=*reinterpret_cast<uint32_t const*>(0x008319C0U);
    }
    --state.draw_depth;
    simple_active_mode=saved_simple;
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
inline simple_policy::enqueue_result queue_sector(void *sector,float distance) {
    auto const result=state.simple_queue.push(reinterpret_cast<uintptr_t>(sector),distance);
    if(profiling) {
        if(result==simple_policy::enqueue_result::added)++state.data.simple_queued;
        else if(result==simple_policy::enqueue_result::duplicate)++state.data.simple_duplicates;
        else ++state.data.simple_invalid;
    }
    return result;
}
// Called before native adjoin material/facing/vertex work, but after the
// destination and recursion flag have been checked. Only a destination
// already scheduled in this exact root can be skipped.
__declspec(noinline) inline int __cdecl early_duplicate(uintptr_t destination) {
    if(!simple_active_mode || !state.simple_queue.contains(destination))return 0;
    if(profiling)++state.data.simple_early_duplicates;
    return 1;
}
// Runs after the original material lookup and facing test, before native
// vertex transforms. Never bypass live material/adjoin acceptance below.
__declspec(noinline) inline int __cdecl pretransform_bounds(uintptr_t surface,uintptr_t world) {
    state.bounds_audit=0;
    if(!world_bounds_enabled || (simple_active_mode!=1 && simple_active_mode!=2) ||
       !state.bounds_ready || state.bounds_bad || world!=state.bounds_world || !surface)return 0;
    auto& d=state.data;
    auto const count=*reinterpret_cast<uint32_t const*>(surface+0x28U);
    auto const indices=*reinterpret_cast<uint32_t const* const*>(surface+0x2cU);
    simple_policy::bounds b{};
    bool hit=false;
    if(!indices || !state.world_bounds.get(surface,count,[&](uint32_t i,simple_policy::point& p) {
        auto const n=indices[i];
        if(n>=state.bounds_vertex_count)return false;
        p=state.bounds_vertices[n]; return true;
    },b,hit)) {
        if(profiling)++d.world_bounds_fallback;
        return 0;
    }
    if(profiling) { if(hit)++d.world_bounds_hits; else ++d.world_bounds_misses; }
    auto const outcome=state.world_transform.classify(b,state.simple_aperture);
    if(outcome==simple_policy::test_result::native) {
        if(profiling)++d.world_bounds_fallback;
        return 0;
    }
    int const decision=outcome==simple_policy::test_result::accept?1:2;
    if(profiling && (++state.bounds_check_counter&127U)==0U) {
        state.bounds_audit=decision;
        return 0; // transform and compare against native clip at its verified callsite
    }
    if(profiling) { if(decision==1)++d.world_bounds_accept; else ++d.world_bounds_reject; }
    return decision;
}
inline bool run_simple(void *sector,void *frustum,float distance) {
    aperture_policy::aperture a{};
    if(!read_aperture(frustum,distance,a) || a.distance_limited)return false;
    auto const camera=*reinterpret_cast<uintptr_t const*>(0x0073A418U);
    if(frustum!=*reinterpret_cast<void* const*>(camera+0x48U))return false;
    auto const world=*reinterpret_cast<uintptr_t const*>(0x00833A10U);
    if(!world)return false;
    auto const count=*reinterpret_cast<uint32_t const*>(world+0x4cU);
    auto const table=*reinterpret_cast<uintptr_t const*>(world+0x50U);
    if(!state.simple_queue.reset(table,count) ||
       state.simple_queue.push(reinterpret_cast<uintptr_t>(sector),distance)!=
           simple_policy::enqueue_result::added)return false;
    auto const start=profiling?clock::now():clock::time_point{};
    if(profiling) { ++state.data.simple_roots; ++state.data.simple_queued; }
    simple_active_mode=simple_mode;
    state.visible_depth=1;
    state.simple_aperture=a;
    state.simple_frustum=frustum;
    state.bounds_ready=false; state.bounds_audit=0;
    if(world_bounds_enabled && !state.bounds_bad && state.world_bounds.initialize()) {
        state.bounds_world=world;
        state.bounds_vertex_count=*reinterpret_cast<uint32_t const*>(world+0x88U);
        state.bounds_vertices=*reinterpret_cast<simple_policy::point const* const*>(world+0x8cU);
        std::memcpy(state.world_transform.m.data(),reinterpret_cast<void const*>(camera+8U),48);
        state.bounds_ready=state.bounds_vertices && state.bounds_vertex_count &&
            uint64_t(reinterpret_cast<uintptr_t>(state.bounds_vertices))+
                uint64_t(state.bounds_vertex_count)*12U<=0x80000000ULL &&
            state.world_transform.valid();
    }
    state.memo_ready=false;
    if(temporal_clip_memo_enabled && simple_mode==1 && !state.memo_bad) {
        // Do not advance the cache epoch each frame. Each lookup compares the
        // actual transformed vertices, all relevant planes and x87 control word.
        if(!state.temporal_memo_initialized)
            state.temporal_memo_initialized=state.clip_cache.reset();
        state.memo_ready=state.temporal_memo_initialized;
    }
    simple_policy::work next{};
    while(state.simple_queue.pop(next)) {
        auto *s=reinterpret_cast<void*>(next.sector);
        if(profiling)state.visible_seen.record(state.data.visible,s,1);
        // First-visit bookkeeping, list insertion, COG and light discovery
        // remain in the original function. Recursive calls enqueue instead.
        real_visible(s,frustum,next.distance);
    }
    state.visible_depth=0;
    state.memo_ready=false;
    state.simple_frustum=nullptr;
    state.bounds_ready=false; state.bounds_audit=0;
    simple_active_mode=0;
    if(profiling) {
        ++state.data.visible_roots;
        state.data.visible_ns+=elapsed(start);
    }
    return true;
}
inline void __cdecl visible(void *sector,void *frustum,float distance) {
    if(simple_active_mode && state.visible_depth && state.draw_depth==1U) {
        queue_sector(sector,distance);
        return;
    }
    if(simple_mode && !state.visible_depth && state.draw_depth==1U) {
        if(run_simple(sector,frustum,distance))return;
        if(profiling)++state.data.simple_fallback_roots;
    }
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
inline simple_policy::test_result portal_bounds(void const *frustum,void const *src) {
    aperture_policy::aperture a{};
    bool const prepared=prepared_frustum_enabled && frustum==state.simple_frustum;
    if(!prepared && (!read_aperture(frustum,0,a) || a.distance_limited))return simple_policy::test_result::native;
    auto const *s=static_cast<unsigned char const*>(src);
    auto const count=*reinterpret_cast<uint32_t const*>(s);
    auto const *indices=*reinterpret_cast<uint32_t const* const*>(s+4);
    auto const *vertices=*reinterpret_cast<simple_policy::point const* const*>(s+12);
    if(count<3 || count>32 || !indices || !vertices)return simple_policy::test_result::native;
    simple_policy::bounds b{};
    for(uint32_t i=0;i<count;++i)
        if(!b.add(vertices[indices[i]]))return simple_policy::test_result::native;
    return prepared?simple_policy::test_prevalidated(b,state.simple_aperture):simple_policy::test(b,a);
}
inline simple_policy::test_result portal_outcodes(void const *frustum,void const *src) {
    if(frustum!=state.simple_frustum)return simple_policy::test_result::native;
    auto const *s=static_cast<unsigned char const*>(src);
    auto const count=*reinterpret_cast<uint32_t const*>(s);
    auto const *indices=*reinterpret_cast<uint32_t const* const*>(s+4);
    auto const *vertices=*reinterpret_cast<simple_policy::point const* const*>(s+12);
    if(!indices || !vertices)return simple_policy::test_result::native;
    return simple_policy::polygon_outcodes(count,
        [=](uint32_t i){return vertices[indices[i]];},state.simple_aperture);
}
__declspec(noinline) inline void __cdecl clip(void const *frustum,int geo,int light,int tex,
                         void *src,void *dst,void *uv) {
    bool const portal=state.visible_depth && reinterpret_cast<uintptr_t>(_ReturnAddress())==0x004C6C41U;
    if(!portal) { real_clip(frustum,geo,light,tex,src,dst,uv); return; }
    auto &d=state.data;
    bool restored=false,executed=false,synthetic_outcode=false;
    bool const temporal=simple_active_mode==1 && temporal_clip_memo_enabled && state.memo_ready;
    if(simple_active_mode && state.bounds_audit) {
        int const expected=state.bounds_audit;
        state.bounds_audit=0;
        ++d.world_bounds_checks;
        real_clip(frustum,geo,light,tex,src,dst,uv);
        uint32_t count=0; std::memcpy(&count,dst,4);
        auto const status=clip_status();
        bool const matches=expected==1?(count>=3U && !(status&0x41U)):
                                       (count<3U && !(status&0x40U));
        if(!matches) {
            ++d.world_bounds_mismatches; state.bounds_bad=true;
            LOG_WARNING("World-space portal bounds mismatch; fast path disabled");
        }
        executed=true;
        if(!temporal)++d.simple_native_clips;
    }
    // Independent of temporal memo: trivial decisions precede memo lookup,
    // but leave ambiguous polygons to the existing exact path.
    if(!executed && simple_active_mode==1 && outcodes_enabled && !state.outcode_bad &&
       geo==2 && light==1 && tex==0 &&
       reinterpret_cast<uintptr_t>(src)==0x0082F690U &&
       reinterpret_cast<uintptr_t>(dst)==0x0082F4D8U) {
        auto const outcome=portal_outcodes(frustum,src);
        if(outcome!=simple_policy::test_result::native) {
            bool const accept=outcome==simple_policy::test_result::accept;
            if(profiling && (++state.outcode_check_counter&127U)==0U) {
                ++d.outcode_checks;
                real_clip(frustum,geo,light,tex,src,dst,uv);
                uint32_t count=0; std::memcpy(&count,dst,4);
                auto const status=clip_status();
                bool const matches=accept?(count>=3U && !(status&0x41U)):
                                           (count<3U && !(status&0x40U));
                if(!matches) {
                    ++d.outcode_mismatches;
                    state.outcode_bad=true;
                    LOG_WARNING("Native portal outcode mismatch; fast path disabled");
                }
                executed=true;
                if(!temporal)++d.simple_native_clips;
            } else {
                uint32_t const count=accept?3U:0U;
                std::memcpy(dst,&count,4);
                clip_status()=0;
                executed=true; synthetic_outcode=true;
                if(profiling) {
                    if(accept)++d.outcode_accept; else ++d.outcode_reject;
                }
            }
        }
    }
    if(simple_active_mode && !temporal && !executed) {
        auto outcome=simple_policy::test_result::native;
        if(geo==2 && light==1 && tex==0 &&
           reinterpret_cast<uintptr_t>(src)==0x0082F690U &&
           reinterpret_cast<uintptr_t>(dst)==0x0082F4D8U) {
            if(simple_active_mode==2)outcome=portal_bounds(frustum,src);
            if(simple_active_mode==3)outcome=simple_policy::test_result::accept;
        }
        if(outcome==simple_policy::test_result::native) {
            real_clip(frustum,geo,light,tex,src,dst,uv);
            if(profiling)++d.simple_native_clips;
        } else {
            // Native acceptance consumes count/status only. The verified
            // projection bypass prevents reading synthetic output vertices.
            uint32_t const count=outcome==simple_policy::test_result::accept?3U:0U;
            std::memcpy(dst,&count,4);
            clip_status()=0;
            if(profiling) {
                if(simple_active_mode==3)++d.simple_connectivity;
                else if(count)++d.simple_bounds_accept;
                else ++d.simple_bounds_reject;
            }
        }
        executed=true;
    }
    if(!executed && state.memo_ready && (!temporal_clip_memo_enabled || temporal) && geo==2 && light==1 && tex==0 &&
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
    } else if(profiling && (clip_memo_enabled || temporal))++d.memo_bypass;
    if(!restored && !executed)real_clip(frustum,geo,light,tex,src,dst,uv);
    if(!profiling)return;
    if(temporal && !restored && !synthetic_outcode)++d.simple_native_clips;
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
    LOG_INFO("PERF native_visibility lists world_sectors_sum=",d.native_visible_list_sum,
        " thing_sectors_sum=",d.native_thing_list_sum," primary_light_candidates_sum=",d.native_light_list_sum,
        " NOTE=post_draw_window_totals;divide_by_draws");
    LOG_INFO("PERF native_visibility clips calls=",d.clip_calls,
        " nondegenerate=",d.clip_nondegenerate," degenerate=",d.clip_degenerate,
        " unknown=",d.clip_unknown," NOTE=counts_include_synthetic_bounds_or_connectivity_results");
    if(simple_mode)LOG_INFO("PERF native_visibility simple mode=",simple_mode,
        " roots=",d.simple_roots," fallback_roots=",d.simple_fallback_roots,
        " queued=",d.simple_queued," duplicate_requests=",d.simple_duplicates,
        " early_duplicates=",d.simple_early_duplicates,
        " invalid_requests=",d.simple_invalid," native_clips=",d.simple_native_clips,
        " bounds_accept=",d.simple_bounds_accept," bounds_reject=",d.simple_bounds_reject,
        " connectivity_accept=",d.simple_connectivity,
        " NOTE=window_totals;queue_order;synthetic_counts_not_polygon_survival");
    if(world_bounds_enabled)LOG_INFO("PERF native_visibility world_bounds hits=",d.world_bounds_hits,
        " misses=",d.world_bounds_misses," accepts=",d.world_bounds_accept,
        " rejects=",d.world_bounds_reject," fallback=",d.world_bounds_fallback,
        " replay_checks=",d.world_bounds_checks," mismatches=",d.world_bounds_mismatches,
        " disabled_after_mismatch=",state.bounds_bad,
        " NOTE=window_totals;live_geometry_verified;before_native_transform");
    if(outcodes_enabled)LOG_INFO("PERF native_visibility outcodes accepts=",d.outcode_accept,
        " rejects=",d.outcode_reject," replay_checks=",d.outcode_checks,
        " mismatches=",d.outcode_mismatches," disabled_after_mismatch=",state.outcode_bad,
        " NOTE=window_totals;native_fallback_for_ambiguous_polygons");
    if(clip_memo_enabled || temporal_clip_memo_enabled)LOG_INFO("PERF native_visibility clip_memo hits=",d.memo_hits,
        " misses=",d.memo_misses," bypass=",d.memo_bypass,
        " replay_checks=",d.memo_checks," mismatches=",d.memo_mismatches,
        " disabled_after_mismatch=",state.memo_bad,
        " temporal=",temporal_clip_memo_enabled,
        " NOTE=window_totals;hits_include_sampled_native_replays");
    if(aperture_audit && (!simple_mode || d.simple_fallback_roots))LOG_INFO("PERF native_visibility aperture_audit exact=",d.aperture_exact,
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
// Guarded mid-function branches retain the original instructions
// outside a simplified root. No synthetic clip result reaches projection.
// The stubs preserve all live registers except those written by the
// displaced instruction, and do not change the stack/x87 state.
inline uintptr_t pool_resume=0x004C68B6U,pool_share=0x004C68D5U;
inline uintptr_t projection_resume=0x004C6C9FU,projection_share=0x004C6CB9U;
inline uintptr_t facing_resume=0x004C6B17U,facing_skip=0x004C6B6EU;
inline uintptr_t duplicate_resume=0x004C6AF8U,duplicate_skip=0x004C6E15U;
inline uintptr_t bounds_resume=0x004C6B76U,bounds_accept=0x004C6C64U,bounds_reject=0x004C6E09U;
__declspec(naked) inline void pool_stub() {
    __asm {
        cmp dword ptr [simple_active_mode],0
        je original
        mov edx,dword ptr [ebp+0Ch]
        jmp dword ptr [pool_share]
    original:
        mov eax,dword ptr [0082FF30h]
        jmp dword ptr [pool_resume]
    }
}
__declspec(naked) inline void projection_stub() {
    __asm {
        cmp dword ptr [simple_active_mode],0
        jne share
        mov edx,dword ptr [0073A418h]
        jmp dword ptr [projection_resume]
    share:
        jmp dword ptr [projection_share]
    }
}
__declspec(naked) inline void facing_stub() {
    __asm {
        cmp dword ptr [simple_active_mode],3
        je skip_facing
        mov eax,dword ptr [esi+2Ch]
        mov edi,dword ptr [edx+8Ch]
        jmp dword ptr [facing_resume]
    skip_facing:
        jmp dword ptr [facing_skip]
    }
}
// EAX holds the destination sector; EBX is the current adjoin. Preserve
// flags and registers across the integer-only helper. The skip target
// advances the adjoin list without consuming a clipped polygon.
__declspec(naked) inline void duplicate_stub() {
    __asm {
        pushfd
        cmp dword ptr [simple_active_mode],0
        je original
        pushad
        push eax
        call early_duplicate
        add esp,4
        test eax,eax
        jnz skip_duplicate
        popad
    original:
        popfd
        mov esi,dword ptr [ebx+8]
        mov eax,dword ptr [esi+34h]
        jmp dword ptr [duplicate_resume]
    skip_duplicate:
        popad
        popfd
        jmp dword ptr [duplicate_skip]
    }
}
// ESI = surface, EDX = world, EBX = adjoin. The x87 stack is empty
// at this point (facing test has popped its result). Preserve original
// registers/flags on fallback. Accepted bounds still execute native
// material and adjoin flag checks, then the existing projection bypass.
__declspec(naked) inline void bounds_stub() {
    __asm {
        pushfd
        cmp dword ptr [simple_active_mode],0
        je original
        pushad
        push edx
        push esi
        call pretransform_bounds
        add esp,8
        cmp eax,1
        je accept_bounds
        cmp eax,2
        je reject_bounds
        popad
    original:
        popfd
        mov ecx,dword ptr [esi+4]
        mov eax,dword ptr [008EE5B8h]
        jmp dword ptr [bounds_resume]
    accept_bounds:
        popad
        popfd
        mov eax,3
        mov edi,eax
        push ecx
        mov ecx,0082F4D8h
        mov dword ptr [ecx],eax
        mov ecx,0082EEA4h
        mov dword ptr [ecx],0
        pop ecx
        jmp dword ptr [bounds_accept]
    reject_bounds:
        popad
        popfd
        jmp dword ptr [bounds_reject]
    }
}
constexpr unsigned char bounds_original[]={0x8b,0x4e,0x04,0xa1,0xb8,0xe5,0x8e,0x00};
constexpr unsigned char duplicate_original[]={0x8b,0x73,0x08,0x8b,0x46,0x34};
constexpr unsigned char pool_original[]={0xa1,0x30,0xff,0x82,0x00};
constexpr unsigned char projection_original[]={0x8b,0x15,0x18,0xa4,0x73,0x00};
constexpr unsigned char facing_original[]={0x8b,0x46,0x2c,0x8b,0xba,0x8c,0x00,0x00,0x00};
inline bool pool_patched=false,projection_patched=false,facing_patched=false,duplicate_patched=false,bounds_patched=false;
template<size_t N>
inline bool set_jump(uintptr_t addr,unsigned char const (&original)[N],
                     void (*stub)(),bool attach) {
    static_assert(N>=5);
    std::array<unsigned char,N> jump{};
    jump.fill(0x90); jump[0]=0xe9;
    uint32_t const relative=uint32_t(reinterpret_cast<uintptr_t>(stub))-uint32_t(addr+5U);
    std::memcpy(jump.data()+1,&relative,4);
    auto const *expected=attach?original:jump.data();
    auto const *replacement=attach?jump.data():original;
    if(!executable_span(addr,addr+N) ||
       std::memcmp(reinterpret_cast<void const*>(addr),expected,N)!=0)return false;
    DWORD previous=0;
    auto *dst=reinterpret_cast<void*>(addr);
    if(!VirtualProtect(dst,N,PAGE_EXECUTE_READWRITE,&previous))return false;
    std::memcpy(dst,replacement,N);
    FlushInstructionCache(GetCurrentProcess(),dst,N);
    DWORD ignored=0;
    if(!VirtualProtect(dst,N,previous,&ignored))
        LOG_WARNING("Native visibility patch: failed to restore page protection");
    return true;
}
inline void remove_simple_patches() {
    simple_active_mode=0;
    if(bounds_patched && set_jump(0x004C6B6EU,bounds_original,bounds_stub,false))bounds_patched=false;
    if(duplicate_patched && set_jump(0x004C6AF2U,duplicate_original,duplicate_stub,false))duplicate_patched=false;
    if(facing_patched && set_jump(0x004C6B0EU,facing_original,facing_stub,false))facing_patched=false;
    if(projection_patched && set_jump(0x004C6C99U,projection_original,projection_stub,false))projection_patched=false;
    if(pool_patched && set_jump(0x004C68B1U,pool_original,pool_stub,false))pool_patched=false;
    if(bounds_patched || duplicate_patched || facing_patched || projection_patched || pool_patched)
        LOG_WARNING("Native visibility patch removal failed");
}
inline bool install_simple_patches(int mode) {
    // Check displaced instructions AND the verified destination code.
    constexpr unsigned char pool_target[]={0x8b,0x7d,0x08,0x8b,0x77,0x30,0x89,0x97,0x94,0x00,0x00,0x00};
    constexpr unsigned char projection_target[]={0x8b,0x4d,0x0c,0xe9,0x0f,0x01,0x00,0x00};
    constexpr unsigned char facing_target[]={0x8b,0x4e,0x04,0xa1,0xb8,0xe5,0x8e,0x00};
    constexpr unsigned char cap[]={0x3d,0x58,0x1b,0x00,0x00};
    constexpr unsigned char thing_list[]={0x89,0x3c,0x85,0x68,0x6c,0x6b,0x00};
    if(!entry_matches(0x004C68B1U,pool_original) ||
       !entry_matches(0x004C68D5U,pool_target) ||
       !entry_matches(0x004C6C99U,projection_original) ||
       !entry_matches(0x004C6CB9U,projection_target) ||
       !entry_matches(0x004C687AU,cap) ||
       !entry_matches(0x004C6A6FU,thing_list) ||
       (mode==3 && (!entry_matches(0x004C6B0EU,facing_original) ||
                    !entry_matches(0x004C6B6EU,facing_target))))return false;
    pool_patched=set_jump(0x004C68B1U,pool_original,pool_stub,true);
    if(pool_patched)projection_patched=set_jump(0x004C6C99U,projection_original,projection_stub,true);
    if(pool_patched && projection_patched && mode==3)
        facing_patched=set_jump(0x004C6B0EU,facing_original,facing_stub,true);
    if(pool_patched && projection_patched && (mode!=3 || facing_patched))return true;
    remove_simple_patches();
    return false;
}
inline bool install_duplicate_patch() {
    constexpr unsigned char predecessor[]={0x8b,0x43,0x04,0x8b,0xb0,0x90,0,0,0,0x85,0xf6,0x0f,0x85,0x23,0x03,0,0};
    constexpr unsigned char target[]={0x8b,0x5b,0x10,0x85,0xdb,0x89,0x5d,0xe0,0x0f,0x85,0xbe,0xfc,0xff,0xff};
    constexpr unsigned char resume[]={0x85,0xc0,0x74,0x12};
    if(!entry_matches(0x004C6AE1U,predecessor) ||
       !entry_matches(duplicate_resume,resume) ||
       !entry_matches(duplicate_skip,target))return false;
    duplicate_patched=set_jump(0x004C6AF2U,duplicate_original,duplicate_stub,true);
    return duplicate_patched;
}
inline bool install_world_bounds_patch() {
    constexpr unsigned char resume[]={0x3b,0xc8,0x0f,0x84,0x82,0,0,0};
    constexpr unsigned char accept[]={0xf6,0x03,0x01,0x0f,0x84,0x9c,0x01,0,0};
    constexpr unsigned char reject[]={0x8b,0x15,0x10,0x3a,0x83,0,0x8b,0x0d,0x4c,0xf1,0x82,0};
    constexpr unsigned char vertex_transform[]={0x8b,0x44,0x24,0x0c,0x8b,0x4c,0x24,0x08,0x8b,0x54,0x24,0x04};
    constexpr unsigned char matrix_setup[]={0x8b,0x0d,0x18,0xa4,0x73,0,0x8d,0x04,0x40,0x83,0xc1,0x08,0x51};
    if(!entry_matches(bounds_resume,resume) || !entry_matches(bounds_accept,accept) ||
       !entry_matches(bounds_reject,reject) || !entry_matches(0x004423A0U,vertex_transform) ||
       !entry_matches(0x004C6BA8U,matrix_setup) || !direct_call_matches(0x004C6BCAU,0x004423A0U))
        return false;
    bounds_patched=set_jump(0x004C6B6EU,bounds_original,bounds_stub,true);
    return bounds_patched;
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
inline bool install(bool known_native_hooks,bool profile,int mode,
                    bool prepared_requested=false) {
    // Retired experiments are no longer reachable from configuration.
    // Keep their implementation temporarily for subsequent dead-code cleanup.
    constexpr bool memo=false,audit_requested=false,temporal_requested=false,bounds_requested=false;
    bool const early_requested=mode==1 || mode==2;
    bool const outcodes_requested=mode==1;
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
        // Validate the aperture layout for the simplified modes independently
        // of whether expensive diagnostic history is requested.
        constexpr unsigned char copy52[]={0xb9,0x0d,0x00,0x00,0x00,0x8b,0xfa,0xf3,0xa5};
        constexpr unsigned char project[]={0x8b,0x0d,0x18,0xa4,0x73,0x00,0x56,0x83,0x39,0x01};
        constexpr unsigned char dist_flag[]={0xf6,0x05,0xa4,0xc2,0x8e,0x00,0x04};
        constexpr unsigned char frustum_depth[]={0x8b,0x50,0x48,0x8b,0x32,0x8b,0x7a,0x04,0x8b,0x52,0x08};
        audit=entry_matches(0x004C68CCU,copy52) &&
            entry_matches(0x00447D11U,project) &&
            entry_matches(0x004C6DD9U,dist_flag) &&
            entry_matches(0x00443B18U,frustum_depth);
        if(profile && audit_requested && !audit)LOG_WARNING("Native visibility aperture audit disabled: layout signature mismatch");
    }
    aperture_audit=profile && audit_requested && audit;
    // Verify the precise source/destination preparation, status consumer,
    // position-only dispatch and native perspective function entry.
    constexpr unsigned char setup[]={0x8b,0x56,0x28,0x8b,0x46,0x2c,0x89,0x15,0x90,0xf6,0x82,0x00,0x8b,0x4e,0x30,0x8d,0x56,0x3c,0xa3,0x94,0xf6,0x82,0x00,0x8b,0x45,0x0c,0x52,0x68,0xd8,0xf4,0x82,0x00,0x68,0x90,0xf6,0x82,0x00,0x6a,0x00,0x6a,0x01,0x6a,0x02,0x50,0xc7,0x05,0xe4,0xf4,0x82,0x00,0x58,0xf3,0x82,0x00,0x89,0x0d,0x98,0xf6,0x82,0x00};
    constexpr unsigned char consumer[]={0xa1,0xd8,0xf4,0x82,0x00,0x8a,0x0d,0xa4,0xee,0x82,0x00,0x83,0xc4,0x1c};
    constexpr unsigned char dispatch[]={0xcb,0x7c,0x44,0x00};
    constexpr unsigned char copy_positions[]={0x8b,0x44,0x24,0x38,0x8b,0x5c,0x24,0x3c,0x8b,0x30,0x85,0xf6,0x89,0x74,0x24,0x38,0x76,0x34,0x8b,0x78,0x0c,0x8b,0x53,0x0c,0x8b,0x48,0x04};
    constexpr unsigned char perspective[]={0x8b,0x44,0x24,0x0c,0x8b,0x54,0x24,0x08,0x83,0xec,0x08,0x89,0x15,0x98,0xec,0x82,0x00,0x8d,0x0c,0x40,0x53,0x8b,0x5c,0x24,0x10,0x55,0x56,0x33,0xed,0xbe,0x20,0xed,0x82,0x00,0x3b,0xc5,0x57,0x89,0x2d,0xa4,0xee,0x82,0x00,0x89,0x35,0x8c,0xeb,0x82,0x00};
    bool const clip_layout=audit &&
        entry_matches(0x004C6C00U,setup) && entry_matches(0x004C6C41U,consumer) &&
        entry_matches(0x0044838CU,dispatch) && entry_matches(0x00447CCBU,copy_positions) &&
        direct_call_matches(0x00447D26U,0x0046ED20U) && entry_matches(0x0046ED20U,perspective);
    if(mode<0 || mode>2) {
        LOG_WARNING("Invalid native sector visibility mode; using native mode 0");
        mode=0;
    }
    clip_memo_enabled=memo && !mode && clip_layout;
    if(memo && !clip_memo_enabled)
        LOG_WARNING("Native portal clip memo disabled: simplified mode or layout mismatch");
    if(mode && (!clip_layout || !install_simple_patches(mode))) {
        LOG_WARNING("Native sector visibility mode disabled: executable layout/patch verification failed");
        mode=0;
    }
    // Early duplicate rejection is part of the consolidated fast modes.
    // If its patch is incompatible, preserve the remaining simplified
    // traversal rather than silently disabling all fast sector discovery.
    simple_mode=mode;
    prepared_frustum_enabled=prepared_requested && mode==2;
    temporal_clip_memo_enabled=false;
    early_duplicates_enabled=mode!=0 && install_duplicate_patch();
    outcodes_enabled=mode==1;
    world_bounds_enabled=false;
    if(bounds_requested && !world_bounds_enabled)
        LOG_WARNING("World-space portal bounds disabled: requires mode 1/2 and verified patch");
    if(early_requested && !early_duplicates_enabled)
        LOG_WARNING("Early native visibility duplicate rejection disabled: requires simplified mode and verified patch");
    if(outcodes_requested && !outcodes_enabled)
        LOG_WARNING("Native portal outcodes require simplified mode 1");
    if(prepared_requested && !prepared_frustum_enabled)
        LOG_WARNING("Prepared native visibility frustum requires simplified mode 2");
    if(temporal_requested && !temporal_clip_memo_enabled)
        LOG_WARNING("Temporal native visibility clip memo requires simplified mode 1");
    if(!profile && !clip_memo_enabled && !simple_mode)return false;
    enabled=change_hooks(true);
    if(!enabled) { simple_mode=0; remove_simple_patches(); }
    if(enabled)LOG_INFO("Native visibility hooks attached (verified JKGM) profiling=",profiling,
        " aperture_audit=",aperture_audit," clip_memo=",clip_memo_enabled,
        " fast_sector_mode=",simple_mode," simple_mode=",simple_mode," prepared_frustum=",prepared_frustum_enabled,
        " temporal_clip_memo=",temporal_clip_memo_enabled,
        " early_duplicates=",early_duplicates_enabled," outcodes=",outcodes_enabled,
        " world_bounds=",world_bounds_enabled);
    else LOG_WARNING("Native visibility profiler Detours transaction failed");
    return enabled;
}
inline void uninstall() {
    remove_simple_patches(); simple_mode=0;
    if(enabled && change_hooks(false))enabled=false;
}

// Independent native-world experiment. The JKGM RenderSectors routine
// includes a per-sector Thing loop AFTER its surface loop. Never return
// early from the whole function. The original empty-surface branch is
// also the correct destination for the diagnostic bypass.
inline constexpr uintptr_t world_sectors_addr=0x004C6E40U,
    world_alpha_addr=0x004C8410U,world_surface_branch=0x004C6F88U;
inline noargs real_world_sectors=reinterpret_cast<noargs>(world_sectors_addr),
    real_world_alpha=reinterpret_cast<noargs>(world_alpha_addr);
inline bool world_draw_hooks=false,world_draw_profiling=false,world_draw_requested=false,
    world_draw_patch=false;
inline volatile int world_surface_skip_active=0;
inline uint32_t world_skipped_sectors=0,world_skipped_surfaces=0;
inline uintptr_t world_surface_resume=0x004C6F8EU,world_surface_skip=0x004C7793U;
constexpr unsigned char world_surface_original[]={0x0f,0x86,0x05,0x08,0x00,0x00};
__declspec(naked) inline void world_surface_stub() {
    __asm {
        jbe original_skip
        pushfd
        cmp dword ptr [world_surface_skip_active],0
        je original_loop
        inc dword ptr [world_skipped_sectors]
        add dword ptr [world_skipped_surfaces],eax
        popfd
    original_skip:
        jmp dword ptr [world_surface_skip]
    original_loop:
        popfd
        jmp dword ptr [world_surface_resume]
    }
}

struct world_draw_identity {
    uintptr_t world=0,vertices=0,surfaces=0;
    uint32_t vertex_count=0,surface_count=0;
    bool operator==(world_draw_identity const& b) const {
        return world==b.world && vertices==b.vertices && surfaces==b.surfaces &&
            vertex_count==b.vertex_count && surface_count==b.surface_count;
    }
};
inline world_draw_identity world_draw_cached{};
inline unsigned world_draw_warm_frames=0;
inline bool world_draw_token=false;
inline constexpr unsigned world_draw_warm_required=120;
inline void invalidate_world_draw_cache() {
    world_draw_token=false;
    world_draw_warm_frames=0;
    world_draw_cached={};
}
// Renderer publishes only after the main opaque cache path successfully
// submitted ranges. One token is consumed by the next native sector draw.
// This is intentionally NOT a proof of per-surface fallback parity.
inline void publish_world_draw_cache(uintptr_t world,uintptr_t vertices,
    uintptr_t surfaces,uint32_t vertex_count,uint32_t surface_count) {
    if(!world_draw_requested)return;
    world_draw_identity const next{world,vertices,surfaces,vertex_count,surface_count};
    if(!world || !vertices || !surfaces || !vertex_count || !surface_count) {
        invalidate_world_draw_cache();return;
    }
    if(!(next==world_draw_cached))world_draw_warm_frames=0;
    world_draw_cached=next;
    if(world_draw_warm_frames<world_draw_warm_required)++world_draw_warm_frames;
    world_draw_token=true;
}
inline bool world_draw_live_matches() {
    uintptr_t const world=*reinterpret_cast<uint32_t const*>(0x00833A10U);
    if(!world || world!=world_draw_cached.world)return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if(!VirtualQuery(reinterpret_cast<void const*>(world),&mbi,sizeof(mbi)) ||
       mbi.State!=MEM_COMMIT || (mbi.Protect&(PAGE_GUARD|PAGE_NOACCESS)) ||
       world+0xb0U<world ||
       world+0xb0U>reinterpret_cast<uintptr_t>(mbi.BaseAddress)+mbi.RegionSize)
        return false;
    auto read=[&](uintptr_t off) {
        uint32_t value=0;
        std::memcpy(&value,reinterpret_cast<void const*>(world+off),4);
        return value;
    };
    return world_draw_cached.vertex_count==read(0x88U) &&
        world_draw_cached.vertices==read(0x8cU) &&
        world_draw_cached.surface_count==read(0xa8U) &&
        world_draw_cached.surfaces==read(0xacU);
}
struct world_draw_sample {
    uint64_t opaque_calls=0,opaque_ns=0,alpha_calls=0,alpha_ns=0,
        bypass_draws=0,skipped_sectors=0,skipped_surfaces=0;
};
inline world_draw_sample world_draw_data{};
inline clock::time_point world_draw_start{};
inline uint64_t world_draw_frames=0;
inline void __cdecl native_world_sectors() {
    bool const eligible=world_draw_requested && world_draw_patch &&
        world_draw_token && world_draw_live_matches();
    if(world_draw_requested && !eligible)invalidate_world_draw_cache();
    world_draw_token=false;
    bool const skip=eligible && world_draw_warm_frames>=world_draw_warm_required;
    auto const old_active=world_surface_skip_active;
    world_surface_skip_active=skip?1:0;
    world_skipped_sectors=0;world_skipped_surfaces=0;
    auto const begin=world_draw_profiling?clock::now():clock::time_point{};
    real_world_sectors();
    world_surface_skip_active=old_active;
    if(world_draw_profiling) {
        ++world_draw_data.opaque_calls;
        world_draw_data.opaque_ns+=elapsed(begin);
        if(skip)++world_draw_data.bypass_draws;
        world_draw_data.skipped_sectors+=world_skipped_sectors;
        world_draw_data.skipped_surfaces+=world_skipped_surfaces;
    }
}
inline void __cdecl native_world_alpha() {
    if(!world_draw_profiling){real_world_alpha();return;}
    auto const begin=clock::now();
    real_world_alpha();
    ++world_draw_data.alpha_calls;
    world_draw_data.alpha_ns+=elapsed(begin);
}
inline void present_world_draw() {
    if(!world_draw_hooks || !world_draw_profiling)return;
    auto const now=clock::now();
    if(world_draw_start==clock::time_point{}) {
        world_draw_data={};world_draw_start=now;return;
    }
    ++world_draw_frames;
    if(now-world_draw_start<std::chrono::seconds(2))return;
    auto const &d=world_draw_data;
    LOG_INFO("PERF native_world_draw frames=",world_draw_frames,
        " opaque_calls=",d.opaque_calls," alpha_calls=",d.alpha_calls,
        " opaque_inclusive_us_avg=",d.opaque_ns/1000/world_draw_frames,
        " alpha_us_avg=",d.alpha_ns/1000/world_draw_frames,
        " bypass_draws=",d.bypass_draws," skipped_sectors=",d.skipped_sectors,
        " skipped_surface_slots=",d.skipped_surfaces,
        " warm_frames=",world_draw_warm_frames,
        " NOTE=opaque_includes_sector_Things_and_cache_flush;skipped_slots_not_visible_polygons");
    world_draw_data={};world_draw_frames=0;world_draw_start=now;
}
inline bool change_world_draw_hooks(bool attach) {
    LONG err=DetourTransactionBegin();
    if(err!=NO_ERROR)return false;
    err=DetourUpdateThread(GetCurrentThread());
    auto apply=[&](PVOID *original,PVOID hook) {
        if(err==NO_ERROR)err=attach?DetourAttach(original,hook):DetourDetach(original,hook);
    };
    apply(&(PVOID&)real_world_sectors,(PVOID)native_world_sectors);
    apply(&(PVOID&)real_world_alpha,(PVOID)native_world_alpha);
    if(err!=NO_ERROR){DetourTransactionAbort();return false;}
    return DetourTransactionCommit()==NO_ERROR;
}
inline bool install_world_draw(bool known,bool profile,bool requested,bool allowed) {
    if(!profile && !requested)return false;
    constexpr unsigned char sectors_entry[]={0xa1,0x38,0x9e,0x88,0x00,0x83,0xec,0x54};
    constexpr unsigned char alpha_entry[]={0x83,0xec,0x14,0x6a,0x03,0xe8,0xea,0x28,0xf7,0xff};
    constexpr unsigned char before_branch[]={0x8b,0x46,0x24,0x85,0xc0,0xc7,0x44,0x24,0x34,0,0,0,0};
    constexpr unsigned char resume[]={0x8b,0x15,0x10,0x3a,0x83,0x00,0x8b,0x2d,0xb8,0xe5,0x8e,0x00};
    constexpr unsigned char skip[]={0x8b,0x5c,0x24,0x1c,0x8b,0x13,0x81,0xca,0x00,0x00,0x01,0x00};
    if(!known || reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))!=0x00400000U ||
       !entry_matches(world_sectors_addr,sectors_entry) ||
       !entry_matches(world_alpha_addr,alpha_entry) ||
       !direct_call_matches(0x004C6811U,world_sectors_addr) ||
       !direct_call_matches(0x004C682BU,world_alpha_addr)) {
        LOG_WARNING("Native world draw hooks disabled: executable verification failed");return false;
    }
    world_draw_profiling=profile;
    if(requested && allowed &&
       entry_matches(0x004C6F7BU,before_branch) &&
       entry_matches(world_surface_resume,resume) &&
       entry_matches(world_surface_skip,skip))
        world_draw_patch=set_jump(world_surface_branch,world_surface_original,world_surface_stub,true);
    world_draw_requested=requested && allowed && world_draw_patch;
    if(requested && !world_draw_requested)
        LOG_WARNING("Native world draw bypass disabled: requires GPU cache, no native fallback, MAT warmup, pixel lighting and verified surface loop");
    world_draw_hooks=change_world_draw_hooks(true);
    if(!world_draw_hooks) {
        world_draw_requested=false;
        if(world_draw_patch && set_jump(world_surface_branch,world_surface_original,world_surface_stub,false))
            world_draw_patch=false;
        LOG_WARNING("Native world draw Detours transaction failed");
    } else LOG_INFO("Native world draw hooks attached profiling=",profile,
        " bypass=",world_draw_requested," warm_frames=",world_draw_warm_required,
        " NOTE=diagnostic_only;preserves_sector_Things;previous_cache_ready");
    return world_draw_hooks;
}
inline void uninstall_world_draw() {
    world_surface_skip_active=0;world_draw_requested=false;
    invalidate_world_draw_cache();
    if(world_draw_patch && set_jump(world_surface_branch,world_surface_original,world_surface_stub,false))
        world_draw_patch=false;
    if(world_draw_hooks && change_world_draw_hooks(false))world_draw_hooks=false;
}
} // namespace jkgm::native_visibility_profile
