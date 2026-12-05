#include "renderer/impostor_atlas.hpp"
#include <cassert>
#include <cmath>
using namespace jkgm;
int main() {
    assert(impostor_view_resolution(0.125f,256,256)==32U);
    assert(impostor_view_resolution(0.25f,256,256)==64U);
    assert(impostor_view_resolution(0.5f,256,256)==128U);
    assert(impostor_view_resolution(4.0f,256,256)==256U);
    assert(impostor_view_resolution(4.0f,256,200)==128U);
    assert(impostor_view_resolution(0.0f,256,256)==0U);
    assert(impostor_rgba8_bytes(256,8)==16777216ULL);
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
    gpu_3do_matrix34 view{{1,0,0,0,1,0,0,0,1,0,10,0}};
    auto b=make_impostor_billboard(view,{{-1,-1,-1}},{{1,1,1}},8,64);
    assert(b.valid && b.center[1]==10.0f);
    assert(std::fabs(impostor_dot(b.right,b.up))<0.0001f);
    assert(std::fabs(b.right[1])<0.0001f && std::fabs(b.up[1])<0.0001f);
    assert(b.layer==impostor_nearest_view({{0,-1,0}},8));
    view[9]=3.0f;
    auto moved=make_impostor_billboard(view,{{-1,-1,-1}},{{1,1,1}},8,64);
    assert(moved.valid && moved.center[0]==3.0f);
    view[0]=2.0f;
    auto scaled=make_impostor_billboard(view,{{-1,-1,-1}},{{1,1,1}},8,64);
    assert(scaled.valid);
    view[3]=0.4f;view[8]=0.5f;
    impostor_vec3 eye{};
    assert(impostor_local_eye(view,eye));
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
