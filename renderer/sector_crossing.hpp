#pragma once
// Read-only, bounded CPU sector crossing foundation. Sector volume
// behavior follows JK's plane-based sithIntersect_IsSphereInSector.
// Engine pointers come from JKGM's validated SithWorld/SithSector layout;
// OpenJKDF2 is a reference for semantics, never for absolute addresses.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

namespace jkgm {
using sector_crossing_vec3=std::array<float,3>;
struct sector_crossing_plane {
    sector_crossing_vec3 normal{};
    float offset=0.0f; // dot(normal,world_position)+offset>=0 is inside
};
// Directed native portal: its plane points into the owning sector.
struct sector_crossing_portal {
    uint32_t destination=0;
    sector_crossing_plane plane{};
    std::vector<sector_crossing_vec3> polygon;
    std::vector<sector_crossing_plane> aperture_edges;
    sector_crossing_vec3 bounds_min{},bounds_max{};
};
struct sector_crossing_region {
    uint32_t id=0;
    uintptr_t native_sector=0;
    sector_crossing_vec3 bounds_min{},bounds_max{};
    sector_crossing_vec3 interior_min{},interior_max{};
    bool has_interior_box=false,valid=false;
    bool adjacency_valid=false; // false on malformed linked adjoin lists
    std::vector<uint32_t> adjoining; // native sector table indices, not IDs
    std::vector<sector_crossing_plane> planes;
    // Independent from legacy volume validity: a bad polygon must not
    // disable existing vertex/fragment sector classification.
    bool portal_geometry_valid=false;
    std::vector<sector_crossing_portal> portals;
};
struct sector_crossing_snapshot {
    uintptr_t world=0;
    uint32_t native_sector_count=0;
    size_t valid_count=0;
    std::vector<sector_crossing_region> sectors;
    // Built on world capture; per-Thing lookup must never scan all sectors.
    std::unordered_map<uint32_t,uint32_t> index_by_id;
};
// A successfully captured world with fewer than two valid regions can
// never stage a crossing descriptor. A failed/uninitialized capture is
// not a cached negative result: retry it on a later frame.
inline bool sector_crossing_snapshot_needs_no_planes(
    sector_crossing_snapshot const &snapshot)
{
    return snapshot.world!=0U && snapshot.valid_count==1U;
}
inline bool sector_crossing_cache_matches(
    sector_crossing_snapshot const &snapshot,
    std::array<uint32_t,6> const &cached_signature,
    uintptr_t world,std::array<uint32_t,6> const &signature,
    bool plane_buffer_ready)
{
    return world!=0U && snapshot.world==world &&
           cached_signature==signature &&
           (plane_buffer_ready ||
            sector_crossing_snapshot_needs_no_planes(snapshot));
}
inline bool sector_crossing_finite(sector_crossing_vec3 const &v) {
    return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
}
inline bool sector_crossing_valid_box(
    sector_crossing_vec3 const &lo,sector_crossing_vec3 const &hi)
{
    if(!sector_crossing_finite(lo)||!sector_crossing_finite(hi))return false;
    for(int j=0;j<3;++j)if(lo[j]>hi[j])return false;
    return true;
}
inline bool sector_crossing_box_contains(
    sector_crossing_vec3 const &lo,sector_crossing_vec3 const &hi,
    sector_crossing_vec3 const &p,float e=0.0f)
{
    for(int j=0;j<3;++j)
        if(p[j]<lo[j]-e || p[j]>hi[j]+e)return false;
    return true;
}
inline bool sector_crossing_sphere_overlaps_box(
    sector_crossing_vec3 const &origin,float radius,
    sector_crossing_vec3 const &lo,sector_crossing_vec3 const &hi)
{
    if(!sector_crossing_finite(origin) || !std::isfinite(radius) ||
       radius<0.0f)return false;
    double distance_squared=0.0;
    for(int j=0;j<3;++j) {
        double d=origin[j]<lo[j] ? double(lo[j])-origin[j] :
                 (origin[j]>hi[j] ? double(origin[j])-hi[j] : 0.0);
        distance_squared+=d*d;
    }
    return distance_squared<=double(radius)*radius;
}
inline bool sector_crossing_contains(
    sector_crossing_region const &sector,
    sector_crossing_vec3 const &point,float epsilon=0.0001f)
{
    if(!sector.valid || !sector_crossing_finite(point) ||
       !std::isfinite(epsilon) || epsilon<0.0f ||
       !sector_crossing_box_contains(
           sector.bounds_min,sector.bounds_max,point,epsilon))return false;
    // Like native JK, a point strictly inside a collision box needs no
    // face tests. The bounds still must match.
    if(sector.has_interior_box) {
        bool inside=true;
        for(int j=0;j<3;++j)
            if(point[j]<=sector.interior_min[j] ||
               point[j]>=sector.interior_max[j])inside=false;
        if(inside)return true;
    }
    for(auto const &plane:sector.planes) {
        double distance=double(point[0])*plane.normal[0]+
                        double(point[1])*plane.normal[1]+
                        double(point[2])*plane.normal[2]+plane.offset;
        if(distance< -epsilon)return false;
    }
    return !sector.planes.empty();
}
// At most four candidate shading regions including the native owner,
// while traversing up to two Adjoin hops in a 64-node fixed-size queue.
// Geometry belonging to a single animated *mesh* may lie wholly inside a
// neighbor even when its owning Thing (or other meshes) is in the owner.
// Thus traversal cannot require the intermediate region to overlap this
// mesh's bounds: AABBs filter final candidates, NOT graph connectivity.
struct sector_crossing_candidates {
    static constexpr uint32_t capacity=4;
    std::array<uint32_t,capacity> indices{};
    uint32_t count=0;
    bool overflow=false;
};
using sector_crossing_half_axes=std::array<sector_crossing_vec3,3>;
inline double sector_crossing_support(sector_crossing_vec3 const &n,
    double radius,sector_crossing_half_axes const *axes)
{
    if(!axes)return radius*std::sqrt(double(n[0])*n[0]+
        double(n[1])*n[1]+double(n[2])*n[2]);
    double support=0.0;
    for(auto const &a:*axes)
        support+=std::abs(double(n[0])*a[0]+double(n[1])*a[1]+double(n[2])*a[2]);
    return support;
}
inline bool sector_crossing_bound_overlaps_box(
    sector_crossing_vec3 const &center,float radius,
    sector_crossing_vec3 const &lo,sector_crossing_vec3 const &hi,
    sector_crossing_half_axes const *axes,double margin)
{
    if(!axes)return sector_crossing_sphere_overlaps_box(center,
        float(double(radius)+margin),lo,hi);
    for(int i=0;i<3;++i) {
        sector_crossing_vec3 n{};n[i]=1.0f;
        double extent=sector_crossing_support(n,radius,axes)+margin;
        if(double(center[i])+extent<lo[i] ||
           double(center[i])-extent>hi[i])return false;
    }
    return true;
}
inline sector_crossing_candidates sector_crossing_collect_candidates(
    sector_crossing_snapshot const &snapshot,
    sector_crossing_vec3 const &origin,float radius,uint32_t owner_id,
    sector_crossing_half_axes const *axes=nullptr,double margin=0.0)
{
    sector_crossing_candidates result{};
    if(!sector_crossing_finite(origin) ||
       !std::isfinite(radius) || radius<0.0f)return result;
    auto const owner=snapshot.index_by_id.find(owner_id);
    if(owner==snapshot.index_by_id.end() ||
       owner->second>=snapshot.sectors.size())return result;
    uint32_t const owner_index=owner->second;
    auto const &starting=snapshot.sectors[owner_index];
    if(!starting.valid || !starting.adjacency_valid)return result;

    // Native ownership is always slot 0, even when the geometry of
    // this particular mesh lies entirely in a linked neighboring room.
    result.indices[0]=owner_index;
    result.count=1;
    struct visit {uint32_t index=0; uint8_t depth=0;};
    constexpr size_t visit_limit=64;
    std::array<visit,visit_limit> visited{};
    size_t discovered=1;
    visited[0]={owner_index,0U};
    for(size_t head=0;head<discovered;++head) {
        auto const &current=snapshot.sectors[visited[head].index];
        if(visited[head].depth>=2U)continue;
        if(!current.adjacency_valid) {
            result={};return result; // never use incomplete adjacency
        }
        for(uint32_t neighbor_index:current.adjoining) {
            if(neighbor_index>=snapshot.sectors.size()) {
                result={};return result;
            }
            bool seen=false;
            for(size_t j=0;j<discovered;++j)
                if(visited[j].index==neighbor_index){seen=true;break;}
            if(seen)continue;
            auto const &next=snapshot.sectors[neighbor_index];
            if(!next.valid)continue; // not a classifiable region
            if(!next.adjacency_valid) {
                result={};return result;
            }
            if(discovered>=visit_limit) {
                result={};result.overflow=true;return result;
            }
            visited[discovered++]={neighbor_index,
                static_cast<uint8_t>(visited[head].depth+1U)};
            // An intermediate nonoverlapping sector remains traversable
            // so that owner 1 -> sector 8 -> sector 3 still reaches 3.
            if(!sector_crossing_bound_overlaps_box(
                   origin,radius,next.bounds_min,next.bounds_max,axes,margin))
                continue;
            if(result.count>=result.capacity) {
                result={};result.overflow=true;return result;
            }
            result.indices[result.count++]=neighbor_index;
        }
    }
    return result;
}
inline uint32_t sector_crossing_select(
    sector_crossing_snapshot const &snapshot,
    sector_crossing_candidates const &candidates,
    sector_crossing_vec3 const &point,uint32_t owner_id)
{
    if(candidates.overflow)return owner_id;
    for(uint32_t i=0;i<candidates.count;++i) {
        auto const index=candidates.indices[i];
        if(index<snapshot.sectors.size() &&
           sector_crossing_contains(snapshot.sectors[index],point))
            return snapshot.sectors[index].id;
    }
    return owner_id;
}
inline double sector_crossing_plane_distance(
    sector_crossing_plane const &p,sector_crossing_vec3 const &v)
{
    return double(p.normal[0])*v[0]+double(p.normal[1])*v[1]+
           double(p.normal[2])*v[2]+p.offset;
}
inline bool sector_crossing_make_plane(
    sector_crossing_vec3 const &normal,sector_crossing_vec3 const &anchor,
    sector_crossing_plane &out)
{
    if(!sector_crossing_finite(normal)||!sector_crossing_finite(anchor))
        return false;
    double n2=0.0;
    for(float n:normal)n2+=double(n)*n;
    if(!std::isfinite(n2)||n2<1e-12)return false;
    double const inv=1.0/std::sqrt(n2);
    for(int i=0;i<3;++i)out.normal[i]=float(normal[i]*inv);
    out.offset=float(-(double(out.normal[0])*anchor[0]+
                       double(out.normal[1])*anchor[1]+
                       double(out.normal[2])*anchor[2]));
    return std::isfinite(out.offset);
}
// Reject nonconvex, nonplanar and degenerate apertures. Edge normals lie
// in the portal plane, so distance to an edge also tests the projection.
inline bool sector_crossing_make_portal(
    uint32_t destination,sector_crossing_vec3 const &inward,
    std::vector<sector_crossing_vec3> const &polygon,
    sector_crossing_portal &out)
{
    if(polygon.size()<3U||polygon.size()>128U)return false;
    sector_crossing_portal p{};
    p.destination=destination;
    if(!sector_crossing_make_plane(inward,polygon.front(),p.plane))
        return false;
    p.bounds_min=p.bounds_max=polygon.front();
    sector_crossing_vec3 center{};
    for(auto const &v:polygon) {
        if(!sector_crossing_finite(v)||
           std::abs(sector_crossing_plane_distance(p.plane,v))>0.0001)
            return false;
        for(int i=0;i<3;++i) {
            p.bounds_min[i]=std::min(p.bounds_min[i],v[i]);
            p.bounds_max[i]=std::max(p.bounds_max[i],v[i]);
            center[i]+=v[i]/float(polygon.size());
        }
    }
    for(size_t i=0;i<polygon.size();++i) {
        auto const &a=polygon[i],&b=polygon[(i+1)%polygon.size()];
        sector_crossing_vec3 e{{b[0]-a[0],b[1]-a[1],b[2]-a[2]}};
        auto const &n=p.plane.normal;
        sector_crossing_vec3 edge{{n[1]*e[2]-n[2]*e[1],
            n[2]*e[0]-n[0]*e[2],n[0]*e[1]-n[1]*e[0]}};
        sector_crossing_plane ep{};
        if(!sector_crossing_make_plane(edge,a,ep))return false;
        if(sector_crossing_plane_distance(ep,center)<0.0) {
            for(auto &v:ep.normal)v=-v;
            ep.offset=-ep.offset;
        }
        if(sector_crossing_plane_distance(ep,center)<=0.0001)
            return false;
        for(auto const &v:polygon)
            if(sector_crossing_plane_distance(ep,v)<-0.0001)
                return false;
        p.aperture_edges.push_back(ep);
    }
    p.polygon=polygon;
    out=std::move(p);
    return true;
}
inline bool sector_crossing_same_plane(
    sector_crossing_plane const &a,sector_crossing_plane const &b,
    double sign=1.0)
{
    // Exact stored equality for the proof, rather than skipping an almost
    // parallel but distinct wall. Mismatches only reduce audit coverage.
    for(int i=0;i<3;++i)
        if(double(a.normal[i])!=sign*double(b.normal[i]))return false;
    return double(a.offset)==sign*double(b.offset);
}
inline bool sector_crossing_matching_portals(
    sector_crossing_portal const &a,sector_crossing_portal const &b)
{
    if(!sector_crossing_same_plane(a.plane,b.plane,-1.0)||
       a.polygon.size()!=b.polygon.size())return false;
    // Reciprocal polygons can have opposite winding or a different start.
    // Exact vertex equality is deliberately conservative.
    for(auto const &v:a.polygon)
        if(std::find(b.polygon.begin(),b.polygon.end(),v)==b.polygon.end())
            return false;
    return true;
}
// The portal plane must be an actual inward sector boundary. The
// interior-box shortcut must not accept points on the opposite side.
// Other solid walls do not clip this object's lighting: extending the
// plane through the entire mesh is intentional, even outside the volumes.
// Competing sectors/portals are checked separately by the caller.
inline bool sector_crossing_portal_side_proof(
    sector_crossing_region const &region,sector_crossing_plane const &shared)
{
    if(!region.valid||!sector_crossing_valid_box(
           region.bounds_min,region.bounds_max))return false;
    bool found=false;
    for(auto const &p:region.planes)
        if(sector_crossing_same_plane(p,shared)){found=true;break;}
    if(!found)return false;
    if(region.has_interior_box) {
        sector_crossing_vec3 corner{};
        for(int i=0;i<3;++i)
            corner[i]=shared.normal[i]>=0.0f
                ?region.interior_min[i]:region.interior_max[i];
        if(sector_crossing_plane_distance(shared,corner)<0.0)return false;
    }
    return true;
}
// A sphere intersects a finite convex aperture if its center is close
// enough to the plane and its projection lies inside the polygon, or
// if it reaches a polygon edge/vertex. The affine refinement uses
// separating half-spaces (conservative overlap, never containment).
inline bool sector_crossing_portal_aperture_overlap(
    sector_crossing_portal const &portal,sector_crossing_vec3 const &center,
    float radius,sector_crossing_half_axes const *axes,double margin)
{
    bool projected_inside=true;
    for(auto const &edge:portal.aperture_edges) {
        double const d=sector_crossing_plane_distance(edge,center);
        if(d < -sector_crossing_support(edge.normal,radius,axes)-margin)
            return false;
        if(d<0.0)projected_inside=false;
    }
    if(axes||projected_inside)return true;
    double const reach=double(radius)+margin;
    for(size_t i=0;i<portal.polygon.size();++i) {
        auto const &v=portal.polygon[i];
        auto const &w=portal.polygon[(i+1)%portal.polygon.size()];
        double edge[3]{},delta[3]{},length2=0.0,projection=0.0;
        for(int k=0;k<3;++k) {
            edge[k]=double(w[k])-v[k];
            delta[k]=double(center[k])-v[k];
            length2+=edge[k]*edge[k];
            projection+=delta[k]*edge[k];
        }
        if(length2<=0.0)continue;
        double const t=std::clamp(projection/length2,0.0,1.0);
        double distance2=0.0;
        for(int k=0;k<3;++k) {
            double const d=delta[k]-t*edge[k];
            distance2+=d*d;
        }
        if(distance2<=reach*reach)return true;
    }
    return false;
}
enum class sector_crossing_portal_audit {
    unavailable, no_near_portal, ambiguous, eligible
};
enum class sector_crossing_portal_rejection {
    none, multiple, candidates, reciprocal, aperture, volume
};
constexpr float sector_crossing_portal_audit_width=0.05f;
// Read-only single-portal eligibility. The sphere is a conservative bound
// of the transformed mesh. Expand candidate selection by the transition
// half-width so an approaching mesh can qualify before it crosses.
inline sector_crossing_portal_audit sector_crossing_audit_portal(
    sector_crossing_snapshot const &snapshot,
    sector_crossing_vec3 const &center,float radius,uint32_t owner_id,
    float width=sector_crossing_portal_audit_width,
    sector_crossing_half_axes const *axes=nullptr,
    sector_crossing_portal const **selected=nullptr,
    sector_crossing_portal_rejection *rejection=nullptr)
{
    using status=sector_crossing_portal_audit;
    using reason=sector_crossing_portal_rejection;
    if(selected)*selected=nullptr;
    if(rejection)*rejection=reason::none;
    auto reject=[&](reason why) {
        if(rejection)*rejection=why;
        return status::ambiguous;
    };
    if(!sector_crossing_finite(center)||!std::isfinite(radius)||radius<0||
       !std::isfinite(width)||width<=0)return status::unavailable;
    auto const it=snapshot.index_by_id.find(owner_id);
    if(it==snapshot.index_by_id.end()||it->second>=snapshot.sectors.size())
        return status::unavailable;
    auto const &owner=snapshot.sectors[it->second];
    if(!owner.valid||!owner.adjacency_valid||!owner.portal_geometry_valid)
        return status::unavailable;
    double magnitude=1.0;
    for(float v:center)magnitude=std::max(magnitude,std::abs(double(v)));
    double const guard=0.001+2e-6*magnitude;
    double const margin=double(width)+guard;
    auto broad_overlap=[&](sector_crossing_portal const &p) {
        return sector_crossing_bound_overlaps_box(
                   center,radius,p.bounds_min,p.bounds_max,axes,margin) &&
               std::abs(sector_crossing_plane_distance(p.plane,center))<=
                   sector_crossing_support(p.plane.normal,radius,axes)+margin;
    };
    auto aperture_overlap=[&](sector_crossing_portal const &p) {
        return sector_crossing_portal_aperture_overlap(
            p,center,radius,axes,margin);
    };
    sector_crossing_portal const *portal=nullptr;
    bool aperture_missed=false;
    for(auto const &p:owner.portals) {
        if(!broad_overlap(p))continue;
        if(!aperture_overlap(p)){aperture_missed=true;continue;}
        // Several coplanar apertures to the SAME neighbor represent one
        // infinite lighting boundary, even with different polygon sizes.
        if(portal && (p.destination!=portal->destination ||
           !sector_crossing_same_plane(p.plane,portal->plane)))
            return reject(reason::multiple);
        if(!portal)portal=&p;
    }
    if(!portal)return aperture_missed
        ?reject(reason::aperture):status::no_near_portal;
    auto const choices=sector_crossing_collect_candidates(
        snapshot,center,radius,owner_id,axes,margin);
    if(choices.overflow||choices.count!=2||
       choices.indices[1]!=portal->destination||
       portal->destination>=snapshot.sectors.size())
        return reject(reason::candidates);
    auto const &neighbor=snapshot.sectors[portal->destination];
    if(!neighbor.valid||!neighbor.adjacency_valid||
       !neighbor.portal_geometry_valid)return status::unavailable;
    sector_crossing_portal const *reverse=nullptr;
    for(auto const &p:neighbor.portals) {
        if(!broad_overlap(p)||!aperture_overlap(p))continue;
        if(p.destination!=it->second)return reject(reason::multiple);
        if(!sector_crossing_same_plane(portal->plane,p.plane,-1.0))
            return reject(reason::reciprocal);
        // At least one actual reciprocal polygon pair must match.
        // Other coplanar subdivisions are the same lighting boundary.
        if(sector_crossing_matching_portals(*portal,p))reverse=&p;
    }
    if(!reverse)return reject(reason::reciprocal);
    if(!sector_crossing_portal_side_proof(owner,portal->plane)||
       !sector_crossing_portal_side_proof(neighbor,reverse->plane))
        return reject(reason::volume);
    if(selected)*selected=portal;
    return status::eligible;
}

// Capture bounding boxes, optional interior box and collision/movement
// boundary planes from a JKGM native SithWorld. No pointers retained in
// shader state; invalid sector geometry fails closed as one whole region.
template<class Read>
bool sector_crossing_capture(Read const &read,uintptr_t world,
                             sector_crossing_snapshot &out)
{
    out={};
    if(world<0x10000U || world>=0x7ff00000U)return false;
    auto read32=[&](uintptr_t address,uint32_t &v) {
        return read(address,&v,sizeof(v));
    };
    uint32_t sectors=0,count=0,vertices=0,vertex_count=0,
             surfaces=0,surface_count=0;
    if(!read32(world+0x4cU,count) ||
       !read32(world+0x50U,sectors) ||
       !read32(world+0x88U,vertex_count) ||
       !read32(world+0x8cU,vertices) ||
       !read32(world+0xa8U,surface_count) ||
       !read32(world+0xacU,surfaces) ||
       !count || count>65536U || vertex_count>1000000U ||
       surface_count>1000000U ||
       sectors<0x10000U || surfaces<0x10000U || vertices<0x10000U ||
       uint64_t(sectors)+uint64_t(count)*0x98U>=0x7ff00000U ||
       uint64_t(surfaces)+uint64_t(surface_count)*0x5cU>=0x7ff00000U ||
       uint64_t(vertices)+uint64_t(vertex_count)*12U>=0x7ff00000U)
        return false;
    out.world=world;
    out.native_sector_count=count;
    out.sectors.reserve(count);
    out.index_by_id.reserve(count);
    size_t total_planes=0;
    for(uint32_t i=0;i<count;++i) {
        uintptr_t const address=uintptr_t(sectors)+uintptr_t(i)*0x98U;
        sector_crossing_region region{};
        region.native_sector=address;
        uint32_t flags=0,first_surface=0,num_surfaces=0;
        if(!read32(address,region.id) ||
           !read32(address+0x24U,num_surfaces) ||
           !read32(address+0x28U,first_surface) ||
           !read32(address+0x34U,flags) ||
           !read(address+0x70U,region.bounds_min.data(),12U) ||
           !read(address+0x7cU,region.bounds_max.data(),12U) ||
           !sector_crossing_valid_box(
               region.bounds_min,region.bounds_max) ||
           num_surfaces>surface_count) {
            out.sectors.push_back(std::move(region));continue;
        }
        if((flags&0x1000U)!=0U)
            region.has_interior_box=
                read(address+0x58U,region.interior_min.data(),12U) &&
                read(address+0x64U,region.interior_max.data(),12U) &&
                sector_crossing_valid_box(
                    region.interior_min,region.interior_max);
        bool good=num_surfaces>0U;
        uint64_t const surf_end=uint64_t(surfaces)+
                                  uint64_t(surface_count)*0x5cU;
        if(good && (first_surface<surfaces ||
           uint64_t(first_surface)>=surf_end ||
           (uint64_t(first_surface)-surfaces)%0x5cU!=0U ||
           uint64_t(num_surfaces)>(surf_end-first_surface)/0x5cU))
            good=false;
        if(good)for(uint32_t j=0;j<num_surfaces;++j) {
            uintptr_t const surf=uintptr_t(first_surface)+uintptr_t(j)*0x5cU;
            uint32_t parent=0,adjoin=0,surf_flags=0,index_ptr=0;
            sector_crossing_vec3 normal{};
            if(!read32(surf+0x08U,parent) ||
               !read32(surf+0x0cU,adjoin) ||
               !read32(surf+0x10U,surf_flags) ||
               !read32(surf+0x2cU,index_ptr) ||
               !read(surf+0x48U,normal.data(),12U) ||
               parent!=address || !sector_crossing_finite(normal)) {
                good=false;break;
            }
            bool movement=false;
            if(adjoin) {
                uint32_t adj_flags=0;
                if(adjoin<0x10000U || adjoin>=0x7ff00000U ||
                   !read32(adjoin,adj_flags)) {
                    good=false;break;
                }
                movement=(adj_flags&0x2U)!=0U;
            }
            if((surf_flags&0x4U)==0U && !movement)continue;
            uint32_t index=0;
            sector_crossing_vec3 anchor{};
            if(index_ptr<0x10000U || index_ptr>=0x7ff00000U ||
               !read32(index_ptr,index) || index>=vertex_count ||
               !read(uintptr_t(vertices)+uintptr_t(index)*12U,
                     anchor.data(),12U) ||
               !sector_crossing_finite(anchor)) {
                good=false;break;
            }
            double n2=double(normal[0])*normal[0]+
                      double(normal[1])*normal[1]+
                      double(normal[2])*normal[2];
            if(!std::isfinite(n2) || n2<1.0e-12 ||
               region.planes.size()>=16384U || total_planes>=1000000U) {
                good=false;break;
            }
            double inv=1.0/std::sqrt(n2);
            sector_crossing_plane plane{};
            for(int k=0;k<3;++k)
                plane.normal[k]=static_cast<float>(normal[k]*inv);
            plane.offset=static_cast<float>(
                -(double(anchor[0])*plane.normal[0]+
                  double(anchor[1])*plane.normal[1]+
                  double(anchor[2])*plane.normal[2]));
            if(!std::isfinite(plane.offset)){good=false;break;}
            region.planes.push_back(plane);
            ++total_planes;
        }
        region.valid=good && !region.planes.empty();
        if(!region.valid)region.planes.clear();
        else ++out.valid_count;

        // SithSector.adjoins (+0x2c) is a linked list of
        // SithSurfaceAdjoin records: +0x04 is the DESTINATION sector,
        // +0x10 is the next link. Do not follow mirror->sector: the
        // direct destination pointer already represents the neighbor.
        // Link topology is captured once per world, not once per Thing.
        uint32_t adjoin=0;
        bool links_ok=region.valid && read32(address+0x2cU,adjoin);
        uint32_t num_links=0;
        bool portals_ok=links_ok;
        while(links_ok && adjoin!=0U) {
            if(adjoin<0x10000U || adjoin>=0x7ff00000U ||
               num_links++>=num_surfaces) {
                links_ok=false;break; // includes cycles / malformed lists
            }
            uint32_t destination=0,next=0;
            if(!read32(uintptr_t(adjoin)+0x04U,destination) ||
               !read32(uintptr_t(adjoin)+0x10U,next)) {
                links_ok=false;break;
            }
            // Destination points directly into the current native
            // SithWorld sector table; never use or assume sector IDs.
            uint64_t const delta=destination>=sectors
                ? uint64_t(destination)-sectors : uint64_t(-1);
            if(delta>=uint64_t(count)*0x98U ||
               delta%0x98U!=0U) {
                links_ok=false;break;
            }
            uint32_t neighbor=static_cast<uint32_t>(delta/0x98U);
            if(neighbor!=i) {
                region.adjoining.push_back(neighbor);
                // Adjoin +0x08 is its native SithSurface back-reference.
                // Capture all geometric links, not only movement-enabled
                // ones, matching the legacy lighting candidate graph.
                uint32_t face=0,face_owner=0,face_adjoin=0,n=0,indices=0;
                sector_crossing_vec3 normal{};
                bool ok=portals_ok &&
                    read32(uintptr_t(adjoin)+0x08U,face) &&
                    face>=first_surface &&
                    uint64_t(face)<uint64_t(first_surface)+
                        uint64_t(num_surfaces)*0x5cU &&
                    (face-first_surface)%0x5cU==0U &&
                    read32(uintptr_t(face)+0x08U,face_owner) &&
                    face_owner==address &&
                    read32(uintptr_t(face)+0x0cU,face_adjoin) &&
                    face_adjoin==adjoin &&
                    read32(uintptr_t(face)+0x28U,n) && n>=3U && n<=128U &&
                    read32(uintptr_t(face)+0x2cU,indices) &&
                    indices>=0x10000U &&
                    uint64_t(indices)+uint64_t(n)*4U<0x7ff00000U &&
                    read(uintptr_t(face)+0x48U,normal.data(),12U);
                std::vector<sector_crossing_vec3> polygon;
                if(ok) {
                    std::array<uint32_t,128> ids{};
                    ok=read(indices,ids.data(),n*4U);
                    if(ok)polygon.resize(n);
                    for(uint32_t j=0;ok && j<n;++j)
                        ok=ids[j]<vertex_count &&
                           read(uintptr_t(vertices)+uintptr_t(ids[j])*12U,
                                polygon[j].data(),12U);
                }
                sector_crossing_portal p{};
                if(ok && sector_crossing_make_portal(
                       neighbor,normal,polygon,p))
                    region.portals.push_back(std::move(p));
                else portals_ok=false;
            } else portals_ok=false;
            adjoin=next;
        }
        if(links_ok) {
            std::sort(region.adjoining.begin(),region.adjoining.end());
            region.adjoining.erase(
                std::unique(region.adjoining.begin(),region.adjoining.end()),
                region.adjoining.end());
            region.adjacency_valid=true;
        } else {
            region.adjoining.clear();
        }
        region.portal_geometry_valid=links_ok && portals_ok;
        if(!region.portal_geometry_valid)region.portals.clear();
        if(region.valid)
            out.index_by_id.emplace(region.id,i);
        out.sectors.push_back(std::move(region));
    }
    return out.valid_count>0U;
}
} // namespace jkgm
