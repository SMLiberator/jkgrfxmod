#pragma once
// Development-only native 3DO GPU bypass. Each immutable mesh is copied once,
// including UV seams and per-face material references. Transforms are dynamic.
#include "texture_units.hpp"
#include "gpu_3do_compat.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cmath>
#include <limits>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

namespace jkgm {
    struct gpu_3do_vertex {
        float x,y,z;
        float u,v; // source MAT UVs, in original texture pixels
        float nx,ny,nz; // mesh-local face normal (G-buffer)
        float static_light; // immutable .3DO vertex intensity
        float lnx,lny,lnz; // mesh-local vertex normal for Gouraud illumination
        float fax,fay,faz; // face's first vertex: JK diffuse light anchor
        float face_extra; // .3DO per-face extra light
        float light_mode; // 0=fully lit, 1=not lit, 2=diffuse, 3=Gouraud
        float cr,cg,cb; // immutable RGB vertex tint from patched JK .rgbx mesh
    };
    static_assert(sizeof(gpu_3do_vertex)==80,"Unexpected GPU vertex stride");

    // Match rdCamera's native storage capacity; no separate receiver budget.
    constexpr unsigned gpu_3do_max_lights=64;
    inline constexpr bool gpu_3do_inline_light_storage=false;
    // Samplers in the 3DO fragment program must not alias different
    // texture types. MATs/decals occupy 0..11, spotlight cookies 12..15,
    // and translucent sun shadow maps 16..18. The sector plane buffer is
    // the next unshared unit, even when the JSON option is disabled.
    constexpr int gpu_3do_sector_plane_texture_unit=
        texture_units::forward_sector_buffer;
    struct gpu_3do_light {
        std::array<float,3> local_position{};
        float radius=0.0f;
        float intensity=0.0f;
        uint32_t native_id=0; // rdCamera light index for SideMat tint lookup
    };
    struct gpu_3do_face_plane {
        std::array<float,3> anchor{};
        std::array<float,3> normal{};
    };
    // Use the final emitted index winding, not the authored lighting
    // normal. Double precision avoids overflow/underflow while forming
    // the cross product from finite float positions. Degenerate or invalid
    // triangles must fail open rather than supply a rejecting plane.
    inline bool gpu_3do_make_triangle_plane(
        std::array<float,3> const &a,std::array<float,3> const &b,
        std::array<float,3> const &c,gpu_3do_face_plane &out)
    {
        std::array<double,3> u{},v{};
        for(size_t i=0;i<3;++i) {
            if(!std::isfinite(a[i]) || !std::isfinite(b[i]) ||
               !std::isfinite(c[i]))return false;
            u[i]=double(b[i])-a[i];v[i]=double(c[i])-a[i];
        }
        std::array<double,3> n{{u[1]*v[2]-u[2]*v[1],
            u[2]*v[0]-u[0]*v[2],u[0]*v[1]-u[1]*v[0]}};
        double const len=std::sqrt(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]);
        if(!(len>0.0) || !std::isfinite(len))return false;
        out.anchor=a;
        for(size_t i=0;i<3;++i)out.normal[i]=float(n[i]/len);
        return true;
    }
    // Separate hot culling data from the original anchors, which are
    // still needed by geometry transforms and exact edge-on fallback.
    struct gpu_3do_compact_face_plane {
        float nx,ny,nz,d;
    };
    static_assert(sizeof(gpu_3do_compact_face_plane)==16,
                  "Unexpected compact face-plane stride");
    struct gpu_3do_compact_plane_cache {
        std::vector<gpu_3do_compact_face_plane> planes;
        double max_anchor=0.0,max_normal=0.0;
        bool valid=false;
    };
    struct gpu_3do_group {
        uint32_t offset=0, count=0; // index-buffer range
        uintptr_t material=0;       // native JK rdMaterial pointer
        int32_t cel=-1;             // -1 means follow current material cel
        uint32_t face_type=0; // RD_FF_DOUBLE_SIDED=0x1, translucent=0x2
        std::array<float,3> centroid{}; // face-local center for transparency sorting
        uint32_t plane_start=0, plane_count=0; // planes used for CPU backface rejection
        // Conservative local-space bounds of all faces in this draw range.
        // Used to reject entirely offscreen material groups before GL calls.
        std::array<float,3> bounds_min{},bounds_max{};
        bool nonplanar=false; // legacy/synthetic group: bypass GL triangle culling
        bool solid_color=false; // face GeoMode 3: palette-indexed MAT, no texture
        bool saber_trail_join=false; // last composite triangle of a procedural saber, after tip caps
        bool saber_trail_tip_bridge=false; // SideMat strip connecting past/live tip rims, just before the 3D fan
    };
    // Plane ranges remain contiguous. If any face cannot supply valid
    // planes, disable early rejection for the entire group permanently.
    inline uint32_t gpu_3do_append_face_plane_count(uint32_t count,uint32_t added) {
        return count && added && added<=std::numeric_limits<uint32_t>::max()-count
            ?count+added:0U;
    }
    // Immutable draw-range and key metadata shared by primary and offscreen
    // cameras. Live MAT state, Thing opacity and view visibility stay separate.
    struct gpu_3do_group_submission {
        using capture_key=std::tuple<uintptr_t,int32_t,bool,bool>;
        using opaque_key=std::tuple<uintptr_t,int32_t,uint32_t,bool,bool>;
        opaque_key opaque_sort_key{};
        // 0 = authored solid flag, 1 = instance GeoMode forces solid.
        std::array<capture_key,2> capture_keys{};
        uint64_t main_material_key=0;
        uint32_t group_index=0,index_count=0;
        uintptr_t index_offset_bytes=0;
        bool native_translucent=false;
    };
    struct gpu_3do_geometry {
        // A procedural SPR carries only face/MAT metadata, not 3DO vertices.
        bool procedural_sprite=false;
        // Particle clouds reuse the procedural SPR VAO but preserve their
        // original cloud-local positions, lighting anchors and sort groups.
        struct particle_quad {
            std::array<float,12> axes{}; // half-right, original anchor, half-up, center
            std::array<float,4> uv{};
            float light_mode=0.0f;
        };
        std::vector<particle_quad> particle_quads;
        std::array<float,4> procedural_sprite_uv{{0,1,0,1}}; // left,right,top,bottom (MAT pixels)
        float procedural_sprite_extra_light=0.0f;
        float procedural_sprite_light_mode=0.0f;
        std::vector<gpu_3do_face_plane> face_planes;
        std::vector<gpu_3do_vertex> vertices;
        std::vector<uint32_t> indices;
        // A few authored 3DOs contain true zero-width faces. These are
        // invisible to filled hardware rendering and safe to skip while
        // keeping every valid face of their mesh GPU cached.
        uint32_t zero_area_faces_skipped=0;
        uint32_t first_zero_area_face=0;
        // Untriangulable self-intersections omit only their own polygon.
        uint32_t self_intersecting_faces_skipped=0;
        uint32_t first_self_intersecting_face=0;
        uint32_t repaired_zero_normals=0;
        uint32_t trimmed_repeated_prefix_faces=0;
        std::vector<gpu_3do_group> groups;
        // Unique material/cel pairs: checked once per mesh per frame.
        std::vector<std::pair<uintptr_t,int32_t>> material_refs;
        std::vector<std::pair<uintptr_t,int32_t>> solid_material_refs;

        // Material grouping belongs to the immutable cached mesh, not each
        // Thing. Compute once on first opaque submission for native meshes,
        // sprites and procedural geometries. Keep groups[] in authored order
        // for transparent depth-sort ties and other cached geometry consumers.
        // Cache state lives behind a copy-resettable wrapper. Decal follow
        // intentionally copies and move-assigns gpu_3do_geometry while
        // transforming vertices/bounds. A std::once_flag directly on the
        // geometry would delete its implicitly generated copy/move operators.
        // Copies get a fresh lazy cache, preventing stale ordering if their
        // group keys are subsequently edited. Moves transfer the cache.
        struct opaque_order_cache {
            std::once_flag once;
            std::vector<size_t> indices;
            std::once_flag submission_once;
            std::vector<gpu_3do_group_submission> submissions;
            // This same immutable geometry may be displayed in the normal
            // view, planar, shadows, and many 2-/6-view reflection probes.
            // Union its groups' local bounds once, not once per camera.
            std::once_flag compact_planes_once;
            gpu_3do_compact_plane_cache compact_planes;
            std::once_flag triangles_once;
            size_t group_triangles=0;
            std::once_flag bounds_once;
            bool bounds_complete=false;
            std::array<float,3> bounds_min{},bounds_max{};
        };
        struct opaque_order_cache_owner {
            std::shared_ptr<opaque_order_cache> state=
                std::make_shared<opaque_order_cache>();
            opaque_order_cache_owner()=default;
            opaque_order_cache_owner(opaque_order_cache_owner const &)
                : state(std::make_shared<opaque_order_cache>()) {}
            opaque_order_cache_owner &operator=(
                opaque_order_cache_owner const &) {
                state=std::make_shared<opaque_order_cache>();
                return *this;
            }
            opaque_order_cache_owner(opaque_order_cache_owner &&)=default;
            opaque_order_cache_owner &operator=(
                opaque_order_cache_owner &&)=default;
        };
        // Query preparation counts submitted group triangles, not the
        // backing index array (procedural/partially used ranges may differ).
        // The copy-resettable geometry cache also covers generated LODs.
        size_t cached_group_triangle_count() const {
            auto &cache=*opaque_order_state.state;
            std::call_once(cache.triangles_once,[this,&cache] {
                for(auto const &group:groups)
                    cache.group_triangles+=group.count/3U;
            });
            return cache.group_triangles;
        }
        gpu_3do_compact_plane_cache const &cached_compact_planes() const {
            auto &cache=*opaque_order_state.state;
            std::call_once(cache.compact_planes_once,[this,&cache] {
                auto &out=cache.compact_planes;
                out.planes.reserve(face_planes.size());
                for(auto const &p:face_planes) {
                    double d=0.0;
                    for(unsigned i=0;i<3;++i) {
                        if(!std::isfinite(p.anchor[i]) ||
                           !std::isfinite(p.normal[i]))return;
                        out.max_anchor=std::max(out.max_anchor,
                            std::fabs(double(p.anchor[i])));
                        out.max_normal=std::max(out.max_normal,
                            std::fabs(double(p.normal[i])));
                        d+=double(p.anchor[i])*p.normal[i];
                    }
                    if(std::fabs(d)>std::numeric_limits<float>::max())return;
                    out.planes.push_back({
                        p.normal[0],p.normal[1],p.normal[2],float(d)});
                }
                out.valid=true;
            });
            return cache.compact_planes;
        }
        std::vector<gpu_3do_group_submission> const &
        cached_group_submissions() const {
            auto &cache=*opaque_order_state.state;
            std::call_once(cache.submission_once,[this,&cache] {
                auto &out=cache.submissions;
                out.reserve(groups.size());
                for(size_t i=0;i<groups.size();++i) {
                    auto const &group=groups[i];
                    gpu_3do_group_submission meta{};
                    meta.group_index=uint32_t(i);
                    meta.opaque_sort_key=std::make_tuple(
                        group.material,group.cel,group.face_type,
                        group.nonplanar,group.solid_color);
                    bool const no_cull=group.nonplanar ||
                        (group.face_type&1U)!=0U;
                    meta.capture_keys[0]=std::make_tuple(
                        group.material,group.cel,group.solid_color,no_cull);
                    meta.capture_keys[1]=std::make_tuple(
                        group.material,group.cel,true,no_cull);
                    // Preserve the normal renderer's established 32-bit
                    // native material/cel key representation.
                    meta.main_material_key=
                        (uint64_t(group.material)<<32) |
                        uint32_t(group.cel);
                    meta.index_count=group.count;
                    meta.index_offset_bytes=
                        uintptr_t(group.offset)*sizeof(uint32_t);
                    meta.native_translucent=(group.face_type&0x2U)!=0U;
                    out.push_back(meta);
                }
            });
            return cache.submissions;
        }
        std::vector<size_t> const &cached_opaque_group_order() const {
            auto &cache=*opaque_order_state.state;
            auto const &meta=cached_group_submissions();
            std::call_once(cache.once,[&cache,&meta] {
                auto &opaque_order=cache.indices;
                opaque_order.resize(meta.size());
                std::iota(opaque_order.begin(),opaque_order.end(),size_t(0));
                std::sort(opaque_order.begin(),opaque_order.end(),
                    [&meta](size_t a,size_t b) {
                        if(meta[a].opaque_sort_key!=meta[b].opaque_sort_key)
                            return meta[a].opaque_sort_key<
                                   meta[b].opaque_sort_key;
                        return a<b; // identical keys retain authored order
                    });
            });
            return cache.indices;
        }
        // Valid only if EVERY drawable group has finite, ordered bounds.
        // A missing or invalid bound fails open: never reject potentially
        // visible geometry from an incomplete whole-mesh enclosure.
        // This lives beside cached_opaque_group_order(), so normal-camera
        // instances and independent reflection snapshots reuse it whenever
        // they reference the same immutable gpu_3do_geometry object.
        bool cached_group_bounds(std::array<float,3> &out_min,
                                 std::array<float,3> &out_max) const {
            auto &cache=*opaque_order_state.state;
            std::call_once(cache.bounds_once,[this,&cache] {
                std::array<float,3> lo{},hi{};
                lo.fill(std::numeric_limits<float>::infinity());
                hi.fill(-std::numeric_limits<float>::infinity());
                bool any=false;
                for(auto const &group:groups) {
                    if(group.count==0U)continue;
                    for(unsigned axis=0;axis<3U;++axis)
                        if(!std::isfinite(group.bounds_min[axis]) ||
                           !std::isfinite(group.bounds_max[axis]) ||
                           group.bounds_min[axis]>group.bounds_max[axis])
                            return; // no partial bounds allowed
                    for(unsigned axis=0;axis<3U;++axis) {
                        lo[axis]=std::min(lo[axis],group.bounds_min[axis]);
                        hi[axis]=std::max(hi[axis],group.bounds_max[axis]);
                    }
                    any=true;
                }
                if(!any)return;
                cache.bounds_min=lo;
                cache.bounds_max=hi;
                cache.bounds_complete=true;
            });
            if(!cache.bounds_complete)return false;
            out_min=cache.bounds_min;
            out_max=cache.bounds_max;
            return true;
        }
    private:
        mutable opaque_order_cache_owner opaque_order_state;
    };

    // Allocated only for cached models that overlap multiple Adjoin-linked
    // sectors. No per-instance vector allocation on the ordinary fast path.
    struct gpu_3do_crossing_sector {
        std::array<float,3> bounds_min{},bounds_max{};
        std::array<float,3> interior_min{},interior_max{};
        std::array<float,3> cmp_tint{{1.0f,1.0f,1.0f}};
        std::array<float,3> sector_tint{};
        float ambient=1.0f;
        uint32_t plane_start=0,plane_count=0;
        bool interior_valid=false;
    };
    struct gpu_3do_crossing_state {
        uint32_t count=0;
        std::array<gpu_3do_crossing_sector,4> sectors{};
        std::array<float,4> portal_plane{};
        float portal_width=0.0f;
    };
    // One setup per mesh instance, not per group. Bound rounding error
    // for BOTH dot-product forms using mesh-wide coordinate/normal maxima.
    // Near zero or extreme inputs use the original JK expression.
    struct gpu_3do_face_plane_test {
        gpu_3do_compact_face_plane const *planes=nullptr;
        float margin=0.0f;
    };
    inline gpu_3do_face_plane_test prepare_gpu_3do_face_plane_test(
        gpu_3do_geometry const &geo,std::array<float,3> const &eye,bool enabled)
    {
        if(!enabled || geo.face_planes.empty())return {};
        auto const &cache=geo.cached_compact_planes();
        if(!cache.valid)return {};
        double eye_max=0.0;
        for(float v:eye) {
            if(!std::isfinite(v))return {};
            eye_max=std::max(eye_max,std::fabs(double(v)));
        }
        double const extent=eye_max+cache.max_anchor;
        double const magnitude=extent*cache.max_normal;
        double const limit=double(std::numeric_limits<float>::max())/16.0;
        if(extent>limit || magnitude>limit)return {};
        // Generous bound covers rounding of the legacy subtractions,
        // both dot products, cached d, and subnormal arithmetic.
        float const margin=float(64.0*std::numeric_limits<float>::epsilon()*
            magnitude+64.0*std::numeric_limits<float>::min());
        return {cache.planes.data(),margin};
    }
    inline bool gpu_3do_group_has_facing_plane(
        gpu_3do_geometry const &geo,gpu_3do_group const &group,
        std::array<float,3> const &eye,gpu_3do_face_plane_test const &test)
    {
        if(test.planes) {
            for(uint32_t p=group.plane_start;
                p<group.plane_start+group.plane_count;++p) {
                auto const &plane=test.planes[p];
                float const side=eye[0]*plane.nx+eye[1]*plane.ny+
                    eye[2]*plane.nz-plane.d;
                if(side>test.margin)return true;
                if(side< -test.margin)continue;
                auto const &original=geo.face_planes[p];
                if(gpu_3do_face_facing_camera(
                    eye,original.anchor,original.normal))return true;
            }
        } else {
            for(uint32_t p=group.plane_start;
                p<group.plane_start+group.plane_count;++p) {
                auto const &plane=geo.face_planes[p];
                if(gpu_3do_face_facing_camera(
                    eye,plane.anchor,plane.normal))return true;
            }
        }
        return false;
    }
    // Optional immutable metadata. Reflection and ordinary static meshes
    // do not own a sprite proxy or moving-decal receiver identity.
    struct gpu_3do_sprite_proxy_state {
        uintptr_t sprite_occlusion_resource=0;
        uint64_t sprite_occlusion_quad_id=0;
        std::shared_ptr<gpu_3do_geometry const> sprite_occlusion_quad;
    };
    struct gpu_3do_decal_receiver_state {
        uint64_t decal_receiver_thing=0;
        uintptr_t decal_receiver_model=0;
        uintptr_t decal_receiver_mesh=0;
        uint32_t decal_receiver_geoset=0xffffffffU;
        uint64_t decal_receiver_revision=0;
        uint32_t decal_receiver_occurrence=0;
    };
    struct articulated_3do_draw_state;
    // Main-view diagnostic only; zero leaves the ordinary material unchanged.
    enum class gpu_3do_preparation_route : uint8_t {
        none=0, live_per_mesh=1, live_articulated=2,
        cached_per_mesh=3, cached_articulated=4, baked=5
    };
    struct gpu_3do_instance {
        uint64_t id=0;
        std::shared_ptr<gpu_3do_geometry const> geometry;
        std::array<float,12> transform{}; // 3DO node matrix
        // Optional GPU parity bridge; ordinary mesh state remains authoritative.
        std::shared_ptr<articulated_3do_draw_state const> articulated;
        uint32_t articulated_joint=0;
        gpu_3do_preparation_route preparation_debug_route=gpu_3do_preparation_route::none;
        // JK's rdCamera light list is Thing-dependent: snapshot when the mesh
        // hook runs, NOT at present(), after another Thing changes it.
        float ambient=1.0f, attenuation=0.0f;
        // Lighting from scaled/sheared R/L/U nodes uses transformed world
        // distances and inverse-transposed normals, not local distances.
        bool nonrigid_light_transform=false;
        bool is_projected_decal=false; // type-3 SPR, world- or receiver-local
        bool is_sprite_quad=false; // ordinary SPR or flare with shared GPU quad
        bool is_sprite_flare=false; // type-4: center-only opaque-depth test
        float sprite_depth_bias=0.0f; // authored SPR Y, no geometric scaling
        bool transient_procedural=false; // particles/polylines: evict after this frame
        bool particle_spotlight_receiver=false; // verified particle Thing; forward scattering only
        bool saber_trail_active=false; // diagnostics: procedural blade fan was appended
        float sprite_opacity=1.0f; // SetSpriteInfo opacity
        float thing_opacity=1.0f; // GetThingOpacity; per-Thing, not mesh state
        bool thing_dither=false; // opaque-pass screen-door fade
        std::shared_ptr<gpu_3do_sprite_proxy_state const> sprite_proxy;
        std::shared_ptr<gpu_3do_decal_receiver_state const> decal_receiver;
        gpu_3do_sprite_proxy_state const &sprite_proxy_state() const {
            static gpu_3do_sprite_proxy_state const empty{};
            return sprite_proxy?*sprite_proxy:empty;
        }
        gpu_3do_decal_receiver_state const &receiver_state() const {
            static gpu_3do_decal_receiver_state const empty{};
            return decal_receiver?*decal_receiver:empty;
        }
        bool shadow_only=false; // native 3DO remains JK-rendered; cache is for depth only
        uint32_t effective_geometry_mode=4; // min(Thing/mesh), face mode per group
        bool camera_hud=false; // SithThing type=camera: composite unlit after post
        bool ghost_thing=false; // type=ghost: visible main scene, no secondary captures or shadow depth
        bool camera_hud_world_depth=false; // Camera + ThingFlag 0x20: occlude behind opaque world
        bool skybox_vertex_lighting=false; // non-Camera ThingFlag 0x20: JK-style vertex point lights, not pixel
        bool casts_sun_shadows=true; // writes depth into sun/spotlight shadow maps
        bool world_lighting_exempt=false; // receives no sunlight/shadows/SSAO; independent of casting
        uint64_t shadow_owner=0; // pointer + signature, not shared rdMesh id
        uint32_t impostor_model_slot=0; // 1-based frame-local whole-model proxy
        bool impostor_early_proxy=false; // representative instance replaces native node acquisition
        bool impostor_owner_eligible=false; // verified native model ownership and flags at acquisition
        uint64_t decal_source_owner=0; // source SPR Thing; range policy only
        // Attachment-root owner for spotlight self-shadow suppression only.
        // Keep shadow_owner unchanged for sun atlas grouping.
        uint64_t spotlight_shadow_family=0;
        bool dynamic_sun_caster=false;
        float decal_opacity=1.0f; // separate from the native MAT's alpha
        float effective_light_mode=3.0f; // JK's effective per-Thing lighting cap
        std::array<float,3> colormap_tint{{1.0f,1.0f,1.0f}};
        // Live SithSector tint of the owning SithThing (not camera).
        // Invalid/missing owner safely preserves native global effects.
        std::array<float,3> sector_tint{{0.0f,0.0f,0.0f}};
        bool sector_tint_valid=false;
        // Only native rdModel3 Things have an authoritative owning sector.
        uint32_t owning_sector_id=0;
        bool owning_sector_valid=false;
        // Native SithThing +0xb8 WORLD position, common across all its
        // animated 3DO nodes. Do not use transform[9..11]: rdMesh's 3x4
        // matrix is view-space and differs from one hierarchy node to another.
        std::array<float,3> owning_thing_world_position{};
        bool owning_thing_world_position_valid=false;
        // Scaled rdModel3 authored radius, captured once from rdModel3_Draw
        // and inherited by every hierarchy mesh regardless of animation.
        float owning_thing_lod_radius=0.0f;
        bool owning_thing_lod_radius_valid=false;
        float owning_thing_lod_bias=1.0f; // local multiplier, not part of geometry identity
        std::shared_ptr<gpu_3do_crossing_state const> crossing_lighting;
        unsigned num_lights=0;
        // Most cached meshes (including all independently acquired
        // reflection nodes) have zero selected native point lights.
        // Allocate only for the selected records. Ordinary vector value
        // semantics preserve snapshot independence on instance copies,
        // and moves transfer ownership through deferred render queues.
        std::vector<gpu_3do_light> lights;
        void resize_lights(unsigned count) {
            count=std::min(count,gpu_3do_max_lights);
            lights.resize(count);
            num_lights=count;
        }
    };
    // Provenance for borrowing an already prepared world joint palette.
    // Only set for a successful main-camera packet with known placement.
    // The packet itself owns that palette; no second pose allocation.
    struct articulated_capture_pose_stamp {
        uint64_t frame=0,owner=0,pose_events=0,uncertainty=0,topology=0;
        uint32_t thing_index=0,model=0,hierarchy=0,geoset=0,node_count=0;
        uint32_t owner_puppet=0;
        // Native rdThing puppet/freeze/matrix/rotation/cut allocations.
        // The native pose-frame stamp is excluded: a renderer-owned
        // limited sample remains valid after another native consumer.
        std::array<uint32_t,6> rd_identity{};
        std::array<float,12> root{};
        unsigned cached_kind=0; // 0 live, 1 idle, 2 frozen, 3 FPS limited
        bool matches(uint64_t capture_frame,uint64_t live_owner,
                     uint32_t live_model,uint32_t live_hierarchy,
                     uint32_t live_geoset,uint32_t live_count,
                     uint64_t live_pose_events,uint64_t live_uncertainty,
                     uint64_t live_topology,std::array<float,12> const &placement) const {
            return frame && capture_frame && frame==capture_frame-1U &&
                   owner && owner==live_owner && model==live_model &&
                   hierarchy==live_hierarchy && geoset==live_geoset &&
                   node_count==live_count && pose_events==live_pose_events &&
                   uncertainty==live_uncertainty && topology==live_topology &&
                   root==placement;
        }
    };
    // One common native submission plus the visible source joint slots.
    // The frame owns these packets until both main-camera passes finish.
    struct gpu_3do_articulated_packet {
        size_t insertion=0;
        gpu_3do_instance common;
        // Nonempty only for lit packets: common.lights stores WORLD
        // positions, and one mask per palette slot selects its lights.
        // Expanded ordinary instances always restore mesh-local positions.
        std::vector<uint64_t> light_masks;
        // Optional main-view lighting, indexed by palette slot, not Thing.
        std::vector<std::shared_ptr<gpu_3do_crossing_state const>> crossing;
        std::vector<uint16_t> visible;
        std::vector<uint32_t> occurrences;
        // Visible-slot order, only populated for native decal receivers.
        std::vector<uintptr_t> decal_mesh_addresses;
        std::vector<uint64_t> decal_mesh_revisions;
        uintptr_t decal_model=0;
        uint32_t geoset=0;
        articulated_capture_pose_stamp capture_pose;
    };
    struct gpu_3do_native_stats {
        uint64_t attempted=0,culled=0,queued=0,snapshots=0,ready_checks=0;
        uint64_t source_checks=0,source_ns=0,source_invalidations=0;
        uint64_t failed_snapshot_reuses=0;
        // Primary + independent planar camera share one CPU snapshot cache.
        // Entry count/peak are gauges; other fields are window event counts.
        uint64_t cache_entries=0,cache_peak=0;
        uint64_t cache_hits=0,cache_misses=0;
        uint64_t cache_evictions=0,cache_trim_deferred=0;
        uint64_t cache_hash_new=0,cache_hash_header=0;
        uint64_t cache_hash_revision=0;
        uint64_t cache_hash_fallback=0;
        // On-demand face-material checks for USED cached meshes only.
        // COG mutations never scan the whole cache.
        uint64_t mutation_scans=0,mutation_scanned=0;
        uint64_t mutation_invalidated=0,mutation_ns=0;
        uint64_t geometry_native=0,snapshot_native=0;
        // Diagnostic taxonomy for the native 3DO fallback hot path.
        uint64_t geo_thing_not_full=0,geo_mesh_not_full=0;
        uint64_t snapshot_source_rejected=0,snapshot_face_rejected=0;
        uint64_t snapshot_triangulation_rejected=0,snapshot_other_rejected=0;
        uint64_t empty_mesh_native=0; // mesh callback with no drawable vertices/faces
        uint64_t native_span_cache_hits=0,native_span_queries=0;
        uint64_t material_native=0,lighting_native=0;
        uint64_t light_records_skipped=0;
        uint64_t lit_instances=0,selected_light_records=0;
        uint64_t nonrigid_lit_cached=0; // visible GPU mesh with transformed lights
        uint64_t ready_material_refs=0,ready_ns=0,ready_cache_hits=0;
    };
    gpu_3do_native_stats consume_gpu_3do_native_stats();
    // force_shadow_only keeps the native visible draw while capturing a
    // depth-only caster, including when the normal GPU render path falls back.
    bool queue_gpu_3do_mesh(void const *mesh,void const *matrix,
                            bool force_shadow_only=false);
    std::vector<gpu_3do_instance> consume_gpu_3do_instances(
        std::vector<gpu_3do_articulated_packet> *direct_packets=nullptr);
    std::vector<gpu_3do_instance> consume_gpu_impostor_models();
    void reset_gpu_3do_instances();
    // Called after any D3D texture upload, including native MAT cel warm-up.
    void notify_native_mat_texture_uploaded();
}
