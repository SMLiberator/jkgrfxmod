#pragma once
// CPU-only directional convex hull. Intersect the supporting half-spaces
// of the source model, then triangulate each nonredundant planar polygon.
#include "impostor_atlas.hpp"
#include <map>
#include <vector>
namespace jkgm {
struct mesh_impostor_geometry {
    std::vector<impostor_vec3> positions;
    std::vector<uint32_t> indices;
};
namespace mesh_impostor_detail {
using vec=std::array<double,3>;
inline vec sub(vec const &a,vec const &b) {
    return {{a[0]-b[0],a[1]-b[1],a[2]-b[2]}};
}
inline double dot(vec const &a,vec const &b) {
    return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
}
inline vec cross(vec const &a,vec const &b) {
    return {{a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]}};
}
struct plane {vec normal;double support;};
}
inline mesh_impostor_geometry make_mesh_impostor_hull(
    std::vector<impostor_vec3> const &points,unsigned plane_count) {
    using namespace mesh_impostor_detail;
    if(points.size()<4 || (plane_count!=6 && plane_count!=14 &&
       plane_count!=18 && plane_count!=26))return {};
    vec lo{{points[0][0],points[0][1],points[0][2]}},hi=lo;
    for(auto const &p:points)for(unsigned k=0;k<3;++k) {
        if(!std::isfinite(p[k]))return {};
        lo[k]=(std::min)(lo[k],double(p[k]));
        hi[k]=(std::max)(hi[k],double(p[k]));
    }
    vec center{};
    double scale=0;
    for(unsigned k=0;k<3;++k) {
        center[k]=0.5*(lo[k]+hi[k]);
        scale=(std::max)(scale,hi[k]-lo[k]);
    }
    if(!(scale>0))return {};
    for(unsigned k=0;k<3;++k)if(hi[k]-lo[k]<scale*1e-6)return {};
    std::vector<vec> normalized;
    normalized.reserve(points.size());
    for(auto const &p:points)
        normalized.push_back({{(p[0]-center[0])/scale,(p[1]-center[1])/scale,
                               (p[2]-center[2])/scale}});
    std::vector<plane> planes;
    for(int x=-1;x<=1;++x)for(int y=-1;y<=1;++y)for(int z=-1;z<=1;++z) {
        int const count=(x!=0)+(y!=0)+(z!=0);
        if(!count || (count==2 && plane_count!=18 && plane_count!=26) ||
           (count==3 && plane_count!=14 && plane_count!=26))continue;
        double const inv=1.0/std::sqrt(double(count));
        vec normal{{x*inv,y*inv,z*inv}};
        double support=-std::numeric_limits<double>::infinity();
        for(auto const &p:normalized)support=(std::max)(support,dot(normal,p));
        planes.push_back({normal,support});
    }
    // At most C(26,3)=2600 plane triples. Solve in a centered unit-scale
    // frame to keep tolerances independent of the original model size.
    constexpr double eps=1e-8;
    std::vector<vec> vertices;
    for(size_t i=0;i<planes.size();++i)for(size_t j=i+1;j<planes.size();++j)
        for(size_t k=j+1;k<planes.size();++k) {
            auto const &a=planes[i],&b=planes[j],&c=planes[k];
            auto const bc=cross(b.normal,c.normal),ca=cross(c.normal,a.normal),
                       ab=cross(a.normal,b.normal);
            double const det=dot(a.normal,bc);
            if(std::fabs(det)<eps)continue;
            vec p{};
            for(unsigned n=0;n<3;++n)p[n]=(a.support*bc[n]+b.support*ca[n]+c.support*ab[n])/det;
            bool inside=true;
            for(auto const &q:planes)if(dot(q.normal,p)>q.support+eps){inside=false;break;}
            if(!inside)continue;
            bool duplicate=false;
            for(auto const &v:vertices) {
                auto const delta=sub(v,p);
                if(dot(delta,delta)<eps*eps){duplicate=true;break;}
            }
            if(!duplicate)vertices.push_back(p);
        }
    if(vertices.size()<4)return {};
    mesh_impostor_geometry result;
    double volume6=0;
    // Shared vertex indices preserve closed edges. All faces wind outward.
    for(auto const &p:planes) {
        std::vector<uint32_t> face;
        vec middle{};
        for(uint32_t k=0;k<vertices.size();++k)
            if(std::fabs(dot(p.normal,vertices[k])-p.support)<4*eps) {
                face.push_back(k);
                for(unsigned n=0;n<3;++n)middle[n]+=vertices[k][n];
            }
        if(face.size()<3)continue;
        for(auto &n:middle)n/=double(face.size());
        vec const reference=std::fabs(p.normal[2])>0.9?vec{{0,1,0}}:vec{{0,0,1}};
        auto const u=cross(reference,p.normal),v=cross(p.normal,u);
        std::sort(face.begin(),face.end(),[&](uint32_t a,uint32_t b) {
            auto const da=sub(vertices[a],middle),db=sub(vertices[b],middle);
            double const aa=std::atan2(dot(da,v),dot(da,u)),bb=std::atan2(dot(db,v),dot(db,u));
            return aa==bb?a<b:aa<bb;
        });
        for(size_t k=1;k+1<face.size();++k) {
            auto const &a=vertices[face[0]],&b=vertices[face[k]],&c=vertices[face[k+1]];
            auto const n=cross(sub(b,a),sub(c,a));
            if(dot(n,p.normal)<=eps*eps)continue;
            result.indices.insert(result.indices.end(),{face[0],face[k],face[k+1]});
            volume6+=dot(a,cross(b,c));
        }
    }
    // Fail safely for degenerate or numerically ambiguous hulls instead of
    // submitting an open or inverted surface as a replacement.
    if(result.indices.empty() || !(volume6>eps))return {};
    std::map<std::pair<uint32_t,uint32_t>,std::pair<int,int>> edges;
    for(size_t i=0;i<result.indices.size();i+=3)
        for(unsigned k=0;k<3;++k) {
            uint32_t a=result.indices[i+k],b=result.indices[i+(k+1)%3];
            auto &e=edges[{(std::min)(a,b),(std::max)(a,b)}];
            ++e.first;e.second+=a<b?1:-1;
        }
    for(auto const &e:edges)if(e.second.first!=2 || e.second.second!=0)return {};
    result.positions.reserve(vertices.size());
    for(auto const &p:vertices)result.positions.push_back({{
        float(center[0]+scale*p[0]),float(center[1]+scale*p[1]),float(center[2]+scale*p[2])}});
    return result;
}
} // namespace jkgm
