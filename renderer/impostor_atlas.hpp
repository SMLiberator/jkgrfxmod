#pragma once
// GL-independent octahedral impostor capture layout. View direction points
// from model center toward the capture eye; JK coordinates are R/F/U.
#include "gpu_3do_modelview.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
namespace jkgm {
using impostor_vec3=std::array<float,3>;
inline float impostor_dot(impostor_vec3 const &a,impostor_vec3 const &b) {
    return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
}
inline impostor_vec3 impostor_cross(impostor_vec3 const &a,impostor_vec3 const &b) {
    return {{a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]}};
}
inline impostor_vec3 impostor_normalize(impostor_vec3 v) {
    float const n=std::sqrt(impostor_dot(v,v));
    if(!(n>0.0f) || !std::isfinite(n))return {};
    for(float &x:v)x/=n;
    return v;
}
inline impostor_vec3 impostor_oct_decode(float x,float y) {
    impostor_vec3 v{{x,y,1.0f-std::fabs(x)-std::fabs(y)}};
    if(v[2]<0.0f) {
        v[0]=(1.0f-std::fabs(y))*(x<0.0f?-1.0f:1.0f);
        v[1]=(1.0f-std::fabs(x))*(y<0.0f?-1.0f:1.0f);
    }
    return impostor_normalize(v);
}
inline impostor_vec3 impostor_view_direction(unsigned layer,unsigned axis) {
    if(axis<2U || axis>16U || layer>=axis*axis)return {};
    // Texel centers avoid duplicate directions at the folded boundary.
    return impostor_oct_decode(2.0f*(float(layer%axis)+0.5f)/axis-1.0f,
                               2.0f*(float(layer/axis)+0.5f)/axis-1.0f);
}
inline unsigned impostor_nearest_view(impostor_vec3 direction,unsigned axis) {
    if(axis<2U || axis>16U)return 0;
    direction=impostor_normalize(direction);
    float best=-2.0f;unsigned result=0;
    for(unsigned i=0;i<axis*axis;++i) {
        float const score=impostor_dot(direction,impostor_view_direction(i,axis));
        if(score>best){best=score;result=i;}
    }
    return result;
}
inline unsigned impostor_view_resolution(float diameter,int density,int maximum) {
    if(!std::isfinite(diameter) || diameter<=0.0f || density<1 || maximum<16)return 0;
    unsigned cap=16U;
    while(cap<=unsigned(maximum)/2U && cap<512U)cap*=2U;
    unsigned size=16U;
    double const ideal=double(diameter)*density;
    while(size<cap && double(size)<ideal)size*=2U;
    return size;
}
struct impostor_capture_view {
    gpu_3do_matrix34 matrix{};
    float span=0.0f,far_plane=0.0f;
    // Conservative occupied rectangle in normalized texture coordinates.
    std::array<float,4> uv_bounds{};
    bool valid=false;
};
inline impostor_capture_view make_impostor_capture_view(impostor_vec3 const &lo,
    impostor_vec3 const &hi,unsigned layer,unsigned axis,unsigned side) {
    impostor_capture_view v{};
    if(side<16U || axis<2U || axis>16U || layer>=axis*axis)return v;
    impostor_vec3 center{},half{};
    for(unsigned k=0;k<3;++k) {
        if(!std::isfinite(lo[k]) || !std::isfinite(hi[k]) || hi[k]<lo[k])return v;
        center[k]=lo[k]*0.5f+hi[k]*0.5f;
        half[k]=(hi[k]-lo[k])*0.5f;
    }
    float const radius=std::sqrt(impostor_dot(half,half));
    if(!(radius>0.0f) || !std::isfinite(radius))return v;
    auto direction=impostor_view_direction(layer,axis);
    impostor_vec3 forward{{-direction[0],-direction[1],-direction[2]}};
    impostor_vec3 ref=std::fabs(forward[2])>0.98f
        ?impostor_vec3{{0,1,0}}:impostor_vec3{{0,0,1}};
    auto right=impostor_normalize(impostor_cross(forward,ref));
    auto up=impostor_cross(right,forward);
    float const distance=2.0f*radius+0.1f;
    v.far_plane=distance+radius+0.1f;
    v.span=2.0f*radius*float(side)/float(side-4U); // two-pixel border
    for(unsigned k=0;k<3;++k) {
        v.matrix[3*k]=right[k];v.matrix[3*k+1]=forward[k];v.matrix[3*k+2]=up[k];
    }
    v.matrix[9]=-impostor_dot(right,center);
    v.matrix[10]=distance-impostor_dot(forward,center);
    v.matrix[11]=-impostor_dot(up,center);
    float x=0.0f,y=0.0f;
    for(unsigned k=0;k<3;++k) {
        x+=std::fabs(right[k])*half[k];y+=std::fabs(up[k])*half[k];
    }
    float const pad=1.0f/side;
    v.uv_bounds={{(std::max)(0.0f,0.5f-x/v.span-pad),
                   (std::max)(0.0f,0.5f-y/v.span-pad),
                   (std::min)(1.0f,0.5f+x/v.span+pad),
                   (std::min)(1.0f,0.5f+y/v.span+pad)}};
    v.valid=gpu_3do_matrix_finite(v.matrix) && std::isfinite(v.span) &&
        std::isfinite(v.far_plane);
    return v;
}
// Inverse affine camera position. Relative determinant rejects singular or
// nearly collinear bases without rejecting ordinary scale or shear.
inline bool impostor_local_eye(gpu_3do_matrix34 const &m,impostor_vec3 &eye) {
    if(!gpu_3do_matrix_finite(m))return false;
    impostor_vec3 r{{m[0],m[1],m[2]}},f{{m[3],m[4],m[5]}},u{{m[6],m[7],m[8]}};
    impostor_vec3 t{{-m[9],-m[10],-m[11]}};
    if(gpu_3do_orthonormal_basis(m,0.00001f)) {
        eye={{impostor_dot(r,t),impostor_dot(f,t),impostor_dot(u,t)}};
    } else {
        auto cr=impostor_cross(f,u),cf=impostor_cross(u,r),cu=impostor_cross(r,f);
        float const det=impostor_dot(r,cr);
        double const scale=std::sqrt(double(impostor_dot(r,r))*impostor_dot(f,f)*impostor_dot(u,u));
        if(!std::isfinite(scale) || !(scale>0.0) ||
           !std::isfinite(det) || std::fabs(double(det))<=scale*1e-6)return false;
        eye={{impostor_dot(cr,t)/det,impostor_dot(cf,t)/det,impostor_dot(cu,t)/det}};
    }
    return std::isfinite(eye[0]) && std::isfinite(eye[1]) && std::isfinite(eye[2]);
}
// Local eye-facing plane transformed by the full affine node matrix.
// Nonuniform scale/shear intentionally preserve the transformed silhouette
// rather than forcing a perpendicular screen-facing plane.
struct impostor_billboard {
    impostor_vec3 center{},right{},up{};
    unsigned layer=0;
    std::array<float,4> uv_bounds{};
    bool valid=false;
};
inline impostor_billboard make_impostor_billboard(
    gpu_3do_matrix34 const &modelview,impostor_vec3 const &lo,
    impostor_vec3 const &hi,unsigned axis,unsigned side) {
    impostor_billboard b{};
    impostor_vec3 center{},eye{};
    if(!impostor_local_eye(modelview,eye))return b;
    for(unsigned k=0;k<3;++k) {
        if(!std::isfinite(lo[k]) || !std::isfinite(hi[k]) || hi[k]<lo[k])return b;
        center[k]=0.5f*lo[k]+0.5f*hi[k];
        eye[k]-=center[k];
    }
    auto d=impostor_normalize(eye);
    if(impostor_dot(d,d)<0.99f)return b;
    b.layer=impostor_nearest_view(d,axis);
    auto const v=make_impostor_capture_view(lo,hi,b.layer,axis,side);
    if(!v.valid || impostor_dot(eye,eye)<=v.span*v.span*0.25f)return b;
    impostor_vec3 right{{v.matrix[0],v.matrix[3],v.matrix[6]}};
    float const projection=impostor_dot(right,d);
    for(unsigned k=0;k<3;++k)right[k]-=projection*d[k];
    right=impostor_normalize(right);
    if(impostor_dot(right,right)<0.99f)return b;
    auto const up=impostor_cross(d,right);
    b.center=gpu_3do_native_transform_point(modelview,center);
    for(unsigned k=0;k<3;++k) {
        b.right[k]=v.span*(modelview[k]*right[0]+modelview[k+3]*right[1]+modelview[k+6]*right[2]);
        b.up[k]=v.span*(modelview[k]*up[0]+modelview[k+3]*up[1]+modelview[k+6]*up[2]);
    }
    b.uv_bounds=v.uv_bounds;
    float const extent=0.5f*(std::fabs(b.right[1])+std::fabs(b.up[1]));
    b.valid=std::isfinite(extent) && std::isfinite(b.center[0]) &&
        std::isfinite(b.center[1]) && std::isfinite(b.center[2]) &&
        b.center[1]-extent>0.01f;
    return b;
}
// Conservative screen diameter from all eight transformed AABB corners.
inline float impostor_projected_diameter(gpu_3do_matrix34 const &mv,
    impostor_vec3 const &lo,impostor_vec3 const &hi,float pixels_per_tangent) {
    float minx=0,maxx=0,minz=0,maxz=0;
    for(unsigned k=0;k<8U;++k) {
        auto p=gpu_3do_native_transform_point(mv,{{k&1U?hi[0]:lo[0],
            k&2U?hi[1]:lo[1],k&4U?hi[2]:lo[2]}});
        if(!std::isfinite(p[0]) || !std::isfinite(p[1]) ||
           !std::isfinite(p[2]) || p[1]<=0.01f)return -1.0f;
        float x=p[0]/p[1],z=p[2]/p[1];
        if(k==0){minx=maxx=x;minz=maxz=z;}
        else {minx=(std::min)(minx,x);maxx=(std::max)(maxx,x);
              minz=(std::min)(minz,z);maxz=(std::max)(maxz,z);}
    }
    float px=(std::max)(maxx-minx,maxz-minz)*pixels_per_tangent;
    return std::isfinite(px)?px:-1.0f;
}
inline uint64_t impostor_rgba8_bytes(unsigned side,unsigned axis) {
    return uint64_t(side)*side*axis*axis*4U;
}
} // namespace jkgm
