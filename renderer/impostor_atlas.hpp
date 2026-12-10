#pragma once
// GL-independent octahedral impostor capture layout. View direction points
// from model center toward the capture eye; JK coordinates are R/F/U.
#include "gpu_3do_modelview.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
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
inline impostor_vec3 impostor_view_direction(unsigned layer,unsigned axis,bool upper=false) {
    if(axis<2U || axis>16U || layer>=axis*axis)return {};
    if(upper) {
        // Unfold only the upper octahedron. Rotating the diamond into a
        // square lets every edge represent the horizon, including corners.
        // Grid endpoints deliberately sample the horizon exactly.
        float const u=2.0f*float(layer%axis)/float(axis-1U)-1.0f;
        float const v=2.0f*float(layer/axis)/float(axis-1U)-1.0f;
        return impostor_normalize({{0.5f*(u+v),0.5f*(u-v),
            1.0f-(std::max)(std::fabs(u),std::fabs(v))}});
    }
    // Texel centers avoid duplicate directions at the folded boundary.
    return impostor_oct_decode(2.0f*(float(layer%axis)+0.5f)/axis-1.0f,
                               2.0f*(float(layer/axis)+0.5f)/axis-1.0f);
}
// Direction grids are immutable and shared across every atlas of an axis size.
inline std::array<impostor_vec3,256> const &impostor_direction_grid(unsigned axis,bool upper=false) {
    static const auto grids=[] {
        std::array<std::array<std::array<impostor_vec3,256>,17>,2> result{};
        for(unsigned m=0;m<2;++m)
            for(unsigned a=2;a<=16;++a)
                for(unsigned n=0;n<a*a;++n)
                    result[m][a][n]=impostor_view_direction(n,a,m!=0);
        return result;
    }();
    return grids[upper?1U:0U][axis<=16U?axis:0U];
}
inline unsigned impostor_nearest_view(impostor_vec3 direction,unsigned axis,bool upper=false) {
    if(axis<2U || axis>16U)return 0;
    // Normalization is unnecessary for the argmax of dot products.
    bool const horizon_only=upper && direction[2]<=0.0f;
    if(upper)direction[2]=(std::max)(0.0f,direction[2]);
    auto const &grid=impostor_direction_grid(axis,upper);
    float best=-std::numeric_limits<float>::infinity();unsigned result=0;
    for(unsigned i=0;i<axis*axis;++i) {
        if(horizon_only && grid[i][2]>0.0f)continue;
        float const score=impostor_dot(direction,grid[i]);
        if(score>best){best=score;result=i;}
    }
    return result;
}
// The texel-centered octahedral grid has reflected seams. The virtual
// one-texel border mirrors both coordinates across each folded edge.
inline unsigned impostor_wrapped_layer(int x,int y,unsigned axis) {
    int const n=int(axis);
    if(x<0){x=-1-x;y=n-1-y;}
    else if(x>=n){x=2*n-1-x;y=n-1-y;}
    if(y<0){y=-1-y;x=n-1-x;}
    else if(y>=n){y=2*n-1-y;x=n-1-x;}
    return unsigned(y*n+x);
}
struct impostor_view_blend {
    std::array<unsigned,3> layers{};
    impostor_vec3 weights{{1,0,0}};
};
inline impostor_view_blend impostor_interpolated_views(impostor_vec3 direction,unsigned axis,bool upper=false,
                                                        float weight_cutoff=0.0f,bool fold_aware=false) {
    impostor_view_blend out{};
    if(axis<2U || axis>16U)return out;
    if(upper)direction[2]=(std::max)(0.0f,direction[2]);
    float const l1=std::fabs(direction[0])+std::fabs(direction[1])+std::fabs(direction[2]);
    if(!(l1>0.0f) || !std::isfinite(l1))return out;
    float x=direction[0]/l1,y=direction[1]/l1;
    if(direction[2]<0.0f) {
        float const ox=x;
        x=(1.0f-std::fabs(y))*(ox<0.0f?-1.0f:1.0f);
        y=(1.0f-std::fabs(ox))*(y<0.0f?-1.0f:1.0f);
    }
    if(upper) {
        float const u=x+y,v=x-y;
        float const end=float(axis-1U);
        x=(std::max)(0.0f,(std::min)(end,(u*0.5f+0.5f)*end));
        y=(std::max)(0.0f,(std::min)(end,(v*0.5f+0.5f)*end));
    } else {
        x=(x*0.5f+0.5f)*float(axis)-0.5f;
        y=(y*0.5f+0.5f)*float(axis)-0.5f;
    }
    int const ix=upper?(std::min)(int(axis)-2,int(std::floor(x))):int(std::floor(x));
    int const iy=upper?(std::min)(int(axis)-2,int(std::floor(y))):int(std::floor(y));
    auto layer=[&](int a,int b) {
        return upper?unsigned(b)*axis+unsigned(a):impostor_wrapped_layer(a,b,axis);
    };
    float const fx=x-float(ix),fy=y-float(iy);
    // The same diagonal orientation in all cells is preserved under the
    // reflected seam mapping. In particular, all four virtual corner cells
    // meet at the same pair of layers at the south pole.
    // Upper-octahedron cells crossing u=-v must follow that crease.
    // The even-grid center crosses both creases; retain its legacy diagonal.
    if(fold_aware && upper && ix+iy==int(axis)-2 && ix!=iy) {
        if(fx+fy<=1.0f) {
            out.layers={{layer(ix,iy),layer(ix+1,iy),layer(ix,iy+1)}};
            out.weights={{1.0f-fx-fy,fx,fy}};
        } else {
            out.layers={{layer(ix+1,iy),layer(ix+1,iy+1),layer(ix,iy+1)}};
            out.weights={{1.0f-fy,fx+fy-1.0f,1.0f-fx}};
        }
    } else if(fx>=fy) {
        out.layers={{layer(ix,iy),
                     layer(ix+1,iy),
                     layer(ix+1,iy+1)}};
        out.weights={{1.0f-fx,fx-fy,fy}};
    } else {
        out.layers={{layer(ix,iy),
                     layer(ix+1,iy+1),
                     layer(ix,iy+1)}};
        out.weights={{1.0f-fy,fx,fy-fx}};
    }
    // Merge duplicate wrapped layers and put the largest contribution
    // first. Degenerate weights don't need extra texture reads.
    for(unsigned a=0;a<3;++a)
        for(unsigned b=a+1;b<3;++b)
            if(out.layers[a]==out.layers[b]) {
                out.weights[a]+=out.weights[b];out.weights[b]=0.0f;
            }
    // Apply the continuous cutoff AFTER merging duplicate seam layers.
    // A zero cutoff preserves the original weights bit for bit.
    if(weight_cutoff>0.0f) {
        float const cutoff=(std::min)(weight_cutoff,0.2f);
        float total=0.0f;
        for(float &w:out.weights){w=(std::max)(0.0f,w-cutoff);total+=w;}
        if(total>0.0f)for(float &w:out.weights)w/=total;
    }
    for(unsigned a=0;a<3;++a)
        for(unsigned b=a+1;b<3;++b)
            if(out.weights[b]>out.weights[a]) {
                std::swap(out.weights[a],out.weights[b]);
                std::swap(out.layers[a],out.layers[b]);
            }
    return out;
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
    float span=0.0f,far_plane=0.0f,center_distance=0.0f;
    // Conservative occupied rectangle in normalized texture coordinates.
    std::array<float,4> uv_bounds{};
    bool valid=false;
};
inline float impostor_capture_sort_depth(gpu_3do_matrix34 const &m,
    std::array<float,3> const &centroid) {
    // Native view-space Y is forward. The centroid is already root-local
    // for merged whole-model geometry.
    return centroid[0]*m[1]+centroid[1]*m[4]+centroid[2]*m[7]+m[10];
}
inline impostor_capture_view make_impostor_capture_view(impostor_vec3 const &lo,
    impostor_vec3 const &hi,unsigned layer,unsigned axis,unsigned side,bool upper=false) {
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
    auto direction=impostor_view_direction(layer,axis,upper);
    impostor_vec3 forward{{-direction[0],-direction[1],-direction[2]}};
    impostor_vec3 ref=std::fabs(forward[2])>0.98f
        ?impostor_vec3{{0,1,0}}:impostor_vec3{{0,0,1}};
    auto right=impostor_normalize(impostor_cross(forward,ref));
    auto up=impostor_cross(right,forward);
    float const distance=2.0f*radius+0.1f;
    v.far_plane=distance+radius+0.1f;
    v.center_distance=distance;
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
// General affine inverse for transforming a captured hierarchy into its
// model root's local coordinates. Negative determinant is valid.
inline bool impostor_affine_inverse(gpu_3do_matrix34 const &m,gpu_3do_matrix34 &out) {
    if(!gpu_3do_matrix_finite(m))return false;
    impostor_vec3 r{{m[0],m[1],m[2]}},f{{m[3],m[4],m[5]}},u{{m[6],m[7],m[8]}};
    auto a=impostor_cross(f,u),b=impostor_cross(u,r),c=impostor_cross(r,f);
    float const det=impostor_dot(r,a);
    double const scale=std::sqrt(double(impostor_dot(r,r))*impostor_dot(f,f)*impostor_dot(u,u));
    if(!std::isfinite(det) || !std::isfinite(scale) || !(scale>0.0) ||
       std::fabs(double(det))<=scale*1e-6)return false;
    for(unsigned k=0;k<3;++k) {
        out[k*3]=a[k]/det;out[k*3+1]=b[k]/det;out[k*3+2]=c[k]/det;
    }
    impostor_vec3 tr{{-m[9],-m[10],-m[11]}};
    out[9]=impostor_dot(a,tr)/det;out[10]=impostor_dot(b,tr)/det;
    out[11]=impostor_dot(c,tr)/det;
    return gpu_3do_matrix_finite(out);
}
// Local eye-facing plane transformed by the full affine node matrix.
// Nonuniform scale/shear intentionally preserve the transformed silhouette
// rather than forcing a perpendicular screen-facing plane.
// RGB8 encoded as an exact numeric float (all 24-bit integers fit).
// Neutral tint is zero. The vertex shader reconstructs the JK light scale.
inline float impostor_pack_sector_tint(impostor_vec3 const &tint) {
    uint32_t packed=0U;
    for(unsigned i=0;i<3;++i) {
        if(!std::isfinite(tint[i]))return 0.0f;
        uint32_t const code=uint32_t(std::round(std::clamp(tint[i],0.0f,1.0f)*255.0f));
        packed|=code<<(8U*i);
    }
    return float(packed);
}
struct impostor_billboard {
    impostor_vec3 center{},right{},up{};
    std::array<impostor_vec3,3> normal_basis{};
    impostor_vec3 light_cmp{{1,1,1}};
    float light_ambient=1.0f,light_mode=3.0f;
    // Screen-door handoff coverage. Packed into the fractional light-mode
    // float, preserving the existing 16-attribute instancing layout.
    float transition=1.0f;
    unsigned layer=0;
    impostor_view_blend blend{};
    std::array<std::array<float,4>,3> uv_transforms{{
        {{1,0,0,1}},{{1,0,0,1}},{{1,0,0,1}}}};
    // UV correction = signed front depth / capture span * shift.
    std::array<float,4> depth_shift01{},depth_shift2{};
    // Per-view ray depth: front/denom - dr*q.x - du*q.y.
    // q is the current billboard coordinate relative to its center.
    // Ray 0.w stores eye ratio, ray 2.w stores packed owning-sector tint.
    std::array<std::array<float,4>,3> depth_ray{};
    std::array<float,4> uv_bounds{};
    bool valid=false;
};
// Geometry-only preparation cache. Live lighting, fade, raster bias and
// size-limit policy belong to the caller, never to this record.
struct impostor_preparation_key {
    uint64_t epoch=0,owner=0,source=0,generation=0;
    gpu_3do_matrix34 modelview{};
    unsigned flags=0;
    float weight_cutoff=0.0f,bounds_padding=0.0f;
    bool operator==(impostor_preparation_key const &other) const {
        return epoch==other.epoch && owner==other.owner && source==other.source &&
            generation==other.generation && flags==other.flags &&
            weight_cutoff==other.weight_cutoff && bounds_padding==other.bounds_padding && modelview==other.modelview;
    }
};
struct impostor_preparation_entry {
    impostor_preparation_key key{};
    impostor_billboard billboard{};
    float pixels_per_tangent=0.0f,diameter=0.0f;
    bool diameter_ready=false,billboard_ready=false;
    void select(impostor_preparation_key const &next) {
        if(!(key==next)) {
            key=next;
            diameter_ready=billboard_ready=false;
        }
    }
};
inline impostor_billboard make_impostor_billboard(
    gpu_3do_matrix34 const &modelview,impostor_vec3 const &lo,
    impostor_vec3 const &hi,unsigned axis,unsigned side,bool interpolate=false,
    impostor_capture_view const *cached_views=nullptr,bool depth_parallax=false,
    bool upper=false,bool depth_weighting=false,bool fragment_depth=false,
    bool perspective_correction=false,float weight_cutoff=0.0f,
    bool fold_aware=false,bool projected_aabb=false,float bounds_padding=0.0f) {
    perspective_correction=perspective_correction && depth_parallax;
    depth_weighting=depth_weighting && interpolate;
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
    // Upper-only atlases deliberately sacrifice underside accuracy:
    // clamp capture selection to the horizon at every negative elevation,
    // retaining the actual eye-facing plane and normal safety checks.
    b.layer=impostor_nearest_view(d,axis,upper);
    auto const v=cached_views?cached_views[b.layer]:
        make_impostor_capture_view(lo,hi,b.layer,axis,side,upper);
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
    b.blend.layers={{b.layer,b.layer,b.layer}};
    // Reproject the selected capture even in nearest-view mode if a
    // depth feature needs its actual ray. No second view is sampled.
    if(interpolate || depth_parallax || fragment_depth) {
        auto blend=interpolate?impostor_interpolated_views(d,axis,upper,weight_cutoff,fold_aware):b.blend;
        std::array<std::array<float,4>,3> transforms{};
        std::array<float,4> bounds{{1,1,0,0}};
        impostor_view_blend usable{};
        usable.weights={{0,0,0}};
        unsigned count=0;
        float total_weight=0.0f;
        std::array<float,4> shift01{},shift2{};
        std::array<std::array<float,4>,3> depth_ray{};
        for(unsigned source=0;source<3;++source) {
            if(blend.weights[source]<=0.0f)continue;
            auto const capture=cached_views?cached_views[blend.layers[source]]:
                make_impostor_capture_view(lo,hi,blend.layers[source],axis,side,upper);
            impostor_vec3 const normal{{-capture.matrix[1],
                                        -capture.matrix[4],
                                        -capture.matrix[7]}};
            float const denom=impostor_dot(normal,d);
            // A grazing/opposite neighbor must not disable correction for
            // the entire billboard. Fade its contribution before reaching
            // the unsafe denominator, then compact the surviving views.
            if(!capture.valid || !(denom>0.1f))continue;
            float const fade=std::clamp((denom-0.1f)*10.0f,0.0f,1.0f);
            float const weight=blend.weights[source]*fade;
            if(!(weight>0.0f))continue;
            unsigned const k=count++;
            usable.layers[k]=blend.layers[source];
            usable.weights[k]=weight;
            total_weight+=weight;
            impostor_vec3 cr{{capture.matrix[0],capture.matrix[3],capture.matrix[6]}};
            impostor_vec3 cu{{capture.matrix[2],capture.matrix[5],capture.matrix[8]}};
            // Project rays parallel to the local eye direction onto the
            // source capture plane. No depth atlas is required.
            float const dr=impostor_dot(normal,right)/denom;
            float const du=impostor_dot(normal,up)/denom;
            float const rdot=impostor_dot(cr,d),udot=impostor_dot(cu,d);
            transforms[k]={{impostor_dot(cr,right)-rdot*dr,
                            impostor_dot(cr,up)-rdot*du,
                            impostor_dot(cu,right)-udot*dr,
                            impostor_dot(cu,up)-udot*du}};
            if(depth_parallax || depth_weighting || fragment_depth || perspective_correction)
                depth_ray[k]={{dr,du,1.0f/denom,0.0f}};
            if(depth_parallax) {
                auto &shift=k<2U?shift01:shift2;
                unsigned const offset=k<2U?2U*k:0U;
                shift[offset]=rdot/denom;
                shift[offset+1U]=udot/denom;
                shift2[2]=perspective_correction?2.0f:1.0f;
            }
            // Union of the three projected padded capture rectangles.
            // Each source lies on its own plane; project onto the current
            // view plane and form a conservative tight quad.
            float const rr=impostor_dot(cr,right),ur=impostor_dot(cu,right);
            float const ru=impostor_dot(cr,up),uu=impostor_dot(cu,up);
            for(unsigned corner=0;corner<4;++corner) {
                float const x=capture.uv_bounds[(corner&1U)?2:0]-0.5f;
                float const y=capture.uv_bounds[(corner&2U)?3:1]-0.5f;
                float const u=0.5f+x*rr+y*ur;
                float const w=0.5f+x*ru+y*uu;
                bounds[0]=(std::min)(bounds[0],u);bounds[1]=(std::min)(bounds[1],w);
                bounds[2]=(std::max)(bounds[2],u);bounds[3]=(std::max)(bounds[3],w);
            }
        }
        // Never silently draw an uncorrected capture when correction
        // was requested. In particular an upper-only atlas has no usable
        // view when the eye is almost directly underneath the model.
        if(!(total_weight>0.0f))return {};
        // Preserve the original exact weights and unused slots on the
        // common path; normalize only when a contribution actually changed.
        bool const unchanged=usable.weights==blend.weights;
        if(unchanged)usable=blend;
        else {
            for(unsigned k=0;k<count;++k)usable.weights[k]/=total_weight;
            for(unsigned k=count;k<3;++k)usable.layers[k]=usable.layers[0];
        }
        {
            b.blend=usable;b.uv_transforms=transforms;b.uv_bounds=bounds;
            if(depth_parallax || depth_weighting || fragment_depth || perspective_correction) {
                b.depth_ray=depth_ray;
                b.depth_shift2[3]=depth_weighting?1.0f:0.0f;
                // Spare slot: capture span / local eye distance. Converts
                // local ray offsets into perspective view-depth ratios.
                if(fragment_depth || perspective_correction)
                    b.depth_ray[0][3]=v.span/std::sqrt(impostor_dot(eye,eye));
            }
            if(depth_parallax) {
                b.depth_shift01=shift01;b.depth_shift2=shift2;
                b.depth_shift2[3]=depth_weighting?1.0f:0.0f;
                // Project the full local AABB, not just the capture planes.
                float x=0.0f,y=0.0f,front=0.0f;
                for(unsigned k=0;k<3U;++k) {
                    float const half=0.5f*(hi[k]-lo[k]);
                    x+=std::fabs(right[k])*half;
                    y+=std::fabs(up[k])*half;
                    if(perspective_correction)front+=std::fabs(d[k])*half;
                }
                if(projected_aabb) {
                    // Exact projection of the eight corners onto the same
                    // local billboard plane. Never rescale reconstruction UVs.
                    float const pad=bounds_padding/float(side);
                    std::array<float,4> tight{{1e20f,1e20f,-1e20f,-1e20f}};
                    float const distance=std::sqrt(impostor_dot(eye,eye));
                    for(unsigned q=0;q<8;++q) {
                        impostor_vec3 p{};
                        for(unsigned k=0;k<3;++k)p[k]=((q&(1U<<k))?hi[k]:lo[k])-center[k];
                        float const denom=perspective_correction?1.0f-impostor_dot(p,d)/distance:1.0f;
                        if(!(denom>0.1f))return {};
                        float const u=0.5f+impostor_dot(p,right)/(v.span*denom);
                        float const w=0.5f+impostor_dot(p,up)/(v.span*denom);
                        tight[0]=(std::min)(tight[0],u);tight[1]=(std::min)(tight[1],w);
                        tight[2]=(std::max)(tight[2],u);tight[3]=(std::max)(tight[3],w);
                    }
                    b.uv_bounds={{tight[0]-pad,tight[1]-pad,tight[2]+pad,tight[3]+pad}};
                } else {
                float scale=1.0f;
                if(perspective_correction) {
                    // Every AABB point projects to Q/(1-depth/eye_distance).
                    // Reject unsafe near-eye cases instead of enormous quads.
                    float const denom=1.0f-front*b.depth_ray[0][3]/v.span;
                    if(!(denom>0.1f))return {};
                    scale=1.0f/denom;
                }
                float const pad=1.0f/side;
                b.uv_bounds={{0.5f-x/v.span*scale-pad,0.5f-y/v.span*scale-pad,
                              0.5f+x/v.span*scale+pad,0.5f+y/v.span*scale+pad}};
                }
            }
        }
    }
    float const extent=(std::max)(std::fabs(b.uv_bounds[0]-0.5f),
                                  std::fabs(b.uv_bounds[2]-0.5f))*std::fabs(b.right[1])+
                       (std::max)(std::fabs(b.uv_bounds[1]-0.5f),
                                  std::fabs(b.uv_bounds[3]-0.5f))*std::fabs(b.up[1]);
    b.valid=std::isfinite(extent) && std::isfinite(b.center[0]) &&
        std::isfinite(b.center[1]) && std::isfinite(b.center[2]) &&
        b.center[1]-extent>0.01f;
    return b;
}
// Uniformly scale the billboard along its camera rays: preserve NDC XY,
// perspective-correct UVs and reconstruction parameters. Center depth moves
// by a fraction of the transformed AABB's forward half extent. Hardware and
// G-buffer depths agree without shader changes.
inline void impostor_bias_raster_depth(impostor_billboard &b,
    gpu_3do_matrix34 const &modelview,impostor_vec3 const &lo,
    impostor_vec3 const &hi,float bias) {
    if(!b.valid || bias==0.0f || !std::isfinite(bias) || !(b.center[1]>0.0f))return;
    float half=0.0f;
    for(unsigned k=0;k<3;++k)half+=0.5f*(hi[k]-lo[k])*std::fabs(modelview[3*k+1]);
    float const scale=1.0f+std::clamp(bias,-1.0f,1.0f)*half/b.center[1];
    if(!std::isfinite(scale) || !(scale>0.0f))return;
    // A forward bias must not move any part of the quad through the eye.
    // Keep the original valid billboard if the biased depth is unsafe.
    if(scale<1.0f) {
        float const extent=(std::max)(std::fabs(b.uv_bounds[0]-0.5f),
                                      std::fabs(b.uv_bounds[2]-0.5f))*std::fabs(b.right[1])+
                           (std::max)(std::fabs(b.uv_bounds[1]-0.5f),
                                      std::fabs(b.uv_bounds[3]-0.5f))*std::fabs(b.up[1]);
        if(!((b.center[1]-extent)*scale>0.01f))return;
    }
    for(unsigned k=0;k<3;++k) {
        b.center[k]*=scale;b.right[k]*=scale;b.up[k]*=scale;
    }
}
// One tightly packed record shared by the CPU upload and instanced vertex
// attributes. Use vec4 slots to keep the eventual SSBO layout compatible.
using impostor_instance_record=std::array<std::array<float,4>,16>;
static_assert(sizeof(impostor_instance_record)==16U*16U,"impostor instance ABI");
inline impostor_instance_record impostor_instance_data(impostor_billboard const &b) {
    return {{
        {{b.center[0],b.center[1],b.center[2],b.normal_basis[2][0]}},
        {{b.right[0],b.right[1],b.right[2],b.normal_basis[2][1]}},
        {{b.up[0],b.up[1],b.up[2],b.normal_basis[2][2]}},
        b.uv_bounds,
        {{float(b.blend.layers[0]),float(b.blend.layers[1]),float(b.blend.layers[2]),b.light_cmp[0]}},
        {{b.blend.weights[0],b.blend.weights[1],b.blend.weights[2],b.light_cmp[1]}},
        b.uv_transforms[0],b.uv_transforms[1],b.uv_transforms[2],
        b.depth_shift01,b.depth_shift2,
        b.depth_ray[0],{{b.depth_ray[1][0],b.depth_ray[1][1],b.depth_ray[1][2],b.light_cmp[2]}},b.depth_ray[2],
        {{b.normal_basis[0][0],b.normal_basis[0][1],b.normal_basis[0][2],b.light_ambient}},
        {{b.normal_basis[1][0],b.normal_basis[1][1],b.normal_basis[1][2],
          std::floor(b.light_mode)+0.25f*std::clamp(b.transition,0.0f,1.0f)}}
    }};
}
// Equal-rate forward/reverse screen-door handoff; zero duration preserves
// the original immediate model replacement. Wall time is measured once per
// rendered frame, never once for each hierarchy node.
// Hysteresis must depend on the latched target, not the current fade
// fraction. During 2D->3D, a nonzero remaining impostor fraction must NOT
// switch the threshold back to 110%, or the fade oscillates around 110%.
inline float impostor_transition_size_limit(bool wanted) {
    return wanted?1.10f:0.90f;
}
// Atlas resolution deliberately does not participate in this policy.
inline bool impostor_screen_size_accepts(float projected_px,float threshold,float multiplier=1.0f,double bias=1.0) {
    return std::isfinite(projected_px) && projected_px>=0.0f &&
           std::isfinite(threshold) && threshold>0.0f &&
           std::isfinite(multiplier) && multiplier>0.0f &&
           std::isfinite(bias) && bias>0.0 &&
           double(projected_px)<=double(threshold*multiplier)*bias;
}
// Choose a new LOD atlas only after it is ready; otherwise keep the
// previous impostor instead of replaying a transition for the same Thing.
enum class impostor_atlas_handoff { next, previous, native };
inline impostor_atlas_handoff impostor_choose_atlas_handoff(
    bool next_ready,bool previous_ready) {
    return next_ready?impostor_atlas_handoff::next:
           previous_ready?impostor_atlas_handoff::previous:
                          impostor_atlas_handoff::native;
}
inline float impostor_advance_transition(float current,bool wanted,
                                        float seconds,float duration) {
    if(!(duration>0.0f) || !std::isfinite(duration))return wanted?1.0f:0.0f;
    float const delta=std::clamp(seconds,0.0f,1.0f)/duration;
    return std::clamp(current+(wanted?delta:-delta),0.0f,1.0f);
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
inline uint64_t impostor_atlas_bytes(unsigned side,unsigned axis,bool depth,bool surface=false,bool emission=false,
                                     bool compact_color=false,bool compact_surface=false) {
    return uint64_t(side)*side*axis*axis*((compact_color?2U:4U)+(depth?1U:0U)+
        (surface?(compact_surface?3U:4U):0U)+(emission?4U:0U));
}
} // namespace jkgm
