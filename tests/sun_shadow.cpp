#include "renderer/sun_shadow.hpp"
#include "renderer/sun_baked_registry.hpp"
#include "renderer/sun_sky_caster_mask.hpp"
#include "renderer/sun_sky_surface.hpp"
#include "renderer/sun_skybox_thing.hpp"
#include <cassert>
#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <unordered_set>
#include <map>

using namespace jkgm;

static void test_sun_baked_registry()
{
    sun_baked_registry registry;
    sun_baked_owner car{};
    car.owner=0x123400000001ULL;car.model=100;car.geoset=-1;
    car.placement[0]=car.placement[4]=car.placement[8]=1.0f;
    registry.begin();
    assert(!registry.previous(3,car));
    registry.remember(3,car,42);
    registry.begin();
    assert(registry.previous(3,car)==42 && !registry.previous(4,car));
    auto changed=car;
    ++changed.owner; // same slot and address, new native signature
    assert(!registry.previous(3,changed));
    changed=car;changed.model++;
    assert(!registry.previous(3,changed));
    changed=car;changed.flags^=0x10U;
    assert(!registry.previous(3,changed));
    changed=car;changed.geoset=0;
    assert(!registry.previous(3,changed));
    changed=car;changed.placement[9]=0.00001f;
    assert(!registry.previous(3,changed));
    changed=car;changed.placement[4]=-1.0f;
    assert(!registry.previous(3,changed));
    registry.begin(); // hidden, missing, moving or no longer eligible
    assert(!registry.previous(3,car));

    struct source {uint64_t id;};
    source original{42},replacement{43};
    source *live=&original;
    uint32_t cuts[3]{};
    uint32_t cut=0;
    bool readable=true;
    auto read=[&](uint32_t count) {
        cuts[1]=cut;
        return readable && count==3;
    };
    auto verify=[&](uint32_t &count)->source * {
        count=3;
        return read(count)?live:nullptr;
    };
    sun_baked_registry_stats stats{};
    sun_baked_source_pass<source> pass;
    auto resolve=[&](sun_baked_owner const &input,bool audit=false) {
        return pass.resolve(42,input,cuts,read,verify,audit,stats);
    };
    assert(resolve(car)==live && stats.full_checks==1);
    auto clone=car;
    ++clone.owner;
    assert(resolve(clone)==live && stats.hits==1 && stats.full_checks==1);
    // A shared geometry ID alone cannot prove model or GeoSet identity.
    changed=clone;changed.model++;
    assert(resolve(changed)==live && stats.full_checks==2);
    changed=clone;changed.geoset=1;
    assert(resolve(changed)==live && stats.full_checks==3);
    cut=1;live=&replacement;
    assert(resolve(clone)==live && stats.cut_misses==1);
    readable=false;
    assert(!resolve(clone) && stats.cut_misses==2);
    readable=true;cut=0;live=&original;
    assert(resolve(clone,true)==live && stats.audits==1 && !stats.mismatches);
    live=nullptr;
    assert(!resolve(clone,true) && stats.mismatches==1);
    assert(!resolve(clone)); // disagreement shuts off reuse
    // A new validation must refresh mesh, pose and material revisions
    // even with an unchanged owner and a previous source ID.
    sun_baked_source_pass<source> next;
    sun_baked_registry_stats fresh{};
    live=&replacement;
    assert(next.resolve(42,car,cuts,read,verify,false,fresh)==live);
    assert(next.resolve(42,clone,cuts,read,verify,false,fresh)==live);
    assert(fresh.full_checks==2 && !fresh.hits);
    assert(next.resolve(43,clone,cuts,read,verify,false,fresh)==live);
    assert(fresh.hits==1);
}

int main()
{
    test_sun_baked_registry();
    {
        // Identity lookup is unaffected by submission order; different
        // owners and geometry snapshots remain distinct.
        std::map<sun_shadow_static_cache_key,int> slots;
        slots[{1,10,100}]=42;slots[{2,10,100}]=17;
        assert(slots.at({2,10,100})==17 && slots.at({1,10,100})==42);
        assert(slots.count({1,10,101})==0 && slots.count({1,11,100})==0);
        sun_shadow_owner_signatures before,after;
        std::array<float,12> pose{};
        before[1].add(10);before[2].add(20);before[3].add(30);
        before[4].add_instance(10,pose);before[4].add(40);
        after[3].add(30);after[5].add(50);
        pose[0]=1.f;
        after[4].add_instance(10,pose);after[4].add(41);
        auto delta=sun_shadow_compare_owners(before,after,{2,3,4,5});
        assert(delta.added==1 && delta.removed==2 && delta.removed_not_submitted==1);
        assert(delta.changed==1 && delta.pose_changed==1 && delta.other_changed==0);
        after[3].add(31);
        delta=sun_shadow_compare_owners(before,after,{2,3,4,5});
        assert(delta.changed==2 && delta.group_count_changed==1);
        sun_shadow_owner_signatures a,b;
        a[1].add(9);a[1].add(7);b[1].add(7);b[1].add(9);
        assert(sun_shadow_compare_owners(a,b,{1}).changed==0);
    }
    // Only a sky-flagged non-adjoin is a physical sunlight aperture.
    // Rendering GeoMode is deliberately irrelevant to this predicate.
    assert(sun_sky_surface_eligible(0x200U,0U));
    assert(sun_sky_surface_eligible(0x400U,0U));
    assert(sun_sky_surface_eligible(0x600U,0U));
    assert(!sun_sky_surface_eligible(0U,0U));
    assert(!sun_sky_surface_eligible(0x200U,0x123400U));
    assert(!sun_sky_surface_eligible(0x400U,0x123400U));
    // Active 128x128 pruning uses a conservative light-space XY mask.
    sun_shadow_projection tile_view{};
    tile_view.origin={{0.0f,0.0f,0.0f}};
    tile_view.right={{1.0f,0.0f,0.0f}};
    tile_view.up={{0.0f,1.0f,0.0f}};
    tile_view.forward={{0.0f,0.0f,1.0f}};
    tile_view.width=32.0f;
    tile_view.height=32.0f;
    tile_view.range=20.0f;
    std::vector<decal_vec3> sky_quad={
        {{15.0f,15.0f,4.0f}},{{17.0f,15.0f,4.0f}},
        {{17.0f,17.0f,4.0f}},{{15.0f,17.0f,4.0f}}};
    // Preserve casters beneath sky while rejecting XY-incompatible faces.
    sun_sky_caster_fast_mask fast{};
    fast.reset(tile_view);
    fast.include_polygon(sky_quad);
    assert(fast.valid && !fast.fail_open);
    assert(fast.may_overlap(sky_quad));
    assert(fast.may_overlap(std::vector<decal_vec3>{
        {{15.0f,15.0f,-30.0f}},{{17.0f,15.0f,-30.0f}},
        {{17.0f,17.0f,-30.0f}}}));
    assert(!fast.may_overlap(std::vector<decal_vec3>{
        {{1.0f,1.0f,0.0f}},{{2.0f,1.0f,0.0f}},
        {{2.0f,2.0f,0.0f}}}));
    auto const mask_hash=fast.signature();
    fast.reset(tile_view);
    fast.include_polygon(sky_quad);
    assert(fast.signature()==mask_hash);
    // Sky slightly beyond the orthographic border can be dilated into
    // the cascade: both opening and border receivers must remain.
    fast.reset(tile_view);
    std::vector<decal_vec3> edge_sky={
        {{-0.1f,15.0f,1.0f}},{{-0.05f,15.0f,1.0f}},
        {{-0.05f,17.0f,1.0f}},{{-0.1f,17.0f,1.0f}}};
    fast.include_polygon(edge_sky);
    assert(fast.may_overlap(std::vector<decal_vec3>{
        {{0.01f,15.0f,1.0f}},{{0.1f,15.0f,1.0f}},
        {{0.1f,17.0f,1.0f}}}));
    fast.mark_all();
    assert(fast.fail_open && fast.may_overlap(std::vector<decal_vec3>{
        {{1.0f,1.0f,0.0f}},{{2.0f,1.0f,0.0f}},
        {{2.0f,2.0f,0.0f}}}));
    // A zero interval keeps the original per-frame validation. An active
    // interval only skips while the map remains usable and inside deadline.
    assert(sun_shadow_cascade_validation_due(0.0,0.0,true));
    assert(!sun_shadow_cascade_validation_due(0.0,0.1,true));
    assert(!sun_shadow_cascade_validation_due(0.099,0.1,true));
    assert(sun_shadow_cascade_validation_due(0.1,0.1,true));
    assert(sun_shadow_cascade_validation_due(0.03,0.1,false));
    assert(sun_shadow_cascade_validation_due(
        std::numeric_limits<double>::infinity(),0.1,true));
    assert(sun_shadow_cascade_validation_due(-1.0,0.1,true));
    {
        sun_shadow_validation_schedule schedule;
        using clock=sun_shadow_validation_schedule::clock;
        auto at=[](int ms) { return clock::time_point{}+std::chrono::milliseconds(ms); };
        std::array<bool,2> const covered{{true,true}};
        auto work=schedule.plan(at(0),1.0,covered);
        assert(work.check[0] && work.check[1]);
        schedule.finish(at(0),work,true);
        assert(!schedule.plan(at(100),1.0,covered).any());

        // Repeated far-only coverage misses must never postpone near checks.
        for(int ms:{200,500,800}) {
            work=schedule.plan(at(ms),1.0,{{true,false}});
            assert(!work.check[0] && work.check[1] && !work.timer_due[1]);
            schedule.finish(at(ms),work,true);
        }
        work=schedule.plan(at(1000),1.0,covered);
        assert(work.check[0] && work.timer_due[0] && !work.check[1]);
        schedule.finish(at(1000),work,true);
        work=schedule.plan(at(1200),1.0,{{false,true}});
        assert(work.check[0] && !work.check[1]);
        schedule.finish(at(1200),work,true);
        assert(!schedule.plan(at(1799),1.0,covered).any());
        work=schedule.plan(at(1800),1.0,covered);
        assert(!work.check[0] && work.check[1] && work.timer_due[1]);
        auto const mixed=schedule.plan(at(1800),1.0,{{false,true}});
        assert(mixed.check[0] && mixed.check[1] && !mixed.timer_due[0]);
        schedule.finish(at(1800),work,false);
        work=schedule.plan(at(1801),1.0,covered);
        assert(work.check[0] && work.check[1]);
        schedule.finish(at(1801),work,true);
        work=schedule.plan(at(1802),1.0,{{false,false}});
        assert(work.check[0] && work.check[1]);
        work=schedule.plan(at(1802),0.0,covered);
        assert(work.check[0] && work.check[1]);
    }
    // Optional sun range: zero keeps the old unlimited behaviour; a positive
    // range clamps the far cascade and fades added sun out completely.
    assert(thing_casts_sun_shadows(0U));
    // 0x20 switches the GPU-cached model's Thing point lights to
    // JK-style Gouraud/vertex lighting. HUDs are always exempt; a
    // regular model with any other flag retains its configured pixel path.
    assert(!thing_uses_skybox_vertex_lights(0U,false));
    assert(thing_uses_skybox_vertex_lights(thingflag_skybox,false));
    assert(thing_uses_skybox_vertex_lights(thingflag_skybox|0x100U,false));
    assert(!thing_uses_skybox_vertex_lights(thingflag_skybox,true));
    assert(!thing_uses_skybox_vertex_lights(0x10U,false));
    assert(!thing_casts_sun_shadows(0x10U));
    assert(!thing_casts_sun_shadows(0x20U));
    assert(!thing_casts_sun_shadows(0x80000U));
    assert(!thing_casts_sun_shadows(0x10U|0x80000U));
    assert(thing_casts_sun_shadows(0x8U|0x4000000U));
    // More than 16 nearby dynamic lights can force a visible 3DO mesh
    // back to JK's native path, without disqualifying it as a sun caster.
    // Both stationary level architecture and moving models need their own
    // GPU depth-only sidecar; 0x20 remains a strict caster exclusion.
    assert(sun_shadow_native_sidecar_needed(
        false,false,true,true,false,true,123U,0U));
    assert(sun_shadow_native_sidecar_needed(
        false,false,true,true,true,false,123U,0U));
    assert(!sun_shadow_native_sidecar_needed(
        false,false,true,true,false,false,123U,0U));
    assert(!sun_shadow_native_sidecar_needed(
        true,false,true,true,false,true,123U,0U));
    assert(!sun_shadow_native_sidecar_needed(
        false,false,true,true,false,true,123U,0x20U));
    assert(!sun_shadow_native_sidecar_needed(
        false,true,true,true,false,true,123U,0U));
    assert(!sun_shadow_native_sidecar_needed(
        false,false,true,true,false,true,0U,0U));

    assert(!thing_shadow_geomode_visible(0,4));
    assert(!thing_shadow_geomode_visible(2,4));
    assert(!thing_shadow_geomode_visible(4,2));
    assert(thing_shadow_geomode_visible(3,3));
    assert(thing_shadow_geomode_visible(4,4));
    assert(sun_shadow_effective_far_distance(128.0f,0.0f)==128.0f);
    assert(sun_shadow_effective_far_distance(128.0f,64.0f)==64.0f);
    assert(sun_shadow_effective_far_distance(128.0f,256.0f)==128.0f);
    assert(sun_shadow_effective_far_distance(
        128.0f,std::numeric_limits<float>::quiet_NaN())==128.0f);
    assert(sun_range_fade(5000.0f,0.0f)==1.0f);
    assert(sun_range_fade(0.0f,100.0f)==1.0f);
    assert(sun_range_fade(85.0f,100.0f)==1.0f);
    assert(sun_range_fade(92.5f,100.0f)>0.49f &&
           sun_range_fade(92.5f,100.0f)<0.51f);
    assert(sun_range_fade(100.0f,100.0f)==0.0f);
    assert(sun_range_fade(250.0f,100.0f)==0.0f);
    assert(sun_range_fade(90.0f,100.0f)>sun_range_fade(95.0f,100.0f));

    std::unordered_set<uint64_t> owners{0x1111222233334444ULL};
    assert(!sun_shadow_caster_in_static_cascades(
        0x1111222233334444ULL,owners));
    assert(sun_shadow_caster_in_static_cascades(
        0x1111222233334445ULL,owners));
    assert(sun_shadow_caster_in_static_cascades(0,owners));
    owners.clear();
    assert(sun_shadow_caster_in_static_cascades(
        0x1111222233334444ULL,owners));
    // The geometry cache is exact: any Thing, mesh, group-count or even
    // sub-epsilon transform change must force bounds/hash recomputation.
    std::array<float,12> const pose{{1,0,0,0,1,0,0,0,1,10,20,30}};
    auto moved=pose;
    moved[9]+=0.00001f;
    auto const reuse=[&](uint64_t owner,uint64_t id,uintptr_t geometry,
                          std::array<float,12> const &current,size_t groups,
                          bool dynamic) {
        return sun_shadow_static_geometry_reusable(
            owner,id,geometry,current,groups,
            1234,6789,0x12345U,pose,12,dynamic);
    };
    assert(reuse(1234,6789,0x12345U,pose,12,false));
    assert(!reuse(0,6789,0x12345U,pose,12,false));
    assert(!reuse(1235,6789,0x12345U,pose,12,false));
    assert(!reuse(1234,6790,0x12345U,pose,12,false));
    assert(!reuse(1234,6789,0x12346U,pose,12,false));
    assert(!reuse(1234,6789,0x12345U,moved,12,false));
    assert(!reuse(1234,6789,0x12345U,pose,13,false));
    assert(!reuse(1234,6789,0x12345U,pose,12,true));
    // Cached cutout groups must invalidate on every live hash input.
    auto const cutout=sun_shadow_cutout_signature_inputs(
        0.5f,1.0f,0.0f,0.0f,0.25f);
    assert(cutout==sun_shadow_cutout_signature_inputs(
        0.5f,1.0f,0.0f,0.0f,0.25f));
    assert(cutout!=sun_shadow_cutout_signature_inputs(
        0.6f,1.0f,0.0f,0.0f,0.25f));
    assert(cutout!=sun_shadow_cutout_signature_inputs(
        0.5f,0.9f,0.0f,0.0f,0.25f));
    assert(cutout!=sun_shadow_cutout_signature_inputs(
        0.5f,1.0f,0.1f,0.0f,0.25f));
    assert(cutout!=sun_shadow_cutout_signature_inputs(
        0.5f,1.0f,0.0f,0.1f,0.25f));
    assert(cutout!=sun_shadow_cutout_signature_inputs(
        0.5f,1.0f,0.0f,0.0f,0.5f));
    // Float equality would miss this difference in the original hash.
    assert(sun_shadow_cutout_signature_inputs(
        0.5f,1.0f,+0.0f,0.0f,0.25f)!=
           sun_shadow_cutout_signature_inputs(
        0.5f,1.0f,-0.0f,0.0f,0.25f));
    // Static architectural Things are reusable, but movers, unknown owners,
    // disabled caching and missing FBOs always use the live 3DO pass.
    assert(sun_shadow_cache_stationary_model(1234,false,true,true));
    assert(!sun_shadow_cache_stationary_model(1234,true,true,true));
    assert(!sun_shadow_cache_stationary_model(0,false,true,true));
    assert(!sun_shadow_cache_stationary_model(1234,false,false,true));
    assert(!sun_shadow_cache_stationary_model(1234,false,true,false));
    // Exact transformed bounds for translated, rotated, and mirrored models.
    auto const xform=sun_shadow_transformed_aabb(
        {{-2.0f,-1.0f,-3.0f}},{{4.0f,5.0f,7.0f}},
        {{0.0f,-2.0f,0.0f,1.0f,0.0f,0.0f,0.0f,0.0f,-1.0f,
          10.0f,20.0f,30.0f}});
    assert(std::fabs(xform.low[0]-9.0f)<0.0001f);
    assert(std::fabs(xform.high[0]-15.0f)<0.0001f);
    assert(std::fabs(xform.low[1]-12.0f)<0.0001f);
    assert(std::fabs(xform.high[1]-24.0f)<0.0001f);
    assert(std::fabs(xform.low[2]-23.0f)<0.0001f);
    assert(std::fabs(xform.high[2]-33.0f)<0.0001f);
    // Sun projection bounds must match actual depth-caster materials.
    // Large non-orthonormal legacy VFX transforms are valid for rendering,
    // but a non-casting emissive/blended MAT must never enlarge the global
    // light-space Z span or invalidate the two cascades.
    assert(sun_shadow_material_casts_depth(1,false,false,1.0f,false));
    assert(sun_shadow_material_casts_depth(1,false,false,1.0f,true));
    assert(!sun_shadow_material_casts_depth(1,false,true,1.0f,false));
    assert(!sun_shadow_material_casts_depth(1,true,false,1.0f,false));
    assert(!sun_shadow_material_casts_depth(1,false,false,0.6f,false));
    assert(!sun_shadow_material_casts_depth(0,false,false,1.0f,false));
    assert(!sun_shadow_material_casts_depth(0,false,false,1.0f,true));
    decal_world_geometry projection_world{};
    projection_world.valid_world=true;
    decal_volume_aabb static_caster{{
        {-4.0f,-4.0f,-4.0f}},{{4.0f,4.0f,4.0f}}};
    auto const scaled_vfx=sun_shadow_transformed_aabb(
        {{-1.0f,-1.0f,-1.0f}},{{1.0f,1.0f,1.0f}},
        {{100.0f,0.0f,0.0f,0.0f,100.0f,0.0f,0.0f,0.0f,100.0f,
          0.0f,0.0f,0.0f}});
    std::vector<decal_volume_aabb> casters{static_caster};
    if(sun_shadow_material_casts_depth(1,false,true,1.0f,false))
        casters.push_back(scaled_vfx);
    sun_shadow_projection baseline{},filtered{},polluted{};
    assert(make_sun_shadow_projection(
        projection_world,{{0.0f,0.0f,1.0f}},baseline,{static_caster}));
    assert(make_sun_shadow_projection(
        projection_world,{{0.0f,0.0f,1.0f}},filtered,casters));
    assert(make_sun_shadow_projection(
        projection_world,{{0.0f,0.0f,1.0f}},polluted,
        {static_caster,scaled_vfx}));
    assert(std::fabs(filtered.range-baseline.range)<1.0e-4f);
    assert(polluted.range>baseline.range*10.0f);

    // Empty-world data is a valid shadow shell for 3DO-only levels.
    constexpr uintptr_t world_addr=0x120000U;
    std::array<unsigned char,0xb0> header{};
    decal_native_read read=[&](uintptr_t addr,void *out,size_t size) {
        if(addr<world_addr || addr-world_addr>header.size() ||
           size>header.size()-(addr-world_addr))return false;
        std::memcpy(out,header.data()+(addr-world_addr),size);
        return true;
    };
    // rdThing.pThing -> SithThing.flags must be checked on the current
    // owner, not on rdMesh (whose geometry can be shared between Things).
    std::array<unsigned char,0x120> thing{};
    uint32_t const type=5,identity=1234,skybox=thingflag_skybox;
    uint32_t const owner=uint32_t(world_addr);
    std::memcpy(thing.data(),&skybox,4);
    std::memcpy(thing.data()+0x0c,&type,4);
    std::memcpy(thing.data()+0x74,&identity,4);
    std::memcpy(thing.data()+0xc4+0x44,&owner,4);
    auto native_read=[&](uintptr_t addr,void *out,size_t n) {
        if(addr<world_addr || addr-world_addr>thing.size() ||
           n>thing.size()-(addr-world_addr))return false;
        std::memcpy(out,thing.data()+(addr-world_addr),n);
        return true;
    };
    uint32_t flags=0;
    assert(read_native_model_thing_flags(native_read,world_addr+0xc4,flags));
    assert(flags==thingflag_skybox && !thing_casts_sun_shadows(flags));
    flags=~0U;
    assert(!read_native_model_thing_flags(
        native_read,world_addr+0xc8,flags));
    assert(flags==0U && thing_casts_sun_shadows(flags));
    // Runtime COG bit changes take effect without resnapshotting rdMesh.
    uint32_t ordinary_flags=0;
    std::memcpy(thing.data(),&ordinary_flags,4);
    assert(read_native_model_thing_flags(native_read,world_addr+0xc4,flags));
    assert(thing_casts_sun_shadows(flags));

    decal_world_geometry world{};
    assert(world.load(read,world_addr,250000U,true));
    assert(world.valid_world && world.receivers.empty());
    assert(world.matches(read,world_addr));
    spotlight_shadow_static_mesh mesh{};
    assert(build_spotlight_shadow_static_mesh(world,mesh));
    assert(mesh.indices.empty());
    decal_world_geometry decals{};
    assert(!decals.load(read,world_addr,250000U,false));
    // A model-built level can have no usable native world receivers.
    decal_volume_aabb architecture{};
    architecture.low={{100.0f,200.0f,0.0f}};
    architecture.high={{120.0f,220.0f,0.0f}};
    sun_shadow_projection projection{};
    assert(make_sun_shadow_projection(world,{{0.0f,0.0f,1.0f}},
                                      projection,{architecture}));
    auto near=sun_shadow_clip(projection,{{110.0f,210.0f,0.0f}});
    assert(near.x>-1.0f && near.x<1.0f);
    assert(near.y>-1.0f && near.y<1.0f);
    assert(near.z>-1.0f && near.z<1.0f);

    // Nearby view coverage stays compact even with a distant level shell.
    assert(fit_sun_shadow_to_camera(projection,{{105.0f,205.0f,2.0f}},
        {{1.0f,0.0f,0.0f}},{{0.0f,0.0f,1.0f}},
        {{0.0f,1.0f,0.0f}},0.5f,0.4f,20.0f));
    assert(projection.width<50.0f && projection.height<50.0f);
    assert(stabilize_sun_shadow_projection(projection,512U));
    assert(!stabilize_sun_shadow_projection(projection,0U));
    // Near and far maps share caster depth but fit different screen regions.
    auto near_projection=projection;
    auto far_projection=projection;
    assert(fit_sun_shadow_to_camera(near_projection,{{105.0f,205.0f,2.0f}},
        {{1.0f,0.0f,0.0f}},{{0.0f,0.0f,1.0f}},
        {{0.0f,1.0f,0.0f}},0.5f,0.4f,sun_shadow_near_distance));
    assert(fit_sun_shadow_to_camera(far_projection,{{105.0f,205.0f,2.0f}},
        {{1.0f,0.0f,0.0f}},{{0.0f,0.0f,1.0f}},
        {{0.0f,1.0f,0.0f}},0.5f,0.4f,sun_shadow_far_distance));
    assert(sun_shadow_projection_covers_camera(
        near_projection,{{105.0f,205.0f,2.0f}},
        {{1.0f,0.0f,0.0f}},{{0.0f,0.0f,1.0f}},
        {{0.0f,1.0f,0.0f}},0.5f,0.4f,sun_shadow_near_distance));
    assert(!sun_shadow_projection_covers_camera(
        near_projection,{{205.0f,305.0f,2.0f}},
        {{1.0f,0.0f,0.0f}},{{0.0f,0.0f,1.0f}},
        {{0.0f,1.0f,0.0f}},0.5f,0.4f,sun_shadow_near_distance));
    assert(near_projection.width<far_projection.width);
    assert(near_projection.height<far_projection.height);
    assert(near_projection.range==far_projection.range);
    // The near cascade gets four times the previous linear shadow density
    // over the same 1024x1024 map area, and blends over its final two units.
    assert(sun_shadow_near_distance==16.0f);
    assert(sun_shadow_blend_start==13.0f);
    assert(sun_shadow_blend_end==15.0f);
    assert(sun_shadow_blend_start<sun_shadow_blend_end);
    assert(sun_shadow_blend_end<sun_shadow_near_distance);
    // A world-space texel is far smaller in the local cascade even though
    // both textures have the same pixel dimensions.
    assert(near_projection.width/1024.0f < far_projection.width/1024.0f);
    assert(near_projection.height/1024.0f < far_projection.height/1024.0f);
    assert(stabilize_sun_shadow_projection(near_projection,512U));
    assert(stabilize_sun_shadow_projection(far_projection,512U));
    // Reusing a cached depth layer requires matching every projection
    // component: even a rotated light with the same origin/extent is wrong.
    assert(sun_shadow_same_projection(near_projection,near_projection));
    auto altered_projection=near_projection;
    altered_projection.width+=0.01f;
    assert(!sun_shadow_same_projection(near_projection,altered_projection));
    altered_projection=near_projection;
    altered_projection.forward[0]+=0.01f;
    assert(!sun_shadow_same_projection(near_projection,altered_projection));
    altered_projection=near_projection;
    altered_projection.origin[1]+=0.01f;
    assert(!sun_shadow_same_projection(near_projection,altered_projection));
    assert(!sun_shadow_same_projection(
        near_projection,near_projection,-0.01f));
    auto visible=sun_shadow_clip(projection,{{105.0f,215.0f,2.0f}});
    assert(visible.x>-1.0f && visible.x<1.0f);
    assert(visible.y>-1.0f && visible.y<1.0f);

    decal_volume_aabb actor{};
    actor.low={{107.0f,208.0f,1.0f}};
    actor.high={{108.0f,209.0f,3.0f}};
    sun_shadow_projection object_shadow{};
    assert(make_sun_dynamic_shadow_projection(projection,actor,object_shadow));
    assert(object_shadow.width>0.0f && object_shadow.height>0.0f);
    assert(object_shadow.range==projection.range);
    auto actor_point=sun_shadow_clip(object_shadow,{{107.5f,208.5f,2.0f}});
    assert(actor_point.x>=-1.0f && actor_point.x<=1.0f);
    assert(actor_point.y>=-1.0f && actor_point.y<=1.0f);
    assert(!make_sun_dynamic_shadow_projection(projection,actor,object_shadow,-1.0f));
    // A small native shell must not crop the remote 3DO architecture.
    decal_world_surface_geometry shell{};
    shell.polygon={{{0.0f,0.0f,0.0f}},{{1.0f,0.0f,0.0f}},
                   {{0.0f,1.0f,0.0f}}};
    world.receivers.push_back(shell);
    assert(make_sun_shadow_projection(world,{{0.0f,0.0f,1.0f}},
                                      projection,{architecture}));
    near=sun_shadow_clip(projection,{{110.0f,210.0f,0.0f}});
    assert(near.x>-1.0f && near.x<1.0f);
    assert(near.y>-1.0f && near.y<1.0f);
    assert(near.z>-1.0f && near.z<1.0f);
}
