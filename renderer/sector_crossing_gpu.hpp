#pragma once
// Per-3DO opt-in sector-crossing staging. Pure C++ / read-only engine state.
// The expensive plane/Adjoin snapshot belongs to the level, not the Thing;
// a crossing Thing gets only four small shading descriptors.
#include "sector_crossing.hpp"
#include "light_intensity_range.hpp"
#include "gpu_3do_preview.hpp"
#include "gpu_3do_modelview.hpp"
#include "jk_cmp_gpu.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <vector>

namespace jkgm {
struct sector_crossing_plane_range {
    uint32_t first=0,count=0;
};
constexpr uint32_t sector_crossing_gpu_max_planes=96;

// Conservative bounding SPHERE of the transformed local mesh box.
// The affine RLU columns are not assumed normalized (scaled/joint meshes).
inline bool sector_crossing_instance_sphere(
    gpu_3do_instance const &instance,
    sector_crossing_vec3 &center,float &radius,
    sector_crossing_half_axes *axes=nullptr)
{
    if(!instance.geometry || instance.geometry->groups.empty() ||
       !gpu_3do_matrix_finite(instance.transform))return false;
    sector_crossing_vec3 lo{{
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max()
    }},hi{{-std::numeric_limits<float>::max(),
          -std::numeric_limits<float>::max(),
          -std::numeric_limits<float>::max()}};
    bool present=false;
    for(auto const &group:instance.geometry->groups) {
        if(!group.count)continue;
        if(!sector_crossing_valid_box(group.bounds_min,group.bounds_max))
            return false;
        for(int i=0;i<3;++i) {
            lo[i]=std::min(lo[i],group.bounds_min[i]);
            hi[i]=std::max(hi[i],group.bounds_max[i]);
        }
        present=true;
    }
    if(!present)return false;
    sector_crossing_vec3 local_center{},half{};
    for(int i=0;i<3;++i) {
        local_center[i]=lo[i]+(hi[i]-lo[i])*0.5f;
        half[i]=(hi[i]-lo[i])*0.5f;
    }
    center=gpu_3do_native_transform_point(instance.transform,local_center);
    if(!sector_crossing_finite(center))return false;
    // Test all eight affine corners of the local AABB. This is the
    // tightest origin-centered sphere around this transformed box,
    // including nonuniform scale, shear and mirrored R/L/U bases. The
    // previous sum of column lengths was conservative but needlessly
    // expanded the search to unrelated nearby sectors.
    double radius_squared=0.0;
    for(int x=-1;x<=1;x+=2)
        for(int y=-1;y<=1;y+=2)
            for(int z=-1;z<=1;z+=2) {
                double dx=double(instance.transform[0])*half[0]*x+
                          double(instance.transform[3])*half[1]*y+
                          double(instance.transform[6])*half[2]*z;
                double dy=double(instance.transform[1])*half[0]*x+
                          double(instance.transform[4])*half[1]*y+
                          double(instance.transform[7])*half[2]*z;
                double dz=double(instance.transform[2])*half[0]*x+
                          double(instance.transform[5])*half[1]*y+
                          double(instance.transform[8])*half[2]*z;
                radius_squared=std::max(radius_squared,dx*dx+dy*dy+dz*dz);
            }
    double r=std::sqrt(radius_squared);
    if(!std::isfinite(r)||r<0.0||r>100000.0)return false;
    radius=static_cast<float>(r);
    if(axes)for(int a=0;a<3;++a)
        for(int k=0;k<3;++k)
            (*axes)[a][k]=instance.transform[a*3+k]*half[a];
    return true;
}

// Prove that EVERY transformed vertex remains inside its owning sector.
// The native sector's collision half-spaces (or verified inner box) and
// transformed mesh bounds are conservative. An owner-owned vertex is always
// selected before any overlapping neighbor by both shaders, so no crossing
// descriptor is needed. Failing to prove containment keeps the old path.
enum class sector_crossing_owner_proof {
    none, interior_sphere, plane_sphere, plane_oriented_box
};
struct sector_crossing_stage_stats {
    uint64_t considered=0, eligible=0, sphere_valid=0;
    uint64_t proof_interior=0, proof_sphere=0, proof_oriented_box=0;
    uint64_t owner_culled=0;
    uint64_t multi_candidates=0, staged=0;
    uint64_t portal_unavailable=0,portal_not_near=0,portal_ambiguous=0;
    uint64_t portal_eligible=0,portal_eligible_owner_culled=0;
    uint64_t portal_multiple=0,portal_candidates=0,portal_reciprocal=0;
    uint64_t portal_aperture=0,portal_volume=0;
    uint64_t portal_staged=0,identical_skipped=0,portal_fallback=0;
    uint64_t portal_sphere_eligible=0,portal_affine_retries=0;
    uint64_t portal_affine_eligible=0;
    uint64_t lighting_regions=0,lighting_boundaries=0,lighting_internal_edges=0;
    uint64_t thing_boundary_queries=0,thing_boundary_hits=0;
    uint64_t fallback_truncated=0,fallback_no_candidates=0;
    uint64_t graph_uniform_skipped=0,graph_owner_mismatch=0,graph_rebuilds=0;
};
inline sector_crossing_owner_proof sector_crossing_prove_owner_mesh(
    sector_crossing_region const &owner,gpu_3do_instance const &instance,
    sector_crossing_vec3 const &center,float radius)
{
    if(!owner.valid || !owner.adjacency_valid || owner.planes.empty() ||
       !sector_crossing_finite(center) || !std::isfinite(radius) ||
       radius<0.0f || !instance.geometry ||
       !gpu_3do_matrix_finite(instance.transform) ||
       !sector_crossing_valid_box(owner.bounds_min,owner.bounds_max))
        return sector_crossing_owner_proof::none;
    // World-scale guard accounts for native float transforms and interpolation
    // near portals. A guard can only make the proof more conservative.
    double magnitude=1.0;
    for(float v:center)magnitude=std::max(magnitude,std::abs(double(v)));
    double const guard=0.001+double(std::numeric_limits<float>::epsilon())*
                               magnitude*16.0;
    auto sphere_inside=[&](sector_crossing_vec3 const &lo,
                           sector_crossing_vec3 const &hi)->bool {
        if(!sector_crossing_valid_box(lo,hi))return false;
        for(int i=0;i<3;++i)
            if(double(center[i])-radius<=double(lo[i])+guard ||
               double(center[i])+radius>=double(hi[i])-guard)
                return false;
        return true;
    };
    bool const bounds_sphere=sphere_inside(
        owner.bounds_min,owner.bounds_max);
    if(bounds_sphere && owner.has_interior_box &&
       sphere_inside(owner.interior_min,owner.interior_max))
        return sector_crossing_owner_proof::interior_sphere;
    auto plane_inside=[&](sector_crossing_plane const &p,
                          double support)->bool {
        if(!sector_crossing_finite(p.normal) ||
           !std::isfinite(p.offset) || !std::isfinite(support))
            return false;
        double d=double(center[0])*p.normal[0]+
                 double(center[1])*p.normal[1]+
                 double(center[2])*p.normal[2]+p.offset;
        return std::isfinite(d) && d-support>guard;
    };
    if(bounds_sphere) {
        bool all_inside=true;
        for(auto const &p:owner.planes) {
            double len=std::sqrt(double(p.normal[0])*p.normal[0]+
                                 double(p.normal[1])*p.normal[1]+
                                 double(p.normal[2])*p.normal[2]);
            if(!plane_inside(p,double(radius)*len)) {
                all_inside=false;break;
            }
        }
        if(all_inside)return sector_crossing_owner_proof::plane_sphere;
    }

    // A sphere around a long car/tree can touch a neighboring sector even
    // when its actual oriented mesh box does not. Use the exact support
    // radius of its transformed local AABB (no sampling, no false misses).
    sector_crossing_vec3 lo{{
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max()}};
    sector_crossing_vec3 hi{{
        -std::numeric_limits<float>::max(),
        -std::numeric_limits<float>::max(),
        -std::numeric_limits<float>::max()}};
    bool present=false;
    for(auto const &group:instance.geometry->groups) {
        if(!group.count)continue;
        if(!sector_crossing_valid_box(group.bounds_min,group.bounds_max))
            return sector_crossing_owner_proof::none;
        for(int i=0;i<3;++i) {
            lo[i]=std::min(lo[i],group.bounds_min[i]);
            hi[i]=std::max(hi[i],group.bounds_max[i]);
        }
        present=true;
    }
    if(!present)return sector_crossing_owner_proof::none;
    double half[3]{};
    for(int i=0;i<3;++i)half[i]=(double(hi[i])-lo[i])*0.5;
    auto const &m=instance.transform;
    for(int axis=0;axis<3;++axis) {
        double extent=std::abs(double(m[axis]))*half[0]+
                      std::abs(double(m[axis+3]))*half[1]+
                      std::abs(double(m[axis+6]))*half[2];
        if(!std::isfinite(extent) ||
           double(center[axis])-extent<=owner.bounds_min[axis]+guard ||
           double(center[axis])+extent>=owner.bounds_max[axis]-guard)
            return sector_crossing_owner_proof::none;
    }
    for(auto const &p:owner.planes) {
        double support=0.0;
        for(int axis=0;axis<3;++axis) {
            double projection=double(p.normal[0])*m[axis*3]+
                              double(p.normal[1])*m[axis*3+1]+
                              double(p.normal[2])*m[axis*3+2];
            support+=std::abs(projection)*half[axis];
        }
        if(!plane_inside(p,support))
            return sector_crossing_owner_proof::none;
    }
    return sector_crossing_owner_proof::plane_oriented_box;
}

// Live lighting is sampled once per frame, not once per candidate mesh.
// Compare exactly the authored clamped light and effective CMP/tint.
// Unknown reads never merge with a known lighting region.
struct sector_crossing_live_light {
    float light=0.0f;
    std::array<float,3> cmp{{1,1,1}},tint{};
    bool valid=false,cmp_valid=false;
    bool same_sample(sector_crossing_live_light const &b) const {
        return valid==b.valid && cmp_valid==b.cmp_valid &&
            light==b.light && cmp==b.cmp && tint==b.tint;
    }
    bool equivalent(sector_crossing_live_light const &b) const {
        return valid && b.valid && cmp_valid && b.cmp_valid &&
            light==b.light && cmp==b.cmp && tint==b.tint;
    }
};
template<class Read>
sector_crossing_live_light sector_crossing_read_light(
    sector_crossing_region const &sector,Read const &read,
    bool can_replace_tint,uint32_t identity_cmp,bool overbright,
    std::unordered_map<uint32_t,std::pair<bool,std::array<float,3>>> *cmp_cache=nullptr)
{
    sector_crossing_live_light s{};
    std::array<uint8_t,24> native{};
    if(!sector.valid || !read(sector.native_sector+0x04U,native.data(),native.size()))
        return s;
    float ambient=0,extra=0;
    uint32_t cmp=0;
    std::array<float,3> tint{};
    std::memcpy(&ambient,native.data(),4);
    std::memcpy(&extra,native.data()+4,4);
    std::memcpy(&cmp,native.data()+8,4);
    std::memcpy(tint.data(),native.data()+12,12);
    if(!std::isfinite(ambient)||!std::isfinite(extra)||
       ambient< -8.0f||ambient>8.0f||extra< -8.0f||extra>8.0f)return s;
    for(float v:tint)if(!std::isfinite(v)||v<0||v>1)return s;
    s.light=std::clamp(clamp_authored_light(ambient,overbright)+
        clamp_authored_extra_light(extra,overbright),0.0f,authored_light_limit(overbright));
    if(can_replace_tint)s.tint=tint;
    if(cmp_cache) {
        auto it=cmp_cache->find(cmp);
        if(it==cmp_cache->end()) {
            std::array<float,3> sampled{{1,1,1}};
            bool ok=jk_cmp_read_effective_tint(read,cmp,identity_cmp,sampled);
            it=cmp_cache->emplace(cmp,std::make_pair(ok,sampled)).first;
        }
        s.cmp_valid=it->second.first;
        if(s.cmp_valid)s.cmp=it->second.second;
    } else {
        std::array<float,3> sampled{};
        s.cmp_valid=jk_cmp_read_effective_tint(read,cmp,identity_cmp,sampled);
        if(s.cmp_valid)s.cmp=sampled;
    }
    s.valid=true;
    return s;
}
struct sector_crossing_lighting_boundary {
    uint32_t source=0,destination=0;
    sector_crossing_portal const *portal=nullptr;
    bool verified=false;
};
struct sector_crossing_thing_boundaries {
    uint32_t owner_region=0;
    sector_crossing_vec3 center{};
    float radius=0;
    std::vector<uint32_t> indices;
};
// Frame-local union-find of equal-lighting connected native sectors.
// External boundary lists are shared by all meshes in a lighting region.
struct sector_crossing_frame_lighting {
    std::vector<sector_crossing_live_light> lights,scratch_lights;
    sector_crossing_region const *snapshot_data=nullptr;
    uintptr_t world=0;
    std::vector<uint32_t> region;
    std::vector<std::vector<sector_crossing_lighting_boundary>> boundaries;
    std::unordered_map<uint64_t,sector_crossing_thing_boundaries> things;
    std::unordered_map<uint32_t,std::vector<uint32_t>> neighborhoods;
    uint64_t region_count=0,external_count=0,internal_count=0;
    uint32_t find(uint32_t i) {
        while(region[i]!=i){region[i]=region[region[i]];i=region[i];}
        return i;
    }
    template<class Read>
    void build(sector_crossing_snapshot const &snapshot,Read const &read,
        bool tint,uint32_t identity_cmp,bool overbright,
        sector_crossing_stage_stats *stats=nullptr)
    {
        size_t n=snapshot.sectors.size();
        things.clear();
        scratch_lights.resize(n);
        std::unordered_map<uint32_t,std::pair<bool,std::array<float,3>>> cmp_cache;
        bool changed=world!=snapshot.world || snapshot_data!=snapshot.sectors.data() ||
                     lights.size()!=n;
        for(uint32_t i=0;i<n;++i) {
            scratch_lights[i]=sector_crossing_read_light(snapshot.sectors[i],read,tint,
                identity_cmp,overbright,&cmp_cache);
            if(!changed && !scratch_lights[i].same_sample(lights[i]))changed=true;
        }
        if(!changed) {
            if(stats) {
                stats->lighting_regions+=region_count;
                stats->lighting_boundaries+=external_count;
                stats->lighting_internal_edges+=internal_count;
            }
            return;
        }
        if(stats)++stats->graph_rebuilds;
        world=snapshot.world;snapshot_data=snapshot.sectors.data();
        lights.swap(scratch_lights);
        region.resize(n);boundaries.clear();boundaries.resize(n);
        neighborhoods.clear();
        region_count=external_count=internal_count=0;
        for(uint32_t i=0;i<n;++i)region[i]=i;
        for(uint32_t i=0;i<n;++i) {
            auto const &s=snapshot.sectors[i];
            if(!s.valid||!s.adjacency_valid)continue;
            for(uint32_t j:s.adjoining) {
                if(j>=n||!snapshot.sectors[j].adjacency_valid||
                   !lights[i].equivalent(lights[j]))continue;
                auto const &reverse=snapshot.sectors[j].adjoining;
                if(std::find(reverse.begin(),reverse.end(),i)==reverse.end())continue;
                uint32_t a=find(i),b=find(j);
                if(a!=b)region[b]=a;
            }
        }
        for(uint32_t i=0;i<n;++i)region[i]=find(i);
        for(uint32_t i=0;i<n;++i) {
            auto const &s=snapshot.sectors[i];
            if(!s.valid)continue;
            if(region[i]==i)++region_count;
            auto &out=boundaries[region[i]];
            // Unknown adjacency cannot be treated as a uniform region.
            if(!s.adjacency_valid)out.push_back({i,i,nullptr,false});
            for(uint32_t j:s.adjoining) {
                if(j>=n) {out.push_back({i,i,nullptr,false});continue;}
                if(region[i]==region[j]) {
                    ++internal_count;
                    continue;
                }
                auto const &other=snapshot.sectors[j];
                bool captured=false;
                if(s.portal_geometry_valid && other.portal_geometry_valid) {
                    for(auto const &p:s.portals) {
                        if(p.destination!=j)continue;
                        captured=true;
                        bool reciprocal=false;
                        for(auto const &q:other.portals)
                            if(q.destination==i && sector_crossing_matching_portals(p,q)) {
                                reciprocal=lights[i].valid && lights[j].valid &&
                                    lights[i].cmp_valid && lights[j].cmp_valid &&
                                    other.adjacency_valid &&
                                    sector_crossing_portal_side_proof(s,p.plane)&&
                                    sector_crossing_portal_side_proof(other,q.plane);
                                if(reciprocal)break;
                            }
                        out.push_back({i,j,&p,reciprocal});
                        ++external_count;
                    }
                }
                if(!captured)out.push_back({i,j,nullptr,false});
            }
        }
        if(stats) {
            stats->lighting_regions+=region_count;
            stats->lighting_boundaries+=external_count;
            stats->lighting_internal_edges+=internal_count;
        }
    }
    // Unbounded geometric discovery (within legacy two-hop reach).
    // Shared by all Things with this owner sector; the GPU budget is
    // applied only after per-mesh rejection and lighting comparison.
    std::vector<uint32_t> const &neighborhood(
        sector_crossing_snapshot const &snapshot,uint32_t owner)
    {
        auto existing=neighborhoods.find(owner);
        if(existing!=neighborhoods.end())return existing->second;
        std::vector<uint32_t> result{owner};
        std::unordered_map<uint32_t,bool> seen;
        seen.emplace(owner,true);
        size_t first=0,last=1;
        for(int depth=0;depth<2;++depth) {
            for(size_t k=first;k<last;++k) {
                auto const &s=snapshot.sectors[result[k]];
                if(!s.adjacency_valid)continue;
                for(uint32_t j:s.adjoining)
                    if(j<snapshot.sectors.size() && snapshot.sectors[j].valid &&
                       seen.emplace(j,true).second)result.push_back(j);
            }
            first=last;last=result.size();
        }
        return neighborhoods.emplace(owner,std::move(result)).first->second;
    }
};
inline bool sector_crossing_boundary_broad_overlap(
    sector_crossing_snapshot const &snapshot,sector_crossing_lighting_boundary const &b,
    sector_crossing_vec3 const &center,float radius)
{
    if(b.portal)
        return sector_crossing_sphere_overlaps_box(center,radius,
            b.portal->bounds_min,b.portal->bounds_max) &&
            std::abs(sector_crossing_plane_distance(b.portal->plane,center))<=radius;
    auto const &s=snapshot.sectors[b.source];
    auto const &d=snapshot.sectors[b.destination];
    return sector_crossing_sphere_overlaps_box(center,radius,s.bounds_min,s.bounds_max)&&
           (!d.valid || sector_crossing_sphere_overlaps_box(center,radius,d.bounds_min,d.bounds_max));
}
inline bool sector_crossing_lighting_plane_equal(
    sector_crossing_plane const &a,sector_crossing_plane const &b)
{
    // Coplanar subdivisions may have different floating-point anchors.
    for(int k=0;k<3;++k)
        if(std::abs(double(a.normal[k])-b.normal[k])>1e-6)return false;
    return std::abs(double(a.offset)-b.offset)<=1e-4;
}
inline sector_crossing_portal_audit sector_crossing_select_lighting_boundary(
    sector_crossing_snapshot const &snapshot,sector_crossing_frame_lighting &frame,
    gpu_3do_instance const &instance,uint32_t owner,sector_crossing_vec3 const &center,
    float radius,float width,sector_crossing_lighting_boundary const *&selected,
    sector_crossing_stage_stats *stats)
{
    using audit=sector_crossing_portal_audit;
    selected=nullptr;
    uint32_t root=frame.region[owner];
    auto const &list=frame.boundaries[root];
    float margin=width+0.001f+2e-6f*std::max({1.0f,std::abs(center[0]),
        std::abs(center[1]),std::abs(center[2])});
    float reach=radius+margin;
    // The authored Thing sphere is only a cache envelope when it actually
    // contains this transformed mesh sphere. Animated/oversized nodes
    // outside it query independently; no unsafe authored-radius rejection.
    std::vector<uint32_t> const *indices=nullptr;
    if(instance.shadow_owner && instance.owning_thing_world_position_valid &&
       instance.owning_thing_lod_radius_valid &&
       sector_crossing_finite(instance.owning_thing_world_position) &&
       std::isfinite(instance.owning_thing_lod_radius)) {
        auto const &p=instance.owning_thing_world_position;
        float rr=instance.owning_thing_lod_radius;
        double d2=0;
        for(int k=0;k<3;++k){double d=double(center[k])-p[k];d2+=d*d;}
        if(std::sqrt(d2)+radius<=rr) {
            auto it=frame.things.find(instance.shadow_owner);
            if(it!=frame.things.end() && it->second.owner_region==root &&
               it->second.center==p && it->second.radius==rr) {
                indices=&it->second.indices;
                if(stats)++stats->thing_boundary_hits;
            } else {
                sector_crossing_thing_boundaries entry{};
                entry.owner_region=root;entry.center=p;entry.radius=rr;
                // Guard based on whole envelope rather than this node.
                float outer=rr+width+0.002f+2e-6f*(rr+
                    std::max({1.0f,std::abs(p[0]),std::abs(p[1]),std::abs(p[2])}));
                for(uint32_t k=0;k<list.size();++k)
                    if(sector_crossing_boundary_broad_overlap(snapshot,list[k],p,outer))
                        entry.indices.push_back(k);
                auto stored=frame.things.insert_or_assign(instance.shadow_owner,std::move(entry));
                indices=&stored.first->second.indices;
                if(stats)++stats->thing_boundary_queries;
            }
        }
    }
    auto inspect=[&](sector_crossing_lighting_boundary const &b)->bool {
        if(!sector_crossing_boundary_broad_overlap(snapshot,b,center,reach))return true;
        if(!b.portal||!b.verified) {
            if(stats)++stats->portal_reciprocal;
            return false;
        }
        if(!sector_crossing_portal_aperture_overlap(*b.portal,center,radius,nullptr,margin))
            return true;
        if(selected && (frame.region[b.destination]!=frame.region[selected->destination] ||
           !sector_crossing_lighting_plane_equal(b.portal->plane,selected->portal->plane))) {
            if(stats)++stats->portal_multiple;
            return false;
        }
        if(!selected)selected=&b;
        return true;
    };
    if(indices) {
        for(uint32_t k:*indices)if(!inspect(list[k]))return audit::ambiguous;
    } else {
        for(auto const &b:list)if(!inspect(b))return audit::ambiguous;
    }
    if(!selected)return audit::no_near_portal;
    // A second boundary on the destination side may require three states
    // even if the owner's logical region has only one nearby exit.
    for(auto const &b:frame.boundaries[frame.region[selected->destination]]) {
        if(!sector_crossing_boundary_broad_overlap(snapshot,b,center,reach))continue;
        if(b.portal && !sector_crossing_portal_aperture_overlap(*b.portal,center,radius,nullptr,margin))
            continue;
        auto reverse=selected->portal->plane;
        for(float &v:reverse.normal)v=-v;
        reverse.offset=-reverse.offset;
        if(!b.verified||!b.portal||frame.region[b.destination]!=root||
           !sector_crossing_lighting_plane_equal(b.portal->plane,reverse)) {
            if(stats)++stats->portal_multiple;
            return audit::ambiguous;
        }
    }
    return audit::eligible;
}
template<class Read>
std::shared_ptr<gpu_3do_crossing_state const>
sector_crossing_stage_instance(
    sector_crossing_snapshot const &snapshot,
    std::vector<sector_crossing_plane_range> const &plane_ranges,
    gpu_3do_instance const &instance,Read const &read,
    bool can_replace_tint,uint32_t identity_cmp=0U,bool overbright=false,
    sector_crossing_stage_stats *stats=nullptr,bool portal_mode=false,
    float portal_width=sector_crossing_portal_audit_width,
    sector_crossing_frame_lighting *frame=nullptr)
{
    if(stats)++stats->considered;
    if(!instance.owning_sector_valid || !instance.geometry ||
       instance.shadow_only || instance.camera_hud ||
       instance.skybox_vertex_lighting ||
       instance.is_sprite_quad || instance.is_projected_decal ||
       instance.transient_procedural ||
       snapshot.world==0 ||
       sector_crossing_snapshot_needs_no_planes(snapshot) ||
       plane_ranges.size()!=snapshot.sectors.size())
        return {};
    if(stats)++stats->eligible;
    sector_crossing_vec3 origin{};
    float radius=0.0f;
    if(!sector_crossing_instance_sphere(instance,origin,radius))return {};
    if(stats)++stats->sphere_valid;
    sector_crossing_frame_lighting local_frame;
    sector_crossing_lighting_boundary const *boundary=nullptr;
    bool portal_eligible=false;
    uint32_t owner_index=0;
    auto const owner_it=snapshot.index_by_id.find(instance.owning_sector_id);
    if(owner_it==snapshot.index_by_id.end()||owner_it->second>=snapshot.sectors.size())return {};
    owner_index=owner_it->second;
    auto const instance_tint=can_replace_tint && instance.sector_tint_valid
        ?instance.sector_tint:std::array<float,3>{};
    if(portal_mode) {
        if(!frame) {
            local_frame.build(snapshot,read,can_replace_tint,identity_cmp,overbright,stats);
            frame=&local_frame;
        }
        auto const &owner=frame->lights[owner_index];
        // The native mesh snapshot is authoritative (e.g. identity CMP,
        // IR and unusual per-Thing overrides). Never merge on a mismatch.
        bool const matches=owner.valid && owner.cmp_valid &&
            owner.cmp==instance.colormap_tint && owner.tint==instance_tint;
        using audit=sector_crossing_portal_audit;
        auto status=audit::unavailable;
        if(matches) {
            if(frame->boundaries[frame->region[owner_index]].empty()) {
                if(stats){++stats->identical_skipped;++stats->graph_uniform_skipped;}
                return {};
            }
            status=sector_crossing_select_lighting_boundary(snapshot,*frame,instance,
                owner_index,origin,radius,portal_width,boundary,stats);
        } else if(stats)++stats->graph_owner_mismatch;
        portal_eligible=status==audit::eligible;
        if(stats) {
            switch(status) {
            case audit::unavailable: ++stats->portal_unavailable;break;
            case audit::no_near_portal: ++stats->portal_not_near;break;
            case audit::ambiguous: ++stats->portal_ambiguous;break;
            case audit::eligible: ++stats->portal_eligible;++stats->portal_sphere_eligible;break;
            }
        }
    }
    bool const blend=portal_mode && portal_eligible && boundary && boundary->portal;
    // A wholly contained mesh cannot need multi-sector shader descriptors.
    // The containment proof is conservative; unknown bounds fail open.
    {
        auto const owner_it=snapshot.index_by_id.find(instance.owning_sector_id);
        if(owner_it!=snapshot.index_by_id.end() &&
           owner_it->second<snapshot.sectors.size()) {
            auto const proof=sector_crossing_prove_owner_mesh(
                snapshot.sectors[owner_it->second],instance,origin,radius);
            if(proof!=sector_crossing_owner_proof::none) {
                if(stats) {
                    if(proof==sector_crossing_owner_proof::interior_sphere)
                        ++stats->proof_interior;
                    else if(proof==sector_crossing_owner_proof::plane_sphere)
                        ++stats->proof_sphere;
                    else ++stats->proof_oriented_box;
                }
                if(stats) {
                    if(!blend)++stats->owner_culled;
                    if(portal_eligible)++stats->portal_eligible_owner_culled;
                }
                if(!blend)return {};
            }
        }
    }
    sector_crossing_candidates choices{};
    if(blend) {
        choices.count=2U;
        choices.indices[0]=owner_index;
        choices.indices[1]=boundary->destination;
    } else if(portal_mode && frame) {
        // Do not abandon the whole mesh just because broad-phase discovery
        // found more sectors than the four-slot legacy shader can represent.
        // Reject definitely irrelevant volumes, then retain the nearest
        // plausible volumes. This is an explicitly counted approximation
        // until the variable-length complex-intersection shader exists.
        choices.indices[0]=owner_index;choices.count=1;
        std::array<double,sector_crossing_candidates::capacity> scores{};
        auto const &owner=frame->lights[owner_index];
        bool all_same=owner.valid;
        uint32_t relevant=0;
        for(uint32_t j:frame->neighborhood(snapshot,owner_index)) {
            if(j==owner_index)continue;
            auto const &s=snapshot.sectors[j];
            if(!sector_crossing_sphere_overlaps_box(origin,radius,s.bounds_min,s.bounds_max))
                continue;
            double score=0;
            bool possible=true;
            for(auto const &p:s.planes) {
                double d=sector_crossing_plane_distance(p,origin);
                if(d < -sector_crossing_support(p.normal,radius,nullptr)-0.001) {
                    // Native interior boxes can override these planes.
                    if(!s.has_interior_box || !sector_crossing_sphere_overlaps_box(
                        origin,radius,s.interior_min,s.interior_max))possible=false;
                    if(!possible)break;
                }
                score=std::max(score,-d);
            }
            if(!possible)continue;
            ++relevant;
            auto const &light=frame->lights[j];
            all_same=all_same && light.valid && light.cmp_valid &&
                std::clamp(instance.ambient+(light.light-owner.light),0.0f,
                    authored_light_limit(overbright))==instance.ambient &&
                light.cmp==instance.colormap_tint && light.tint==instance_tint;
            auto const &range=plane_ranges[j];
            if(!light.valid||!range.count||range.count>sector_crossing_gpu_max_planes||
               range.count!=s.planes.size())continue;
            uint32_t k=choices.count;
            if(k==choices.capacity) {
                k=choices.capacity-1;
                if(score>=scores[k])continue;
            } else ++choices.count;
            while(k>1 && score<scores[k-1]) {
                scores[k]=scores[k-1];choices.indices[k]=choices.indices[k-1];--k;
            }
            scores[k]=score;choices.indices[k]=j;
        }
        if(relevant && all_same) {
            if(stats)++stats->identical_skipped;
            return {};
        }
        if(relevant>choices.capacity-1 && stats)++stats->fallback_truncated;
        if(choices.count<2 && stats)++stats->fallback_no_candidates;
    } else choices=sector_crossing_collect_candidates(snapshot,origin,radius,instance.owning_sector_id);
    if(choices.overflow || choices.count<2 ||
       choices.count>sector_crossing_candidates::capacity)return {};
    if(stats)++stats->multi_candidates;
    auto result=std::make_shared<gpu_3do_crossing_state>();
    result->count=choices.count;
    float owner_light=0.0f;
    bool comparable=true;
    for(uint32_t i=0;i<choices.count;++i) {
        auto const index=choices.indices[i];
        if(index>=snapshot.sectors.size())return {};
        auto const &sector=snapshot.sectors[index];
        auto const &range=plane_ranges[index];
        if(!sector.valid || (!blend && (range.count==0U ||
           range.count>sector_crossing_gpu_max_planes ||
           range.count!=sector.planes.size())) ||
           (i==0 && sector.id!=instance.owning_sector_id))return {};
        auto const live=portal_mode && frame ?frame->lights[index]:
            sector_crossing_read_light(sector,read,can_replace_tint,identity_cmp,overbright);
        if(!live.valid)return {};
        auto &slot=result->sectors[i];
        slot.bounds_min=sector.bounds_min;
        slot.bounds_max=sector.bounds_max;
        slot.interior_min=sector.interior_min;
        slot.interior_max=sector.interior_max;
        slot.interior_valid=sector.has_interior_box;
        slot.plane_start=range.first;
        slot.plane_count=range.count;
        float const sector_light=live.light;
        if(i==0)owner_light=sector_light;
        // Preserve global sithRender extra, IR override and Thing emission
        // in the native camera snapshot, but never exceed the selected cap
        // when translating the owning sector's ambient into a neighbor.
        slot.ambient=i==0?instance.ambient:std::clamp(
            portal_mode?instance.ambient+(sector_light-owner_light):
                        instance.ambient+sector_light-owner_light,
            0.0f,authored_light_limit(overbright));
        if(i==0) {
            slot.cmp_tint=instance.colormap_tint;
            slot.sector_tint=can_replace_tint && instance.sector_tint_valid
                ? instance.sector_tint : std::array<float,3>{{0.0f,0.0f,0.0f}};
        } else {
            // The native cache skips the multiplier on the identity CMP.
            // Explicit zero on a NON-identity CMP is still meaningful.
            if(live.cmp_valid)slot.cmp_tint=live.cmp;
            else comparable=false;
            slot.sector_tint=live.tint;
        }
    }
    // On a truncated fallback the omitted volumes may differ; only the
    // pre-truncation comparison is allowed to discard the descriptor.
    if(portal_mode && blend && comparable) {
        auto const &owner=result->sectors[0];
        bool identical=true;
        for(uint32_t i=1;i<result->count;++i) {
            auto const &s=result->sectors[i];
            identical=identical && s.ambient==owner.ambient &&
                s.cmp_tint==owner.cmp_tint && s.sector_tint==owner.sector_tint;
        }
        if(identical) {
            if(stats)++stats->identical_skipped;
            return {};
        }
    }
    if(blend && comparable && choices.count==2U &&
       choices.indices[1]==boundary->destination) {
        auto const &plane=boundary->portal->plane;
        result->portal_plane={{-plane.normal[0],
            -plane.normal[1],-plane.normal[2],-plane.offset}};
        result->portal_width=portal_width;
        if(stats)++stats->portal_staged;
    } else if(portal_mode && stats)++stats->portal_fallback;
    if(stats)++stats->staged;
    return result;
}
} // namespace jkgm
