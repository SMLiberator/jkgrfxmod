#include "renderer/impostor_atlas.hpp"
#include <cassert>
#include <cmath>
using namespace jkgm;
int main() {
    // Six local-axis orthographic depth views share the atlas formats.
    assert(impostor_view_count(4,true)==6U);
    assert(impostor_view_count(4,false)==16U);
    for(unsigned i=0;i<6;++i) {
        auto d=impostor_view_direction(i,4,false,true);
        assert(impostor_dot(d,d)==1.0f);
        assert(impostor_nearest_view(d,4,false,true)==i);
        auto capture=make_impostor_capture_view({{-1,-1,-1}},{{1,1,1}},i,4,64,false,true);
        assert(capture.valid);
        auto blend=impostor_interpolated_views(d,4,false,true);
        assert(blend.layers[0]==i && blend.weights[0]==1.0f);
    }
    // Every cardinal capture must agree with the ray parameters that the
    // billboard sends to the fragment shader. The original six-view
    // implementation accidentally used OCTAHEDRAL normals for these layers:
    // it lost interpolation and generated extreme projection shear.
    std::array<impostor_capture_view,6> six_cached{};
    for(unsigned layer=0;layer<6;++layer) {
        six_cached[layer]=make_impostor_capture_view(
            {{-1,-1,-1}},{{1,1,1}},layer,4,128,false,true);
        auto const dir=impostor_view_direction(layer,4,false,true);
        for(unsigned k=0;k<3;++k)
            assert(std::fabs(-six_cached[layer].matrix[3*k+1]-dir[k])<0.00001f);
    }
    for(float tx:{-18.0f,-5.0f,0.0f,5.0f,18.0f})
    for(float tz:{-18.0f,-5.0f,0.0f,5.0f,18.0f}) {
        gpu_3do_matrix34 mv{{1,0,0,0,1,0,0,0,1,tx,12.0f,tz}};
        auto billboard=make_impostor_billboard(
            mv,{{-1,-1,-1}},{{1,1,1}},4,128,
            true,six_cached.data(),true,false,false,true,true,0,false,true);
        assert(billboard.valid && billboard.depth_shift2[2]==2.0f);
        impostor_vec3 eye{{-tx,-12.0f,-tz}};
        auto const d=impostor_normalize(eye);
        float total=0.0f;
        for(unsigned k=0;k<3;++k) {
            float const weight=billboard.blend.weights[k];
            if(weight<=0.0f)continue;
            unsigned const layer=billboard.blend.layers[k];
            assert(layer<6);
            auto const n=impostor_view_direction(layer,4,false,true);
            float const denom=impostor_dot(n,d);
            assert(denom>0.1f);
            assert(std::fabs(billboard.depth_ray[k][2]-1.0f/denom)<0.0001f);
            for(float f:billboard.uv_transforms[k])assert(std::isfinite(f));
            total+=weight;
        }
        assert(std::fabs(total-1.0f)<0.00001f);
    }
    // Perspective correction is a user-controlled option in six-view mode.
    // Changing the projection does not change the selected capture layers.
    // Optional validation/refinement are shader-side and reuse these
    // correct per-capture reprojection matrices.
    gpu_3do_matrix34 six_oblique{{1,0,0,0,1,0,0,0,1,3,12,4}};
    auto six_parallel=make_impostor_billboard(
        six_oblique,{{-1,-1,-1}},{{1,1,1}},4,128,
        true,six_cached.data(),true,false,false,true,false,0,false,true);
    auto six_perspective=make_impostor_billboard(
        six_oblique,{{-1,-1,-1}},{{1,1,1}},4,128,
        true,six_cached.data(),true,false,false,true,true,8,true,true);
    assert(six_parallel.valid && six_perspective.valid);
    assert(six_parallel.blend.layers==six_perspective.blend.layers);
    assert(six_parallel.blend.weights==six_perspective.blend.weights);
    assert(six_parallel.depth_shift2[2]==1.0f);
    assert(six_perspective.depth_shift2[2]==2.0f);
    assert(six_parallel.fallback_count==0U && six_perspective.fallback_count==0U);
    for(unsigned i=0;i<3;++i)if(six_parallel.blend.weights[i]>0.0f) {
        assert(six_parallel.depth_ray[i]==six_perspective.depth_ray[i]);
        for(float v:six_parallel.uv_transforms[i])assert(std::isfinite(v));
        for(float v:six_perspective.uv_transforms[i])assert(std::isfinite(v));
    }
    assert(impostor_atlas_bytes(128,4,true,true,false,true,true,true)==6ULL*128*128*6);
    auto oblique_six=impostor_interpolated_views({{0.4f,-0.35f,0.25f}},4,false,true);
    assert(oblique_six.layers[0]==0U && oblique_six.layers[1]==3U && oblique_six.layers[2]==4U);
    assert(std::fabs(oblique_six.weights[0]+oblique_six.weights[1]+oblique_six.weights[2]-1.0f)<0.00001f);
    assert(impostor_view_resolution(0.125f,256,256)==32U);
    assert(impostor_view_resolution(0.25f,256,256)==64U);
    assert(impostor_view_resolution(0.5f,256,256)==128U);
    assert(impostor_view_resolution(4.0f,256,256)==256U);
    assert(impostor_view_resolution(4.0f,256,200)==128U);
    assert(impostor_view_resolution(0.0f,256,256)==0U);
    assert(impostor_rgba8_bytes(256,8)==16777216ULL);
    assert(impostor_atlas_bytes(64,8,true)==1310720ULL);
    assert(impostor_atlas_bytes(64,8,false)==1048576ULL);
    assert(impostor_atlas_bytes(64,8,true,true)==2359296ULL);
    assert(impostor_atlas_bytes(64,8,false,true)==2097152ULL);
    assert(impostor_atlas_bytes(64,8,true,true,true)==3407872ULL);
    assert(impostor_atlas_bytes(64,8,false,true,true)==3145728ULL);
    assert(impostor_atlas_bytes(64,8,true,true,false,true,false)==1835008ULL);
    assert(impostor_atlas_bytes(64,8,true,true,false,false,true)==2097152ULL);
    assert(impostor_atlas_bytes(64,8,true,true,false,true,true)==1572864ULL);
    assert(impostor_atlas_bytes(64,8,true,true,true,true,true)==2621440ULL);
    assert(impostor_atlas_bytes(64,8,false,false,false,true,true)==524288ULL);
    // Mirror the GLSL UNORM encoding, including all exact light/mode codes.
    for(unsigned light=0;light<64;++light)for(unsigned mode=0;mode<4;++mode) {
        float const encoded=float(light*4+mode)/255.0f;
        unsigned const code=unsigned(std::round(encoded*255.0f));
        assert((code&3U)==mode && (code>>2U)==light);
    }
    // The maximum alpha code is reserved for binary coverage even when
    // fractional source alpha rounds up. Zero remains transparent.
    for(unsigned levels : {15U,255U}) {
        for(unsigned alpha=0;alpha<=255;++alpha) {
            unsigned const code=(std::min)(levels-1U,
                unsigned(std::floor(float(alpha)*float(levels)/255.0f+0.5f)));
            assert(code<levels);
            float const decoded=float(code)/float(levels);
            assert(decoded<(float(levels)-0.5f)/float(levels));
        }
        assert(1.0f>=(float(levels)-0.5f)/float(levels));
    }
    // Upper octahedral grid includes the entire horizon, never the lower
    // hemisphere. Its square edges are not folded or wrapped.
    for(unsigned axis=2;axis<=16;++axis) {
        unsigned horizon=0;
        for(unsigned n=0;n<axis*axis;++n) {
            auto const dir=impostor_view_direction(n,axis,true);
            assert(dir[2]>=0.0f);
            assert(std::fabs(impostor_dot(dir,dir)-1.0f)<0.00001f);
            if(dir[2]==0.0f)++horizon;
            assert(impostor_direction_grid(axis,true)[n]==dir);
            assert(impostor_nearest_view(dir,axis,true)==n);
            auto const blend=impostor_interpolated_views(dir,axis,true);
            assert(blend.layers[0]==n && blend.weights[0]>0.9999f);
        }
        assert(horizon==4U*(axis-1U));
        for(int x=-8;x<=8;++x)for(int y=-8;y<=8;++y) {
            if(!x && !y)continue;
            auto const b=impostor_interpolated_views({{float(x),float(y),-0.1f}},axis,true);
            float sum=0.0f;
            for(unsigned k=0;k<3;++k) {
                assert(b.layers[k]<axis*axis && b.weights[k]>=0.0f);
                if(b.weights[k]>0.00001f)
                    assert(impostor_view_direction(b.layers[k],axis,true)[2]==0.0f);
                sum+=b.weights[k];
            }
            assert(std::fabs(sum-1.0f)<0.00001f);
        }
    }
    bool upper=false,lower=false;
    for(unsigned i=0;i<64;++i) {
        auto d=impostor_view_direction(i,8);
        assert(std::fabs(impostor_dot(d,d)-1.0f)<0.00001f);
        upper=upper || d[2]>0;lower=lower || d[2]<0;
        assert(impostor_nearest_view(d,8)==i);
        auto v=make_impostor_capture_view({{-2,-1,-0.1f}},{{4,2,1}},i,8,64);
        assert(v.valid);
        for(unsigned k=0;k<8;++k) {
            impostor_vec3 p{{k&1U?4.0f:-2.0f,k&2U?2.0f:-1.0f,k&4U?1.0f:-0.1f}};
            auto q=gpu_3do_native_transform_point(v.matrix,p);
            float u=0.5f+q[0]/v.span,w=0.5f+q[2]/v.span;
            assert(u>=v.uv_bounds[0] && u<=v.uv_bounds[2]);
            assert(w>=v.uv_bounds[1] && w<=v.uv_bounds[3]);
            assert(q[1]>0 && q[1]<v.far_plane);
        }
    }
    assert(upper && lower);
    for(unsigned axis=2;axis<=16;++axis) {
        for(unsigned n=0;n<axis*axis;++n) {
            auto v=impostor_interpolated_views(impostor_view_direction(n,axis),axis);
            assert(v.layers[0]==n && v.weights[0]>0.9999f);
        }
        for(int x=-30;x<=30;++x)for(int y=-30;y<=30;++y) {
            auto v=impostor_interpolated_views({{float(x),float(y),-10.0f}},axis);
            float sum=0.0f;
            for(unsigned k=0;k<3;++k) {
                assert(v.layers[k]<axis*axis && v.weights[k]>=-0.00001f);
                sum+=v.weights[k];
            }
            assert(std::fabs(sum-1.0f)<0.00001f);
        }
    }
    // Across a folded edge the same directions must use the same weights.
    for(float y:{-0.4f,0.4f}) {
        auto a=impostor_interpolated_views({{0.00001f,y,-1}},8);
        auto b=impostor_interpolated_views({{-0.00001f,y,-1}},8);
        std::array<float,64> wa{},wb{};
        for(unsigned k=0;k<3;++k){wa[a.layers[k]]+=a.weights[k];wb[b.layers[k]]+=b.weights[k];}
        for(unsigned k=0;k<64;++k)assert(std::fabs(wa[k]-wb[k])<0.001f);
    }
    // All approaches to the south pole must converge to the same blend.
    for(float sx:{-1.0f,1.0f})for(float sy:{-1.0f,1.0f}) {
        auto a=impostor_interpolated_views({{sx*0.00001f,sy*0.00001f,-1}},8);
        std::array<float,64> w{};
        for(unsigned k=0;k<3;++k)w[a.layers[k]]+=a.weights[k];
        assert(std::fabs(w[0]-0.5f)<0.001f);
        assert(std::fabs(w[63]-0.5f)<0.001f);
    }
    gpu_3do_matrix34 view{{1,0,0,0,1,0,0,0,1,0,10,0}};
    auto b=make_impostor_billboard(view,{{-1,-1,-1}},{{1,1,1}},8,64);
    assert(b.valid && b.center[1]==10.0f);
    assert(std::fabs(impostor_dot(b.right,b.up))<0.0001f);
    assert(std::fabs(b.right[1])<0.0001f && std::fabs(b.up[1])<0.0001f);
    assert(b.layer==impostor_nearest_view({{0,-1,0}},8));
    // This axis-aligned camera is exactly on a folded grid seam. The
    // triangle's two nonzero contributions wrap to the same layer.
    auto seam=make_impostor_billboard(view,{{-1,-1,-1}},{{1,1,1}},8,64,true);
    assert(seam.valid);
    assert(seam.blend.layers[0]==4U);
    assert(seam.blend.weights[0]==1.0f && seam.blend.weights[1]==0.0f &&
           seam.blend.weights[2]==0.0f);
    // Exercise real three-view interpolation away from the seam and cell
    // diagonals; keep the original view for the subsequent affine tests.
    auto oblique_view=view;
    oblique_view[9]=3.0f;
    auto interpolated=make_impostor_billboard(oblique_view,{{-1,-1,-1}},{{1,1,1}},8,64,true);
    assert(interpolated.valid && interpolated.blend.weights[2]>0.1f);
    assert(interpolated.blend.layers[0]!=interpolated.blend.layers[1] &&
           interpolated.blend.layers[0]!=interpolated.blend.layers[2] &&
           interpolated.blend.layers[1]!=interpolated.blend.layers[2]);
    assert(std::fabs(interpolated.blend.weights[0]+interpolated.blend.weights[1]+
                     interpolated.blend.weights[2]-1.0f)<0.00001f);
    std::array<impostor_capture_view,64> cached{};
    for(unsigned k=0;k<64;++k) {
        cached[k]=make_impostor_capture_view({{-1,-1,-1}},{{1,1,1}},k,8,64);
        assert(impostor_direction_grid(8)[k]==impostor_view_direction(k,8));
    }
    auto fast=make_impostor_billboard(oblique_view,{{-1,-1,-1}},{{1,1,1}},8,64,true,cached.data());
    assert(fast.valid && fast.blend.layers==interpolated.blend.layers);
    assert(fast.blend.weights==interpolated.blend.weights);
    assert(fast.uv_bounds==interpolated.uv_bounds);
    assert(fast.uv_transforms==interpolated.uv_transforms);
    // Fallback candidates are distinct from active views, ranked by
    // direction, and serialize to the independent texture-buffer format.
    auto fallback=make_impostor_billboard(oblique_view,{{-1,-1,-1}},{{1,1,1}},
        8,64,true,cached.data(),true,false,true,true,true,4);
    assert(fallback.valid && fallback.fallback_count==4U);
    auto const &directions=impostor_direction_grid(8);
    impostor_vec3 local_eye{};
    assert(impostor_local_eye(oblique_view,local_eye));
    auto const look=impostor_normalize(local_eye);
    float last=2.0f;
    for(unsigned k=0;k<fallback.fallback_count;++k) {
        auto const &f=fallback.fallback[k];
        assert(f.shift_layer[3]==1.0f);
        unsigned const layer=unsigned(f.shift_layer[2]);
        assert(layer<64U);
        for(unsigned j=0;j<3;++j)
            if(fallback.blend.weights[j]>0.0f)
                assert(layer!=fallback.blend.layers[j]);
        float const score=impostor_dot(look,directions[layer]);
        assert(score<=last+0.00001f && score>0.1f);
        last=score;
        for(float v:f.map)assert(std::isfinite(v));
        for(float v:f.ray)assert(std::isfinite(v));
    }
    auto fallback_off=make_impostor_billboard(oblique_view,{{-1,-1,-1}},{{1,1,1}},
        8,64,true,cached.data(),true,false,true,true,true,0);
    assert(fallback_off.valid && fallback_off.fallback_count==0U);
    assert(impostor_instance_data(fallback)==impostor_instance_data(fallback_off));
    // Expanded ray candidates remain unique, non-grazing and compatible
    // with the existing instance ABI even on a coarse perspective atlas.
    auto coarse=oblique_view;coarse[9]=1.0f;coarse[10]=4.0f;coarse[11]=-1.5f;
    auto expanded=make_impostor_billboard(coarse,{{-1,-1,-1}},{{1,1,1}},
        4,64,true,nullptr,true,false,true,true,true,8,true);
    assert(expanded.valid && expanded.fallback_count>0U && expanded.fallback_count<=8U);
    std::array<bool,16> seen{};
    for(unsigned k=0;k<3;++k)if(expanded.blend.weights[k]>0.0f) {
        assert(expanded.blend.layers[k]<16U);
        seen[expanded.blend.layers[k]]=true;
    }
    for(unsigned k=0;k<expanded.fallback_count;++k) {
        auto const &f=expanded.fallback[k];
        unsigned const layer=unsigned(f.shift_layer[2]);
        assert(layer<16U && !seen[layer] && f.ray[2]>0.0f && f.ray[2]<10.0f);
        seen[layer]=true;
    }
    auto depth=make_impostor_billboard(oblique_view,{{-1,-1,-1}},{{1,1,1}},
                                      8,64,true,cached.data(),true);
    assert(depth.valid && depth.blend.layers==interpolated.blend.layers);
    assert(depth.depth_shift2[2]==1.0f);
    // A point on a parallel plane toward the eye projects at the same
    // billboard UV; the depth displacement must recover the source UV.
    auto const direction=impostor_normalize(impostor_vec3{{-3,-10,0}});
    for(unsigned k=0;k<3U;++k) {
        auto const &capture=cached[depth.blend.layers[k]];
        auto const normal=impostor_view_direction(depth.blend.layers[k],8);
        auto const denom=impostor_dot(normal,direction);
        float const front=0.1f;
        float const ray=front*capture.span/denom;
        impostor_vec3 point{{ray*direction[0],ray*direction[1],ray*direction[2]}};
        auto projected=gpu_3do_native_transform_point(capture.matrix,point);
        float const z=0.5f+(projected[1]-capture.center_distance)/capture.span;
        float const encoded=std::round(z*254.0f)/255.0f;
        auto const &shift=k<2U?depth.depth_shift01:depth.depth_shift2;
        unsigned const offset=k<2U?2U*k:0U;
        assert(std::fabs((0.5f-encoded*255.0f/254.0f)*shift[offset]
                         -projected[0]/capture.span)<0.005f);
        assert(std::fabs((0.5f-encoded*255.0f/254.0f)*shift[offset+1U]
                         -projected[2]/capture.span)<0.005f);
    }
    auto weighted=make_impostor_billboard(oblique_view,{{-1,-1,-1}},{{1,1,1}},
                                         8,64,true,cached.data(),false,false,true);
    auto combined=make_impostor_billboard(oblique_view,{{-1,-1,-1}},{{1,1,1}},
                                         8,64,true,cached.data(),true,false,true);
    assert(weighted.valid && weighted.depth_shift2[2]==0.0f &&
           weighted.depth_shift2[3]==1.0f);
    assert(combined.valid && combined.depth_shift2[2]==1.0f &&
           combined.depth_shift2[3]==1.0f);
    assert(weighted.depth_ray==combined.depth_ray);
    assert(weighted.uv_transforms==interpolated.uv_transforms);
    // A noncentral point on one common view ray must reconstruct the
    // same signed ray coordinate from every capture's quantized depth.
    float const qx=0.13f,qy=-0.17f,t=0.19f;
    float const span=cached[weighted.blend.layers[0]].span;
    impostor_vec3 point{};
    for(unsigned a=0;a<3;++a)
        point[a]=qx*weighted.right[a]+qy*weighted.up[a]+t*span*direction[a];
    // The fixture has identity linear modelview, so right/up are also
    // model-local vectors (scaled by span).
    auto weighted_record=impostor_instance_data(weighted);
    for(unsigned k=0;k<3;++k) {
        auto const &capture=cached[weighted.blend.layers[k]];
        auto projected=gpu_3do_native_transform_point(capture.matrix,point);
        float const z=0.5f+(projected[1]-capture.center_distance)/capture.span;
        float const code=std::round(z*254.0f)/255.0f;
        auto const &ray=weighted.depth_ray[k];
        float const reconstructed=(0.5f-code*255.0f/254.0f)*ray[2]
                                  -ray[0]*qx-ray[1]*qy;
        assert(std::fabs(reconstructed-t)<0.005f);
        for(unsigned j=0;j<3;++j)assert(weighted_record[11+k][j]==ray[j]);
    }
    auto fragment_depth=make_impostor_billboard(oblique_view,{{-1,-1,-1}},
        {{1,1,1}},8,64,true,cached.data(),true,false,true,true);
    assert(fragment_depth.valid);
    float const eye_distance=std::sqrt(109.0f);
    float const ratio=fragment_depth.depth_ray[0][3];
    assert(std::fabs(ratio-span/eye_distance)<0.00001f);
    // Perspective ray through a noncentral billboard point: P(t)=
    // Q+t*(span*direction-ratio*Q). Recover t from quantized capture depth.
    for(unsigned k=0;k<3;++k) {
        auto const &capture=cached[fragment_depth.blend.layers[k]];
        auto const &ray=fragment_depth.depth_ray[k];
        impostor_vec3 surface{};
        for(unsigned a=0;a<3;++a) {
            float const q=qx*fragment_depth.right[a]+qy*fragment_depth.up[a];
            surface[a]=q*(1.0f-t*ratio)+t*span*direction[a];
        }
        auto projected=gpu_3do_native_transform_point(capture.matrix,surface);
        float const z=0.5f+(projected[1]-capture.center_distance)/capture.span;
        float const code=std::round(z*254.0f)/255.0f;
        float const plane=ray[0]*qx+ray[1]*qy;
        float const reconstructed=((0.5f-code*255.0f/254.0f)*ray[2]-plane)/
                                  (1.0f-ratio*plane);
        assert(std::fabs(reconstructed-t)<0.005f);
        float const plane_y=fragment_depth.center[1]+
            qx*fragment_depth.right[1]+qy*fragment_depth.up[1];
        auto const actual=gpu_3do_native_transform_point(oblique_view,surface);
        assert(std::fabs(plane_y*(1.0f-t*ratio)-actual[1])<0.0001f);
    }
    assert(impostor_instance_data(fragment_depth)[11][3]==ratio);
    auto perspective=make_impostor_billboard(oblique_view,{{-1,-1,-1}},
        {{1,1,1}},8,64,true,cached.data(),true,false,false,false,true);
    assert(perspective.valid && perspective.depth_shift2[2]==2.0f);
    assert(perspective.depth_ray[0][3]==ratio);
    assert(perspective.uv_bounds[0]<depth.uv_bounds[0] &&
           perspective.uv_bounds[2]>depth.uv_bounds[2]);
    auto no_parallax=make_impostor_billboard(oblique_view,{{-1,-1,-1}},
        {{1,1,1}},8,64,true,cached.data(),false,false,false,false,true);
    assert(no_parallax.depth_shift2[2]==0.0f && no_parallax.depth_ray[0][3]==0.0f);
    // A known point on a perspective ray must map to its actual capture
    // UV when the inverse warp is given the corresponding depth.
    for(unsigned k=0;k<3;++k) {
        auto const &capture=cached[perspective.blend.layers[k]];
        auto const &ray=perspective.depth_ray[k];
        auto const &map=perspective.uv_transforms[k];
        auto const &shift=k<2U?perspective.depth_shift01:perspective.depth_shift2;
        unsigned const offset=k<2U?2U*k:0U;
        for(float front: {-0.19f,0.0f,0.19f}) {
            impostor_vec3 surface{};
            for(unsigned a=0;a<3;++a) {
                float const q=qx*perspective.right[a]+qy*perspective.up[a];
                surface[a]=q*(1.0f-front*ratio)+front*span*direction[a];
            }
            auto const projected=gpu_3do_native_transform_point(capture.matrix,surface);
            float const h=(capture.center_distance-projected[1])/capture.span;
            float const plane=ray[0]*qx+ray[1]*qy;
            float const recovered=(h*ray[2]-plane)/(1.0f-ratio*plane);
            assert(std::fabs(recovered-front)<0.0001f);
            float const scale=1.0f-ratio*recovered;
            assert(std::fabs((map[0]*qx+map[1]*qy)*scale+h*shift[offset]
                             -projected[0]/span)<0.0001f);
            assert(std::fabs((map[2]*qx+map[3]*qy)*scale+h*shift[offset+1U]
                             -projected[2]/span)<0.0001f);
        }
    }
    // The nearest-view path must support each depth feature independently.
    auto nearest=make_impostor_billboard(oblique_view,{{-1,-1,-1}},{{1,1,1}},
        8,64,false,cached.data());
    auto single_parallax=make_impostor_billboard(oblique_view,{{-1,-1,-1}},{{1,1,1}},
        8,64,false,cached.data(),true);
    auto single_perspective=make_impostor_billboard(oblique_view,{{-1,-1,-1}},{{1,1,1}},
        8,64,false,cached.data(),true,false,true,false,true);
    auto single_fragment=make_impostor_billboard(oblique_view,{{-1,-1,-1}},{{1,1,1}},
        8,64,false,cached.data(),false,false,false,true);
    auto single_weight=make_impostor_billboard(oblique_view,{{-1,-1,-1}},{{1,1,1}},
        8,64,false,cached.data(),false,false,true);
    for(auto const *single: {&nearest,&single_parallax,&single_perspective,
                              &single_fragment,&single_weight}) {
        assert(single->valid && single->blend.layers[0]==nearest.layer);
        assert(single->blend.weights[0]==1.0f &&
               single->blend.weights[1]==0.0f && single->blend.weights[2]==0.0f);
        assert(single->depth_shift2[3]==0.0f);
    }
    assert(single_weight.uv_transforms==nearest.uv_transforms &&
           single_weight.uv_bounds==nearest.uv_bounds);
    assert(single_parallax.depth_shift2[2]==1.0f);
    assert(single_perspective.depth_shift2[2]==2.0f);
    assert(single_perspective.depth_ray[0][3]==ratio);
    assert(single_fragment.depth_shift2[2]==0.0f &&
           single_fragment.depth_ray[0][3]==ratio);
    assert(single_perspective.uv_bounds[0]<single_parallax.uv_bounds[0]);
    auto const &single_capture=cached[nearest.layer];
    auto const &single_ray=single_perspective.depth_ray[0];
    auto const &single_map=single_perspective.uv_transforms[0];
    auto const &single_shift=single_perspective.depth_shift01;
    for(float front: {-0.19f,0.0f,0.19f}) {
        impostor_vec3 surface{};
        for(unsigned a=0;a<3;++a) {
            float const q=qx*single_perspective.right[a]+qy*single_perspective.up[a];
            surface[a]=q*(1.0f-front*ratio)+front*span*direction[a];
        }
        auto const projected=gpu_3do_native_transform_point(single_capture.matrix,surface);
        float const h=(single_capture.center_distance-projected[1])/span;
        float const plane=single_ray[0]*qx+single_ray[1]*qy;
        float const recovered=(h*single_ray[2]-plane)/(1.0f-ratio*plane);
        assert(std::fabs(recovered-front)<0.0001f);
        float const scale=1.0f-ratio*recovered;
        assert(std::fabs((single_map[0]*qx+single_map[1]*qy)*scale+h*single_shift[0]
                         -projected[0]/span)<0.0001f);
        assert(std::fabs((single_map[2]*qx+single_map[3]*qy)*scale+h*single_shift[1]
                         -projected[2]/span)<0.0001f);
    }
    assert(weighted.depth_ray[0][3]==0.0f);
    auto depth_record=impostor_instance_data(depth);
    assert(depth_record[9]==depth.depth_shift01 && depth_record[10]==depth.depth_shift2);
    auto upper_billboard=make_impostor_billboard(oblique_view,{{-1,-1,-1}},{{1,1,1}},
                                     8,64,true,nullptr,true,true);
    assert(upper_billboard.valid && upper_billboard.depth_shift2[2]==1.0f);
    auto below=oblique_view;
    below[11]=10.0f; // local camera well below the model center
    for(float elevation: {10.0f,30.0f,300.0f}) {
        below[11]=elevation;
        auto underside=make_impostor_billboard(below,{{-1,-1,-1}},{{1,1,1}},
                                      8,64,true,nullptr,true,true,true,true,true);
        assert(underside.valid);
        for(unsigned k=0;k<3;++k)
            if(underside.blend.weights[k]>0.0f)
                assert(impostor_view_direction(underside.blend.layers[k],8,true)[2]==0.0f);
    }
    assert(impostor_view_direction(impostor_nearest_view({{0,0,-1}},8,true),8,true)[2]==0.0f);
    auto lit=interpolated;
    lit.normal_basis={{{{1,2,3}},{{4,5,6}},{{7,8,9}}}};
    lit.light_cmp={{0.2f,0.4f,0.6f}};
    lit.light_ambient=0.25f;lit.light_mode=2.0f;
    assert(impostor_pack_sector_tint({{0,0,0}})==0.0f);
    assert(impostor_pack_sector_tint({{1,1,1}})==16777215.0f);
    assert(impostor_pack_sector_tint({{1,0.5f,0}})==float(255U|(128U<<8U)));
    lit.depth_ray[2][3]=impostor_pack_sector_tint({{0,0.5f,1}});
    auto lit_record=impostor_instance_data(lit);
    assert(lit_record[0][3]==7 && lit_record[1][3]==8 && lit_record[2][3]==9);
    assert(lit_record[4][3]==0.2f && lit_record[5][3]==0.4f && lit_record[12][3]==0.6f);
    assert(lit_record[13][3]==float((128U<<8U)|(255U<<16U)));
    assert(lit_record[14][0]==1 && lit_record[14][3]==0.25f);
    assert(lit_record[15][0]==4 && lit_record[15][3]==2.0f);
    auto record=impostor_instance_data(interpolated);
    assert(record[0][1]==interpolated.center[1]);
    assert(record[3]==interpolated.uv_bounds);
    for(unsigned k=0;k<3;++k) {
        assert(record[4][k]==float(interpolated.blend.layers[k]));
        assert(record[5][k]==interpolated.blend.weights[k]);
        assert(record[6+k]==interpolated.uv_transforms[k]);
    }
    for(auto const &map:interpolated.uv_transforms)
        for(float v:map)assert(std::isfinite(v));
    view[9]=3.0f;
    auto moved=make_impostor_billboard(view,{{-1,-1,-1}},{{1,1,1}},8,64);
    assert(moved.valid && moved.center[0]==3.0f);
    view[0]=2.0f;
    auto scaled=make_impostor_billboard(view,{{-1,-1,-1}},{{1,1,1}},8,64);
    assert(scaled.valid);
    view[3]=0.4f;view[8]=0.5f;
    impostor_vec3 eye{};
    assert(impostor_local_eye(view,eye));
    gpu_3do_matrix34 inverse{};
    assert(impostor_affine_inverse(view,inverse));
    auto identity=gpu_3do_native_modelview(inverse,view);
    for(unsigned k=0;k<12;++k)
        assert(std::fabs(identity[k]-(k==0||k==4||k==8?1.0f:0.0f))<0.0001f);
    auto origin=gpu_3do_native_transform_point(view,eye);
    assert(impostor_dot(origin,origin)<0.00001f);
    assert(make_impostor_billboard(view,{{-1,-1,-1}},{{1,1,1}},8,64).valid);
    view[0]=-2.0f;
    assert(make_impostor_billboard(view,{{-1,-1,-1}},{{1,1,1}},8,64).valid);
    assert(impostor_projected_diameter(view,{{-1,-1,-1}},{{1,1,1}},100.0f)>0.0f);
    view[0]=0.0f;
    assert(!impostor_local_eye(view,eye));
    assert(!make_impostor_billboard(view,{{-1,-1,-1}},{{1,1,1}},8,64).valid);
    assert(!make_impostor_capture_view({{0,0,0}},{{0,0,0}},0,8,64).valid);
}
