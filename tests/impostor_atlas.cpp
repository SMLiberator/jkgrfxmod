#include "renderer/impostor_atlas.hpp"
#include "renderer/impostor_packed_layout.hpp"
#include "renderer/native_3do_direct_model.hpp"
#include <cassert>
#include <cmath>
using namespace jkgm;
int main() {
    // Opposite upper octahedron faces meet on the anti-diagonal.
    auto legacy=impostor_interpolated_views({{0,3,1}},5,true,0,false);
    auto folded=impostor_interpolated_views({{0,3,1}},5,true,0,true);
    assert(legacy.layers[0]==3U && legacy.layers[1]==9U);
    assert((folded.layers[0]==4U && folded.layers[1]==8U) ||
           (folded.layers[0]==8U && folded.layers[1]==4U));
    for(unsigned axis=3;axis<=15;axis+=2)
        for(int x=-8;x<=8;++x)for(int y=-8;y<=8;++y)for(int z=0;z<=8;++z){
            if(!x&&!y&&!z)continue;
            impostor_vec3 target{{float(x),float(y),float(z)}};
            float l1=std::fabs(target[0])+std::fabs(target[1])+std::fabs(target[2]);
            for(auto &v:target)v/=l1;
            auto blend=impostor_interpolated_views(target,axis,true,0,true);
            impostor_vec3 sum{};
            for(unsigned k=0;k<3;++k) {
                auto d=impostor_view_direction(blend.layers[k],axis,true);
                float n=std::fabs(d[0])+std::fabs(d[1])+std::fabs(d[2]);
                for(unsigned j=0;j<3;++j)sum[j]+=blend.weights[k]*d[j]/n;
            }
            for(unsigned j=0;j<3;++j)assert(std::fabs(sum[j]-target[j])<1e-5f);
        }
    {
        std::vector<impostor_rect> crops(25,{3,5,16,8});
        auto p=impostor_choose_layout(crops,32,128);
        assert(p.views.size()==25 && p.pixels()<25U*32U*32U);
        for(size_t i=0;i<p.views.size();++i){
            auto const &v=p.views[i];
            assert(v.crop.x==3 && v.crop.y==5 && v.crop.w==16 && v.crop.h==8);
            assert(v.placed.w==v.crop.w && v.placed.h==v.crop.h);
            assert(v.page>=0 && v.page<p.pages);
            assert(impostor_rect_contains({0,0,p.side,p.side},v.placed));
            for(size_t j=0;j<i;++j)if(p.views[j].page==v.page)
                assert(!impostor_rect_overlaps(p.views[j].placed,v.placed));
        }
        auto r=impostor_crop_rect(3.1f,4.9f,17.3f,29.0f,32,0);
        assert(r.x==3 && r.y==4 && r.w==15 && r.h==25);
        auto guard=impostor_crop_rect(3.1f,4.9f,17.3f,29.0f,32,2);
        assert(guard.x==1 && guard.y==2 && guard.w==19 && guard.h==29);
    }
    {
        gpu_3do_matrix34 mv{{1,0,0,0,1,0,0,0,1,1,8,3}};
        impostor_vec3 lo{{-2,-1,-0.4f}},hi{{2,1,0.4f}};
        auto old=make_impostor_billboard(mv,lo,hi,5,64,true,nullptr,true,false,true,false,true,0,true,false);
        auto tight=make_impostor_billboard(mv,lo,hi,5,64,true,nullptr,true,false,true,false,true,0,true,true);
        assert(old.valid && tight.valid && old.uv_transforms==tight.uv_transforms);
        assert(tight.uv_bounds[0]>=old.uv_bounds[0]-1e-5f);
        assert(tight.uv_bounds[1]>=old.uv_bounds[1]-1e-5f);
        assert(tight.uv_bounds[2]<=old.uv_bounds[2]+1e-5f);
        assert(tight.uv_bounds[3]<=old.uv_bounds[3]+1e-5f);
    }
    for(int mode=1;mode<=3;++mode)
        for(int rigid=0;rigid<=1;++rigid)
            for(int single=0;single<=1;++single)
                assert(skip_3do_requires_size(mode,rigid!=0,single!=0)==
                    (mode==1 || (mode==2 && !rigid && !single)));
    // Combined mode 2 never freezes animated/unstable poses; standalone
    // experimental skip policies remain unchanged.
    for(int mode=0;mode<=3;++mode)for(int articulated=0;articulated<=1;++articulated) {
        bool const combined=skip_3do_combined_mode(mode,articulated!=0);
        assert(combined==(mode==2 && articulated));
        for(int ready=0;ready<=1;++ready)
            assert(skip_3do_route_baked(mode!=0,combined,ready!=0)==
                   (mode!=0 && (!combined || ready)));
    }
    {
        baked_model_pose_identity pose{10,20,30,40};
        auto key=whole_model_source_key(100,2,false,&pose);
        assert(whole_model_source_mesh_count(key)==0);
        key.push_back(5);key.push_back(90);
        assert(whole_model_source_mesh_count(key)==1);
        auto legacy=whole_model_source_key(100,2,false);
        legacy.push_back(5);legacy.push_back(90);
        assert(legacy!=key && whole_model_source_mesh_count(legacy)==1);
        auto animated=whole_model_source_key(100,2,true);
        animated.push_back(5);animated.push_back(90);
        assert(animated!=legacy && animated!=key);
        for(unsigned i=0;i<4;++i) {
            auto changed=pose;
            switch(i) {
                case 0: ++changed.pose;break;
                case 1: ++changed.layout;break;
                case 2: ++changed.target;break;
                case 3: ++changed.uncertainty;break;
            }
            auto next=whole_model_source_key(100,2,false,&changed);
            next.push_back(5);next.push_back(90);
            assert(next!=key && whole_model_source_mesh_count(next)==1);
        }
        key.push_back(8);key.push_back(91);
        assert(whole_model_source_mesh_count(key)==2);
        key.push_back(9);
        assert(whole_model_source_mesh_count(key)==0);
    }
    assert(impostor_screen_size_accepts(64.0f,64.0f));
    assert(!impostor_screen_size_accepts(64.01f,64.0f));
    assert(!impostor_screen_size_accepts(-1.0f,64.0f));
    {
        impostor_preparation_entry entry{};
        impostor_preparation_key key{};
        key.epoch=1;key.owner=7;key.source=9;key.generation=11;
        key.modelview={{1,0,0,0,1,0,0,0,1,2,10,3}};
        key.flags=3;key.weight_cutoff=0.1f;
        entry.select(key);
        entry.diameter_ready=entry.billboard_ready=true;
        entry.billboard.valid=true;
        entry.select(key);
        assert(entry.diameter_ready && entry.billboard_ready && entry.billboard.valid);
        for(unsigned k=0;k<7;++k) {
            auto changed=key;
            switch(k) {
                case 0: ++changed.epoch;break;
                case 1: ++changed.owner;break;
                case 2: ++changed.source;break;
                case 3: ++changed.generation;break;
                case 4: changed.modelview[10]+=1.0f;break;
                case 5: changed.flags^=1U;break;
                case 6: changed.weight_cutoff=0.2f;break;
            }
            entry.select(changed);
            assert(!entry.diameter_ready && !entry.billboard_ready);
            entry.select(key);
            entry.diameter_ready=entry.billboard_ready=true;
        }
    }
    // Continuous weak-view pruning, including the exact zero-cutoff path.
    for(bool upper:{false,true})for(unsigned axis:{4U,5U}) {
        for(int x=-4;x<=4;++x)for(int y=-4;y<=4;++y)for(int z=-4;z<=4;++z) {
            if(x==0 && y==0 && z==0)continue;
            if(upper && z<0)continue;
            impostor_vec3 dir{{float(x),float(y),float(z)}};
            auto original=impostor_interpolated_views(dir,axis,upper);
            auto zero=impostor_interpolated_views(dir,axis,upper,0.0f);
            auto cut=impostor_interpolated_views(dir,axis,upper,0.15f);
            assert(original.layers==zero.layers && original.weights==zero.weights);
            float sum=0.0f;
            for(unsigned k=0;k<3;++k) {
                sum+=cut.weights[k];assert(cut.weights[k]>=0.0f);
                if(k)assert(cut.weights[k]<=cut.weights[k-1]);
                if(cut.weights[k]>0.0f) {
                    float prior=0.0f;
                    for(unsigned j=0;j<3;++j)if(original.layers[j]==cut.layers[k])prior+=original.weights[j];
                    assert(prior>0.15f);
                }
            }
            assert(std::fabs(sum-1.0f)<0.00001f);
        }
    }
    {
        impostor_billboard b{};b.valid=true;b.center={{2,10,3}};
        b.right={{1,0.2f,0}};b.up={{0,0.1f,1}};
        gpu_3do_matrix34 mv{{1,0,0,0,1,0,0,0,1,2,10,3}};
        auto const original=b;
        impostor_bias_raster_depth(b,mv,{{-1,-2,-1}},{{1,2,1}},0.0f);
        assert(b.center==original.center && b.right==original.right && b.up==original.up);
        impostor_bias_raster_depth(b,mv,{{-1,-2,-1}},{{1,2,1}},0.5f);
        assert(std::fabs(b.center[1]-11.0f)<0.00001f);
        for(unsigned k=0;k<3;++k) {
            assert(std::fabs(b.center[k]-original.center[k]*1.1f)<0.00001f);
            assert(std::fabs(b.right[k]-original.right[k]*1.1f)<0.00001f);
            assert(std::fabs(b.up[k]-original.up[k]*1.1f)<0.00001f);
        }
        assert(b.uv_bounds==original.uv_bounds && b.depth_ray==original.depth_ray);
        for(float bias: {-0.5f,-1.0f,-2.0f}) {
            b=original;
            impostor_bias_raster_depth(b,mv,{{-1,-2,-1}},{{1,2,1}},bias);
            float const scale=1.0f+0.2f*std::clamp(bias,-1.0f,1.0f);
            assert(b.center[1]<original.center[1]);
            for(unsigned k=0;k<3;++k) {
                assert(std::fabs(b.center[k]-original.center[k]*scale)<0.00001f);
                assert(std::fabs(b.right[k]-original.right[k]*scale)<0.00001f);
                assert(std::fabs(b.up[k]-original.up[k]*scale)<0.00001f);
            }
            assert(b.uv_bounds==original.uv_bounds && b.depth_ray==original.depth_ray);
        }
        b=original;b.center[1]=1.0f;
        auto const near=b;
        impostor_bias_raster_depth(b,mv,{{-1,-2,-1}},{{1,2,1}},-1.0f);
        assert(b.center==near.center && b.right==near.right && b.up==near.up);
        b=original;b.center[1]=2.01f;
        auto const near_plane=b;
        impostor_bias_raster_depth(b,mv,{{-1,-2,-1}},{{1,2,1}},-1.0f);
        assert(b.center==near_plane.center && b.right==near_plane.right && b.up==near_plane.up);
    }
    // Face sorting uses capture-view forward (Y), not radial distance.
    gpu_3do_matrix34 sort_view{{1,0,0,0,1,0,0,0,1,0,10,0}};
    assert(impostor_capture_sort_depth(sort_view,{{100,2,100}})==12.f);
    assert(impostor_capture_sort_depth(sort_view,{{0,5,0}})==15.f);
    sort_view[4]=-1.f;
    assert(impostor_capture_sort_depth(sort_view,{{0,5,0}})==5.f);
    assert(jkgm::impostor_screen_size_accepts(80.f,48.f,1.f,2.0));
    assert(!jkgm::impostor_screen_size_accepts(30.f,48.f,1.f,0.5));
    assert(!jkgm::impostor_screen_size_accepts(0.f,48.f,1.f,0.0));
    assert(jkgm::impostor_screen_size_accepts(52.f,48.f,1.1f,1.0));

    // The target direction, rather than current alpha, owns the hysteresis
    // threshold throughout an unfinished transition. This is essential on
    // the reverse (impostor->3DO) handoff.
    assert(impostor_transition_size_limit(true)>1.0f);
    assert(impostor_transition_size_limit(false)<1.0f);
    assert(impostor_transition_size_limit(true)==1.10f);
    assert(impostor_transition_size_limit(false)==0.90f);
    // A 16-texel view may be deliberately enlarged to 80 screen pixels.
    // Density/max-resolution changes must not change the switch threshold.
    assert(impostor_view_resolution(0.1f,16,16)==16U);
    assert(impostor_view_resolution(0.1f,4096,512)==512U);
    assert(impostor_screen_size_accepts(80.0f,100.0f));
    assert(impostor_screen_size_accepts(80.0f,100.0f,0.90f));
    assert(!impostor_screen_size_accepts(95.0f,100.0f,0.90f));
    assert(impostor_screen_size_accepts(105.0f,100.0f,1.10f));
    assert(!impostor_screen_size_accepts(111.0f,100.0f,1.10f));
    assert(impostor_screen_size_accepts(199.0f,100.0f,2.0f));
    assert(!impostor_screen_size_accepts(-1.0f,100.0f));
    // An authored native GeoSet LOD change must not replay the fade.
    // Retain the previous atlas until the next LOD's capture is ready.
    assert(impostor_choose_atlas_handoff(true,false)==impostor_atlas_handoff::next);
    assert(impostor_choose_atlas_handoff(true,true)==impostor_atlas_handoff::next);
    assert(impostor_choose_atlas_handoff(false,true)==impostor_atlas_handoff::previous);
    assert(impostor_choose_atlas_handoff(false,false)==impostor_atlas_handoff::native);
    assert(impostor_advance_transition(1.0f,true,0.25f,0.5f)==1.0f);
    // A reversible, duration-based handoff does not snap on rapid camera
    // threshold crossings; zero duration restores the old immediate path.
    assert(impostor_advance_transition(0.0f,true,0.125f,0.5f)==0.25f);
    assert(impostor_advance_transition(0.25f,true,0.125f,0.5f)==0.5f);
    assert(impostor_advance_transition(0.5f,false,0.125f,0.5f)==0.25f);
    assert(impostor_advance_transition(0.1f,false,1.0f,0.5f)==0.0f);
    assert(impostor_advance_transition(0.1f,true,1.0f,0.5f)==1.0f);
    assert(impostor_advance_transition(0.1f,true,0.0f,0.0f)==1.0f);
    assert(impostor_advance_transition(0.9f,false,0.0f,0.0f)==0.0f);
    // The existing 16 vec4 instance attributes carry transition coverage
    // in the spare 1/4 range of the integral JK light mode.
    impostor_billboard fading{};
    fading.light_mode=3.0f;
    fading.transition=0.625f;
    auto packed_fading=impostor_instance_data(fading);
    assert(std::fabs(packed_fading[15][3]-3.15625f)<0.00001f);
    assert(std::floor(packed_fading[15][3])==3.0f);
    assert(std::fabs(std::fmod(packed_fading[15][3],1.0f)*4.0f-0.625f)<0.00001f);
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
    // One unusable secondary capture must not reset all depth transforms.
    // Inject an invalid capture while leaving the nearest view unchanged.
    auto damaged=cached;
    unsigned const bad_layer=interpolated.blend.layers[1];
    assert(interpolated.blend.weights[1]>0.0f && bad_layer!=interpolated.layer);
    damaged[bad_layer].valid=false;
    auto retained=make_impostor_billboard(oblique_view,{{-1,-1,-1}},{{1,1,1}},
        8,64,true,damaged.data(),true,false,true,false,true);
    assert(retained.valid && retained.depth_shift2[2]==2.0f);
    float retained_sum=0.0f;
    for(unsigned k=0;k<3;++k) {
        retained_sum+=retained.blend.weights[k];
        if(retained.blend.weights[k]>0.0f)
            assert(retained.blend.layers[k]!=bad_layer);
    }
    assert(std::fabs(retained_sum-1.0f)<0.00001f);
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
    // Normal-assisted warp: a known sloping plane in capture coordinates
    // intersects the parallel or converging viewing ray at the same point.
    // Verify against the model-local plane and the capture's right/up/front.
    for(bool converging: {false,true}) {
        auto const &bill=converging?perspective:depth;
        for(unsigned k=0;k<3;++k) {
            auto const &cap=cached[bill.blend.layers[k]];
            auto const &ray=bill.depth_ray[k];
            auto const &map=bill.uv_transforms[k];
            auto const &sh=k<2U?bill.depth_shift01:bill.depth_shift2;
            unsigned const offset=k<2U?2U*k:0U;
            float const r=converging?ratio:0.0f;
            float const plane=ray[0]*qx+ray[1]*qy;
            float const denom=1.0f-r*plane;
            float const mx=map[0]*qx+map[1]*qy,my=map[2]*qx+map[3]*qy;
            float const bx=mx/denom,by=my/denom;
            float const sx=sh[offset]-mx*r*ray[2]/denom;
            float const sy=sh[offset+1]-my*r*ray[2]/denom;
            impostor_vec3 target{};
            for(unsigned a=0;a<3;++a)
                target[a]=(qx*bill.right[a]+qy*bill.up[a])*(1.0f-r*t)
                          +t*span*direction[a];
            auto const projected=gpu_3do_native_transform_point(cap.matrix,target);
            float const expected_h=(cap.center_distance-projected[1])/span;
            // Construct a seed on the same plane, displaced along it.
            impostor_vec3 normal{{0.3f,-0.2f,1.0f}};
            float const dx=0.07f,dy=-0.04f;
            float const hx=projected[0]/span+dx,hy=projected[2]/span+dy;
            float const h0=expected_h-normal[0]*dx-normal[1]*dy;
            float const hit=(normal[0]*(hx-bx)+normal[1]*(hy-by)+normal[2]*h0)/
                            (normal[0]*sx+normal[1]*sy+normal[2]);
            assert(std::fabs(hit-expected_h)<0.0001f);
            assert(std::fabs(bx+sx*hit-projected[0]/span)<0.0001f);
            assert(std::fabs(by+sy*hit-projected[2]/span)<0.0001f);
        }
    }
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
        if(elevation==300.0f) {
            // All upper-only horizon views are grazing. Fail open to the
            // original geometry instead of flashing an uncorrected atlas.
            assert(!underside.valid);
        } else {
            assert(underside.valid && underside.depth_shift2[2]==2.0f);
            for(unsigned k=0;k<3;++k)
                if(underside.blend.weights[k]>0.0f)
                    assert(impostor_view_direction(underside.blend.layers[k],8,true)[2]==0.0f);
        }
        auto full=make_impostor_billboard(below,{{-1,-1,-1}},{{1,1,1}},
                                      6,64,true,nullptr,true,false,true,true,true);
        assert(full.valid && full.depth_shift2[2]==2.0f);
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
    // A fully shown impostor packs 0.25 into the unused light-mode
    // fraction; the vertex shader decodes it as 100% coverage.
    assert(lit_record[15][0]==4 && lit_record[15][3]==2.25f);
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
