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
inline unsigned impostor_view_count(unsigned axis,bool six_view=false) {
    return six_view?6U:axis*axis;
}
inline impostor_vec3 impostor_view_direction(unsigned layer,unsigned axis,bool upper=false,bool six_view=false) {
    if(axis<2U || axis>16U || layer>=impostor_view_count(axis,six_view))return {};
    if(six_view) {
        impostor_vec3 dir{};
        dir[layer/2U]=(layer&1U)?-1.0f:1.0f;
        return dir;
    }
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
inline unsigned impostor_nearest_view(impostor_vec3 direction,unsigned axis,bool upper=false,bool six_view=false) {
    if(axis<2U || axis>16U)return 0;
    if(six_view) {
        unsigned best=0;
        for(unsigned k=1;k<3;++k)if(std::fabs(direction[k])>std::fabs(direction[best]))best=k;
        return best*2U+(direction[best]<0.0f?1U:0U);
    }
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
inline impostor_view_blend impostor_interpolated_views(impostor_vec3 direction,unsigned axis,bool upper=false,bool six_view=false) {
    impostor_view_blend out{};
    if(axis<2U || axis>16U)return out;
    if(six_view) {
        float const total=std::fabs(direction[0])+std::fabs(direction[1])+std::fabs(direction[2]);
        if(!(total>0.0f) || !std::isfinite(total))return out;
        for(unsigned k=0;k<3;++k) {
            out.layers[k]=2U*k+(direction[k]<0.0f?1U:0U);
            out.weights[k]=std::fabs(direction[k])/total;
        }
        for(unsigned i=0;i<3;++i)for(unsigned j=i+1;j<3;++j)
            if(out.weights[j]>out.weights[i]) {
                std::swap(out.weights[j],out.weights[i]);
                std::swap(out.layers[j],out.layers[i]);
            }
        return out;
    }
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
    if(fx>=fy) {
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
inline impostor_capture_view make_impostor_capture_view(impostor_vec3 const &lo,
    impostor_vec3 const &hi,unsigned layer,unsigned axis,unsigned side,bool upper=false,bool six_view=false) {
    impostor_capture_view v{};
    if(side<16U || axis<2U || axis>16U || layer>=impostor_view_count(axis,six_view))return v;
    impostor_vec3 center{},half{};
    for(unsigned k=0;k<3;++k) {
        if(!std::isfinite(lo[k]) || !std::isfinite(hi[k]) || hi[k]<lo[k])return v;
        center[k]=lo[k]*0.5f+hi[k]*0.5f;
        half[k]=(hi[k]-lo[k])*0.5f;
    }
    float const radius=std::sqrt(impostor_dot(half,half));
    if(!(radius>0.0f) || !std::isfinite(radius))return v;
    auto direction=impostor_view_direction(layer,axis,upper,six_view);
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
// Each fallback view uses three vec4 texels in the optional GL 3.3
// texture-buffer stream. The existing 16 vertex attributes are untouched.
constexpr unsigned impostor_max_fallback_views=8U;
struct impostor_fallback_view {
    std::array<float,4> map{};
    // shift.xy, layer, enabled (1 if a valid candidate)
    std::array<float,4> shift_layer{};
    // dr, du, reciprocal capture-plane dot, reserved
    std::array<float,4> ray{};
};
using impostor_fallback_record=std::array<impostor_fallback_view,impostor_max_fallback_views>;
static_assert(sizeof(impostor_fallback_record)==impostor_max_fallback_views*3U*16U,
              "impostor fallback buffer ABI");
struct impostor_billboard {
    impostor_vec3 center{},right{},up{};
    std::array<impostor_vec3,3> normal_basis{};
    impostor_vec3 light_cmp{{1,1,1}};
    float light_ambient=1.0f,light_mode=3.0f;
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
    impostor_fallback_record fallback{};
    unsigned fallback_count=0;
    bool valid=false;
};
inline impostor_billboard make_impostor_billboard(
    gpu_3do_matrix34 const &modelview,impostor_vec3 const &lo,
    impostor_vec3 const &hi,unsigned axis,unsigned side,bool interpolate=false,
    impostor_capture_view const *cached_views=nullptr,bool depth_parallax=false,
    bool upper=false,bool depth_weighting=false,bool fragment_depth=false,
    bool perspective_correction=false,unsigned fallback_limit=0U,bool expanded_ray_views=false,
    bool six_view=false) {
    perspective_correction=perspective_correction && depth_parallax;
    fallback_limit=six_view?0U:(depth_parallax?(std::min)(fallback_limit,impostor_max_fallback_views):0U);
    depth_weighting=depth_weighting && interpolate;
    expanded_ray_views=!six_view && expanded_ray_views && depth_parallax;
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
    b.layer=impostor_nearest_view(d,axis,upper,six_view);
    auto const v=cached_views?cached_views[b.layer]:
        make_impostor_capture_view(lo,hi,b.layer,axis,side,upper,six_view);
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
        auto blend=(interpolate || six_view)?
            impostor_interpolated_views(d,axis,six_view?false:upper,six_view):b.blend;
        if(six_view) {
            // Near-grazing orthogonal captures are unstable under inverse
            // projection. Exclude them on the CPU, retaining at most three.
            impostor_view_blend kept{};kept.weights={{0,0,0}};
            unsigned count=0;float total=0.0f;
            for(unsigned k=0;k<3;++k)if(blend.weights[k]>=0.1f) {
                kept.layers[count]=blend.layers[k];
                kept.weights[count++]=blend.weights[k];total+=blend.weights[k];
            }
            if(total>0.0f){for(float &w:kept.weights)w/=total;blend=kept;}
            else blend=b.blend;
        }
        if(expanded_ray_views) {
            // A grazing primary should not disable reconstruction for every
            // other view. Compact usable primary layers, then renormalize.
            impostor_view_blend kept{};kept.weights={{0,0,0}};
            unsigned count=0;float sum=0.0f;
            auto const &grid=impostor_direction_grid(axis,upper);
            for(unsigned k=0;k<3;++k)if(blend.weights[k]>0.0f &&
                impostor_dot(d,grid[blend.layers[k]])>0.1f) {
                kept.layers[count]=blend.layers[k];kept.weights[count++]=blend.weights[k];
                sum+=blend.weights[k];
            }
            if(sum>0.0f) {for(float &w:kept.weights)w/=sum;blend=kept;}
            else blend=b.blend;
        }
        std::array<std::array<float,4>,3> transforms{};
        std::array<float,4> bounds{{1,1,0,0}};
        bool usable=true;
        std::array<float,4> shift01{},shift2{};
        std::array<std::array<float,4>,3> depth_ray{};
        for(unsigned k=0;k<3;++k) {
            if(blend.weights[k]<=0.0f)continue;
            auto const capture=cached_views?cached_views[blend.layers[k]]:
                make_impostor_capture_view(lo,hi,blend.layers[k],axis,side,upper,six_view);
            // Reprojection must use the exact direction of this capture.
            // In six-view mode the layers are cardinal axes, not entries
            // in the octahedral direction grid. Read the capture matrix
            // itself so both layouts remain consistent.
            impostor_vec3 const normal{{-capture.matrix[1],
                                        -capture.matrix[4],
                                        -capture.matrix[7]}};
            float const denom=impostor_dot(normal,d);
            // Very coarse atlases can contain grazing/opposite neighbors.
            // Keep the previous nearest-view behavior in that case.
            if(!capture.valid || denom<=0.1f){usable=false;break;}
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
        if(usable) {
            b.blend=blend;b.uv_transforms=transforms;b.uv_bounds=bounds;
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
    if(fallback_limit && b.depth_shift2[2]>0.0f) {
        // Additional captures are either hole recovery or competing ray hits.
        // Exclude active primary layers, not zero-weight triangle vertices.
        auto const &grid=impostor_direction_grid(axis,upper);
        auto search=d;
        if(upper)search[2]=(std::max)(search[2],0.0f);
        std::array<impostor_vec3,8> corner_eyes{};
        if(expanded_ray_views && perspective_correction)for(unsigned k=0;k<8;++k) {
            impostor_vec3 e=eye;
            for(unsigned a=0;a<3;++a)e[a]-=(k&(1U<<a)?0.5f:-0.5f)*(hi[a]-lo[a]);
            corner_eyes[k]=impostor_normalize(e);
        }
        std::array<unsigned,impostor_max_fallback_views> candidates{};
        std::array<float,impostor_max_fallback_views> scores{};
        scores.fill(-std::numeric_limits<float>::infinity());
        for(unsigned layer=0;layer<axis*axis;++layer) {
            bool primary=false;
            for(unsigned k=0;k<3;++k)
                if(b.blend.weights[k]>0.0f && b.blend.layers[k]==layer)primary=true;
            if(primary)continue;
            float score=impostor_dot(search,grid[layer]);
            if(impostor_dot(d,grid[layer])<=0.1f)continue;
            // Nearby objects subtend a cone of directions, not just the
            // center ray. Keep captures useful at either edge of the cone.
            if(expanded_ray_views && perspective_correction)
                for(auto const &e:corner_eyes)score=(std::max)(score,impostor_dot(e,grid[layer]));
            for(unsigned j=0;j<fallback_limit;++j) {
                if(score<=scores[j])continue;
                for(unsigned t=fallback_limit-1U;t>j;--t) {
                    scores[t]=scores[t-1U];candidates[t]=candidates[t-1U];
                }
                scores[j]=score;candidates[j]=layer;
                break;
            }
        }
        for(unsigned j=0;j<fallback_limit;++j) {
            if(!std::isfinite(scores[j]))break;
            unsigned const layer=candidates[j];
            auto const capture=cached_views?cached_views[layer]:
                make_impostor_capture_view(lo,hi,layer,axis,side,upper);
            auto const &normal=grid[layer];
            float const denom=impostor_dot(normal,d);
            if(!capture.valid || denom<=0.1f)continue;
            impostor_vec3 const cr{{capture.matrix[0],capture.matrix[3],capture.matrix[6]}};
            impostor_vec3 const cu{{capture.matrix[2],capture.matrix[5],capture.matrix[8]}};
            float const dr=impostor_dot(normal,right)/denom;
            float const du=impostor_dot(normal,up)/denom;
            float const rdot=impostor_dot(cr,d),udot=impostor_dot(cu,d);
            auto &f=b.fallback[b.fallback_count++];
            f.map={{impostor_dot(cr,right)-rdot*dr,
                    impostor_dot(cr,up)-rdot*du,
                    impostor_dot(cu,right)-udot*dr,
                    impostor_dot(cu,up)-udot*du}};
            f.shift_layer={{rdot/denom,udot/denom,float(layer),1.0f}};
            f.ray={{dr,du,1.0f/denom,0.0f}};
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
        {{b.normal_basis[1][0],b.normal_basis[1][1],b.normal_basis[1][2],b.light_mode}}
    }};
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
inline uint64_t impostor_rgba8_bytes(unsigned side,unsigned axis,bool six_view=false) {
    return uint64_t(side)*side*impostor_view_count(axis,six_view)*4U;
}
inline uint64_t impostor_atlas_bytes(unsigned side,unsigned axis,bool depth,bool surface=false,bool emission=false,
                                     bool compact_color=false,bool compact_surface=false,bool six_view=false) {
    return uint64_t(side)*side*impostor_view_count(axis,six_view)*((compact_color?2U:4U)+(depth?1U:0U)+
        (surface?(compact_surface?3U:4U):0U)+(emission?4U:0U));
}
} // namespace jkgm
