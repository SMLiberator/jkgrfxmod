#include "renderer/planar_reflection_things.hpp"
#include "renderer/global_env_capture.hpp"
#include <cassert>
#include <cstdint>
#include <cstring>
#include <unordered_map>

int main()
{
    using namespace jkgm;
    // Compare against the old per-comparison distance calculation. Re-sort
    // the same records after changing the focus and moving a Thing.
    {
        std::vector<planar_reflection_model_thing> things(6);
        std::array<std::array<float,3>,6> const positions{{
            {{2,3,-4}},{{0,0,0}},{{-1,2,4}},
            {{-2,-3,4}},{{10,-5,8}},{{2,3,4}}
        }};
        for(size_t i=0;i<things.size();++i) {
            things[i].index=uint32_t(i);
            things[i].position=positions[i];
            things[i].capture_distance2=-1.0f;
        }
        auto check=[&](std::array<float,3> const &focus) {
            auto distance2=[&](auto const &t) {
                float sum=0.0f;
                for(unsigned axis=0;axis<3;++axis) {
                    float const d=t.position[axis]-focus[axis];
                    sum+=d*d;
                }
                return sum;
            };
            auto expected=things;
            std::sort(expected.begin(),expected.end(),
                [&](auto const &a,auto const &b) {
                    return distance2(a)<distance2(b);
                });
            sort_reflection_things_by_distance(things,focus);
            assert(things.size()==expected.size());
            for(size_t i=0;i<things.size();++i) {
                assert(things[i].capture_distance2==distance2(things[i]));
                assert(things[i].capture_distance2==distance2(expected[i]));
            }
            // Equal-distance order is intentionally unspecified, but every
            // original Thing (including its placement) must still be present.
            assert(std::is_permutation(things.begin(),things.end(),
                expected.begin(),expected.end(),[](auto const &a,auto const &b) {
                    return a.index==b.index && a.position==b.position;
                }));
        };
        check({{0,0,0}}); // includes equal-distance Things
        check({{9,-3,5}});
        things.front().position={{100,0,0}};
        check({{9,-3,5}});
        things.resize(1);
        check({{0,0,0}});
        things.clear();
        check({{0,0,0}});
    }
    std::unordered_map<uintptr_t,uint8_t> bytes;
    auto put=[&](uintptr_t address,auto const &v) {
        uint8_t src[sizeof(v)];
        std::memcpy(src,&v,sizeof(v));
        for(size_t i=0;i<sizeof(v);++i)bytes[address+i]=src[i];
    };
    auto get=[&](uintptr_t address,void *dst,size_t n)->bool {
        auto *p=static_cast<uint8_t*>(dst);
        for(size_t i=0;i<n;++i) {
            auto it=bytes.find(address+i);
            if(it==bytes.end())return false;
            p[i]=it->second;
        }
        return true;
    };
    constexpr uintptr_t world=0x20000U,sector0=0x30000U;
    constexpr uintptr_t sector1=sector0+0x98U;
    constexpr uintptr_t a=0x40000U,b=0x50000U,c=0x60000U;
    put(world+0x4cU,uint32_t(2));
    put(world+0x50U,uint32_t(sector0));
    put(world+0xbcU,uint32_t(5));
    put(world+0xc0U,int32_t(3));
    put(world+0xc4U,uint32_t(a));
    put(sector0+0x30U,uint32_t(a));
    put(sector1+0x30U,uint32_t(c));
    // Two camera-independent models, one in each sector. A third Thing is
    // disabled; the normal main-camera sector walk may not see sector1.
    auto thing=[&](uintptr_t address,uint32_t idx,uint32_t sector,
                   uint32_t next,uint32_t flags,uint32_t kind) {
        put(address+0x00U,flags);
        put(address+0x04U,idx);
        put(address+0x0cU,kind);
        put(address+0x5cU,sector);
        put(address+0x60U,next);
        put(address+0x74U,uint32_t(idx+100));
        put(address+0xc4U,uint32_t(1));
        put(address+0xc8U,uint32_t(0x70000U+idx*0x100U));
        put(address+0xf8U,int32_t(4)); // rdThing.curGeoMode
        float p[3]={float(idx),float(idx+1U),2.5f};
        for(size_t i=0;i<3;++i)put(address+0xb8U+i*4U,p[i]);
    };
    thing(a,0,sector0,b,0,2);
    thing(b,1,sector0,0,0x80000U,2);
    thing(c,3,sector1,0,0,2);
    planar_reflection_thing_scan scan{};
    assert(collect_planar_reflection_things(get,world,scan));
    assert(scan.error==planar_reflection_thing_error::none);
    assert(scan.sectors==2 && scan.linked_things==3);
    assert(scan.excluded_flags==1 && scan.models.size()==2);
    assert(scan.models[0].thing==a && scan.models[1].thing==c);
    assert(scan.models[0].thing_flags==0U);
    assert(scan.models[1].index==3 && scan.models[1].signature==103);
    assert(scan.models[1].position[0]==3.0f);
    assert(scan.models[0].current_geometry_mode==4U);

    // Shared scratch preserves allocation capacity across probe scans.
    planar_reflection_thing_scan_scratch scratch;
    assert(collect_planar_reflection_things(
        get,world,scan,nullptr,&scratch));
    auto const initial_stamp=scratch.epoch;
    auto const initial_capacity=scratch.index_stamps.size();
    assert(initial_capacity>=5U && scratch.visited.size()==3U);
    assert(collect_planar_reflection_things(
        get,world,scan,nullptr,&scratch));
    assert(scratch.epoch!=initial_stamp);
    assert(scratch.index_stamps.size()==initial_capacity);
    assert(scan.models.size()==2U);
    // Different pointers with a duplicated native index are invalid too.
    put(c+0x04U,uint32_t(0));
    assert(!collect_planar_reflection_things(
        get,world,scan,nullptr,&scratch));
    assert(scan.error==planar_reflection_thing_error::invalid_thing);
    assert(scan.models.empty());
    put(c+0x04U,uint32_t(3));
    assert(collect_planar_reflection_things(
        get,world,scan,nullptr,&scratch));

    // Explicit GeoMode hiding is not main-camera frustum culling.
    // Offscreen reflection discovery must honor it independently.
    put(a+0xf8U,int32_t(0));
    assert(collect_planar_reflection_things(get,world,scan));
    assert(scan.models.size()==1 && scan.excluded_geo_mode==1);
    assert(scan.models[0].thing==c);
    put(a+0xf8U,int32_t(2));
    assert(collect_planar_reflection_things(get,world,scan));
    assert(scan.models.size()==1 && scan.excluded_geo_mode==1);
    put(a+0xf8U,int32_t(3));
    assert(collect_planar_reflection_things(get,world,scan));
    assert(scan.models.size()==2 && scan.models[0].current_geometry_mode==3U);
    put(a+0xf8U,int32_t(7)); // JKGM clamps unsupported high modes to 4.
    assert(collect_planar_reflection_things(get,world,scan));
    assert(scan.models.size()==2 && scan.models[0].current_geometry_mode==4U);
    put(a+0xf8U,int32_t(4));

    // Both explicit Thing hide bits must exclude models from reflections.
    put(a+0x00U,uint32_t(0x10U));
    assert(collect_planar_reflection_things(get,world,scan));
    assert(scan.models.size()==1 && scan.excluded_flags==2U);
    put(a+0x00U,uint32_t(0x80000U));
    assert(collect_planar_reflection_things(get,world,scan));
    assert(scan.models.size()==1 && scan.excluded_flags==2U);
    put(a+0x00U,uint32_t(0));
    // LEVELGEO is ordinary visible 3DO-built environment, not a hide bit.
    put(a+0x00U,uint32_t(0x8U));
    assert(collect_planar_reflection_things(get,world,scan));
    assert(scan.models.size()==2 && scan.excluded_flags==1U);
    assert(scan.models[0].thing_flags==0x8U);
    put(a+0x00U,uint32_t(0));

    // A cycle must fail closed and clear all partial output.
    put(c+0x60U,uint32_t(c));
    assert(!collect_planar_reflection_things(get,world,scan));
    assert(scan.models.empty());
    assert(scan.error==planar_reflection_thing_error::invalid_link);
    put(c+0x60U,uint32_t(0));

    // The malformed owner is not emitted as a renderable 3DO.
    put(c+0x5cU,uint32_t(sector0));
    assert(collect_planar_reflection_things(get,world,scan));
    assert(scan.models.size()==1 && scan.non_models==1);
    put(c+0x5cU,uint32_t(sector1));

    // Inconsistent table count or invalid pointers cannot walk memory.
    put(world+0xbcU,uint32_t(2));
    assert(!collect_planar_reflection_things(get,world,scan));
    assert(scan.error==planar_reflection_thing_error::invalid_world ||
           scan.error==planar_reflection_thing_error::invalid_thing ||
           scan.error==planar_reflection_thing_error::invalid_link);
    put(world+0xbcU,uint32_t(5));
    put(sector0+0x30U,uint32_t(0x42));
    assert(!collect_planar_reflection_things(get,world,scan));
    assert(scan.error==planar_reflection_thing_error::invalid_link);
    put(sector0+0x30U,uint32_t(a));

    // Non-model rdThing (sprite), destroyed and camera Things are not 3DOs.
    put(a+0xc4U,uint32_t(2));
    assert(collect_planar_reflection_things(get,world,scan));
    assert(scan.models.size()==1 && scan.non_models==1);
    put(a+0xc4U,uint32_t(1));
    put(a+0x0cU,uint32_t(1));
    assert(collect_planar_reflection_things(get,world,scan));
    assert(scan.models.size()==1 && scan.excluded_flags==2);
    // Ghosts with normal visible geometry must be skipped by reflections,
    // including main-view fallback meshes and camera-to-MAT feeds.
    put(a+0x0cU,uint32_t(8));
    assert(collect_planar_reflection_things(get,world,scan));
    assert(scan.models.size()==1 && scan.excluded_flags==2);
    assert(collect_planar_reflection_things(get,world,scan,nullptr,nullptr,false));
    assert(scan.models.size()==1 && scan.models[0].thing==c);
    uint64_t const ghost_owner=(uint64_t(uint32_t(a))<<32)|100U;
    assert(reflection_excluded_thing_owner(get,ghost_owner));
    assert(!reflection_excluded_thing_owner(get,ghost_owner+1U));
    assert(!reflection_excluded_thing_owner(get,0U));
    reflection_thing_exclusion_cache excluded;
    assert(excluded.excluded(get,ghost_owner));
    put(a+0x0cU,uint32_t(7));
    assert(excluded.excluded(get,ghost_owner)); // invocation-local snapshot
    assert(!reflection_excluded_thing_owner(get,ghost_owner));
    put(a+0x0cU,uint32_t(1));
    assert(reflection_excluded_thing_owner(get,ghost_owner));
    // On-demand EnvMaps capture Cog 3DOs, including LEVELGEO and PATH.
    // Both the offscreen scan and main-camera fallback use this same test.
    put(c+0x0cU,uint32_t(7)); // Cog
    put(c+0x10U,uint32_t(0)); // movetype none
    put(c+0x34U,uint32_t(0)); // no moving parent
    put(c+0xd8U,uint32_t(0)); // rdThing puppet
    put(c+0x108U,uint32_t(c)); // rdThing->SithThing owner
    put(c+0x128U,uint32_t(0)); // animation class
    put(c+0x12cU,uint32_t(0)); // SithThing puppet
    uint64_t const static_owner=(uint64_t(uint32_t(c))<<32)|103U;
    assert(global_env_capture_static_thing(get,static_owner));
    put(c+0x0cU,uint32_t(8)); // Ghost is intentionally not captured
    assert(!global_env_capture_static_thing(get,static_owner));
    for(uint32_t kind : {2U,3U,4U,5U,6U,9U,10U,11U}) {
        put(c+0x0cU,kind);
        assert(!global_env_capture_static_thing(get,static_owner));
    }
    put(c+0x0cU,uint32_t(7));
    put(c+0x10U,uint32_t(1)); // physics is excluded
    assert(!global_env_capture_static_thing(get,static_owner));
    put(c+0x10U,uint32_t(2)); // PATH is included at its current pose
    assert(global_env_capture_static_thing(get,static_owner));
    put(c+0x10U,uint32_t(0));
    for(uint32_t attached : {0x2U,0x4U,0x80U}) {
        put(c+0x34U,attached);
        assert(!global_env_capture_static_thing(get,static_owner));
    }
    put(c+0x34U,uint32_t(0));
    // Assigned puppet/animation resources alone do not imply movement.
    for(uintptr_t offset : {uintptr_t(0xd8U),uintptr_t(0x128U),
                            uintptr_t(0x12cU)}) {
        put(c+offset,uint32_t(1));
        assert(global_env_capture_static_thing(get,static_owner));
        put(c+offset,uint32_t(0));
    }
    put(c+0x74U,uint32_t(104)); // recycled native Thing
    assert(!global_env_capture_static_thing(get,static_owner));
    put(c+0x74U,uint32_t(103));
    put(c+0x108U,uint32_t(a)); // detached rdThing
    assert(!global_env_capture_static_thing(get,static_owner));
    put(c+0x108U,uint32_t(c));
    // 0x8 is the LEVELGEO flag, not an exclusion condition.
    put(c+0x00U,uint32_t(0x8U));
    assert(global_env_capture_static_thing(get,static_owner));
    for(uint32_t hidden : {0x2U,0x10U,0x20U,0x80000U,0x8U|0x10U}) {
        put(c+0x00U,hidden);
        assert(!global_env_capture_static_thing(get,static_owner));
    }
    put(c+0x00U,uint32_t(0));
    assert(global_env_capture_static_thing(get,static_owner));
    assert(!global_env_capture_static_thing(get,0U));
    assert(!global_env_capture_static_thing(get,
        (uint64_t(0xdead0000U)<<32)|103U));
    return 0;
}
