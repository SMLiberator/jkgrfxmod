#include <limits>
#include "renderer/cube_reflection_camera.hpp"
#include "renderer/reflection_probe_range.hpp"
#include <cassert>
#include <cmath>

int main() {
    auto const cube_view=jkgm::planar_camera_native_view(
        jkgm::make_cube_reflection_camera({{0.0f,0.0f,0.0f}},4U));
    std::array<float,3> const origin{{0.0f,0.0f,0.0f}};
    assert(jkgm::reflection_probe_sphere_outside_range(
        {{110.0f,0.0f,0.0f}},2.0f,origin,100.0f));
    assert(!jkgm::reflection_probe_sphere_outside_range(
        {{100.0f,0.0f,0.0f}},2.0f,origin,100.0f));
    // COG range is an independent cap; skybox and unknown owners
    // fail open while actual world surfaces never enter this Thing policy.
    assert(jkgm::get_render_distance()==0.0f);
    assert(jkgm::set_render_distance(12.0f));
    assert(jkgm::get_render_distance()==12.0f);
    assert(jkgm::render_distance_for_thing(12.0f,true,0x20U)==0.0f);
    assert(jkgm::render_distance_for_thing(12.0f,false,0U)==0.0f);
    assert(jkgm::shared_render_distance_limit(8.0f,12.0f,true,0U)==8.0f);
    assert(jkgm::shared_render_distance_limit(8.0f,4.0f,true,0U)==4.0f);
    assert(jkgm::shared_render_distance_limit(0.0f,4.0f,true,0U)==4.0f);
    assert(jkgm::shared_render_distance_limit(8.0f,4.0f,true,0x8U)==4.0f);
    assert(jkgm::shared_render_distance_limit(8.0f,4.0f,true,0x20U)==0.0f);
    assert(jkgm::shared_render_distance_limit(8.0f,4.0f,false,0U)==0.0f);
    assert(jkgm::shared_render_distance_limit(8.0f,0.0f,true,0x8U)==0.0f);
    assert(jkgm::set_render_distance(-1.0f) && jkgm::get_render_distance()==0.0f);
    assert(!jkgm::set_render_distance(std::numeric_limits<float>::infinity()));
    assert(jkgm::get_render_distance()==0.0f);
    assert((jkgm::fog_void_color({{1.0f,0.5f,0.25f}},{{0,100,0.5f}},true)
        ==std::array<float,3>{{0.5f,0.25f,0.125f}}));
    assert((jkgm::fog_void_color({{1.0f,0.5f,0.25f}},{{0,100,0.5f}},false)
        ==std::array<float,3>{{0,0,0}}));
    // Shared local budget exempts LEVELGEO; the COG cap does not.
    // Dedicated Cube uses its local radius, and one-shot EnvMap is unrestricted.
    assert(jkgm::reflection_probe_capture_distance_limit(
        6,false,false,64.0f)==64.0f);
    assert(jkgm::reflection_probe_capture_distance_limit(
        6,false,false,128.0f)==128.0f);
    assert(jkgm::reflection_probe_capture_distance_limit(
        7,false,true,64.0f)==64.0f);
    assert(jkgm::reflection_probe_thing_distance_limit(
        4.0f,true,true,0x8U)==0.0f);
    assert(jkgm::reflection_probe_thing_distance_limit(
        4.0f,true,true,0U)==4.0f);
    assert(jkgm::reflection_probe_thing_distance_limit(
        4.0f,true,false,0U)==0.0f);
    assert(jkgm::reflection_probe_thing_distance_limit(
        4.0f,false,true,0x8U)==4.0f);
    assert(jkgm::reflection_probe_capture_distance_limit(
        6,true,false,64.0f)==0.0f);
    assert(jkgm::reflection_probe_capture_distance_limit(
        4,false,false,64.0f)==0.0f);
    assert(jkgm::reflection_probe_capture_distance_limit(
        6,false,false,0.0f)==0.0f);
    assert(jkgm::reflection_capture_world_distance_limit(64,20,true,false)==20);
    assert(jkgm::reflection_capture_world_distance_limit(64,0,true,false)==0);
    assert(jkgm::reflection_capture_world_distance_limit(64,20,false,false)==64);
    assert(jkgm::reflection_capture_world_distance_limit(64,20,false,true)==0);
    assert(jkgm::reflection_probe_thing_distance_limit(64,false,true,0x20U)==0);
    assert(jkgm::shared_render_distance_limit(64,0,true,0x20U)==0);
    // Range culling uses radial bounds and is disabled only for global
    // captures, exempt Shared owners and explicit unlimited modes.
    assert(jkgm::reflection_probe_bounds_outside_range(
        cube_view,{{200.0f,0.0f,0.0f}},{{202.0f,1.0f,1.0f}},64.0f));
    assert(!jkgm::reflection_probe_bounds_outside_range(
        cube_view,{{61.0f,0.0f,0.0f}},{{65.0f,1.0f,1.0f}},64.0f));
    assert(!jkgm::reflection_probe_bounds_outside_range(
        cube_view,{{200.0f,0.0f,0.0f}},{{202.0f,1.0f,1.0f}},0.0f));
    assert(!jkgm::reflection_probe_bounds_outside_range(
        cube_view,{{5.0f,0.0f,0.0f}},{{4.0f,1.0f,1.0f}},64.0f));
    // Six orthogonal 90-degree cube views must cover every axis and map
    // the direction to its corresponding face center.
    std::array<std::array<float,3>,6> const axes{{
        {{ 1.0f, 0.0f, 0.0f}}, {{-1.0f, 0.0f, 0.0f}},
        {{ 0.0f, 1.0f, 0.0f}}, {{ 0.0f,-1.0f, 0.0f}},
        {{ 0.0f, 0.0f, 1.0f}}, {{ 0.0f, 0.0f,-1.0f}}
    }};
    for(unsigned face=0;face<6U;++face) {
        auto const cube=jkgm::make_cube_reflection_camera(
            {{0.0f,0.0f,0.0f}},face);
        assert(cube.valid && cube.fov==90.0f);
        assert(jkgm::engine_camera_detail::dot(cube.forward,axes[face])>0.9999f);
        assert(std::fabs(jkgm::engine_camera_detail::dot(
            cube.forward,cube.right))<0.00001f);
        assert(std::fabs(jkgm::engine_camera_detail::dot(
            cube.forward,cube.up))<0.00001f);
        auto const sample=jkgm::project_cube_reflection_direction(
            {{0.0f,0.0f,0.0f}},axes[face]);
        assert(sample.covered && sample.face==face);
        assert(std::fabs(sample.uv[0]-0.5f)<1.e-4f);
        assert(std::fabs(sample.uv[1]-0.5f)<1.e-4f);
    }
    // No arbitrary direction is dropped, including corner and rim rays.
    for(auto const &direction:std::array<std::array<float,3>,4>{{
        {{1.0f,1.0f,1.0f}}, {{-1.0f,1.0f,-1.0f}},
        {{0.01f,-4.0f,3.0f}}, {{100.0f,1.0f,0.001f}}
    }}) {
        auto const sample=jkgm::project_cube_reflection_direction(
            {{0.0f,0.0f,0.0f}},direction);
        assert(sample.covered && sample.face<6U);
        assert(sample.uv[0]>=0.0f && sample.uv[0]<=1.0f);
        assert(sample.uv[1]>=0.0f && sample.uv[1]<=1.0f);
    }
    assert(!jkgm::project_cube_reflection_direction(
        {{0.0f,0.0f,0.0f}},{{0.0f,0.0f,0.0f}}).covered);
    assert(!jkgm::make_cube_reflection_camera(
        {{0.0f,0.0f,0.0f}},6U).valid);
    // Every cube face uses the same native 90-degree cutoff interval.
    auto const limits=jkgm::make_radial_depth_limits(10,1,1);
    auto const params=limits.shader_parameters(10);
    assert(limits.enabled());
    for(unsigned face=0;face<6;++face) {
        auto const cube=jkgm::make_cube_reflection_camera(origin,face);
        auto const view=jkgm::planar_camera_native_view(cube);
        for(int i=1;i<=1500;++i) {
            float const y=i*0.01f;
            for(float h:{0.0f,0.5f,1.0f})
                for(float v:{0.0f,0.5f,1.0f}) {
                    std::array<float,3> point{};
                    for(unsigned axis=0;axis<3;++axis)
                        point[axis]=y*(cube.forward[axis]+h*cube.right[axis]+v*cube.up[axis]);
                    auto const q=jkgm::gpu_3do_native_transform_point(view,point);
                    float const d2=q[0]*q[0]+q[1]*q[1]+q[2]*q[2];
                    float const inv=1.0f/q[1];
                    bool const discard=inv<params[2] ||
                        (inv<params[1] && d2>params[0]);
                    assert(discard==(d2>params[0]));
                }
        }
    }
    return 0;
}
