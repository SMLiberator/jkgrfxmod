#pragma once
#include "model.hpp"
#include "reference/impostor_atlas.hpp"
namespace impostor_helper {
inline std::array<Vec3,8> boxCorners(Vec3 lo,Vec3 hi){
    std::array<Vec3,8> p{};
    for(unsigned i=0;i<8;++i)for(unsigned k=0;k<3;++k)
        p[i][k]=(i&(1U<<k))?hi[k]:lo[k];
    return p;
}
inline float billboardArea(std::array<float,4> const &bounds){
    return std::max(0.f,bounds[2]-bounds[0])*std::max(0.f,bounds[3]-bounds[1]);
}
// Intersect each real geometry ray with the unbiased billboard plane.
// The original shader coordinate system is unchanged; only the submitted
// rectangle changes. For a rigid transform, extrema occur at vertices.
template<class Points>
bool projectedBillboardBounds(jkgm::impostor_billboard &b,
    jkgm::gpu_3do_matrix34 const &mv,Points const &points,bool ortho,
    float paddingUV){
    if(!b.valid||points.empty())return false;
    float rr=dot(b.right,b.right),uu=dot(b.up,b.up),ru=dot(b.right,b.up);
    float det=rr*uu-ru*ru;
    if(!(det>1e-12f))return false;
    auto n=unit(cross(b.right,b.up));
    float plane=dot(n,b.center);
    std::array<float,4> bounds{1e20f,1e20f,-1e20f,-1e20f};
    for(auto const &p:points){
        auto v=jkgm::gpu_3do_native_transform_point(mv,p);
        if(!ortho){
            float d=dot(n,v);
            if(v[1]<=.01f||std::abs(d)<1e-6f||d*plane<=0.f)return false;
            v=mul(v,plane/d);
        }
        auto delta=sub(v,b.center);
        float r=dot(delta,b.right),u=dot(delta,b.up);
        float x=.5f+(r*uu-u*ru)/det,y=.5f+(u*rr-r*ru)/det;
        if(!std::isfinite(x)||!std::isfinite(y))return false;
        bounds[0]=std::min(bounds[0],x);bounds[1]=std::min(bounds[1],y);
        bounds[2]=std::max(bounds[2],x);bounds[3]=std::max(bounds[3],y);
    }
    // Keep a guard band for filtering and approximate reconstruction.
    paddingUV=std::max(0.f,paddingUV);
    bounds[0]-=paddingUV;bounds[1]-=paddingUV;bounds[2]+=paddingUV;bounds[3]+=paddingUV;
    if(!(billboardArea(bounds)>0.f))return false;
    for(int i=0;i<4;++i){
        float depth=b.center[1]+(bounds[(i&1)?2:0]-.5f)*b.right[1]+(bounds[(i&2)?3:1]-.5f)*b.up[1];
        if(!(depth>.01f))return false;
    }
    b.uv_bounds=bounds;return true;
}
}
