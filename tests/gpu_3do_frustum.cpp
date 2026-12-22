#include "renderer/gpu_3do_frustum.hpp"
#include "renderer/reflection_probe_range.hpp"
#include <limits>
#include <cassert>
int main() {
    jkgm::gpu_3do_native_frustum f{};
    f.clip_far=1;f.near_plane=1;f.far_plane=100;
    f.far_top=1;f.bottom=-1;f.far_left=-1;f.right=1;
    assert(!jkgm::gpu_3do_sphere_outside(f,true,0,10,0,1));
    assert(jkgm::gpu_3do_sphere_outside(f,true,0,-10,0,1));
    assert(jkgm::gpu_3do_sphere_outside(f,true,0,110,0,1));
    assert(jkgm::gpu_3do_sphere_outside(f,true,100,10,0,1));
    assert(jkgm::gpu_3do_sphere_outside(f,true,-100,10,0,1));
    assert(jkgm::gpu_3do_sphere_outside(f,true,0,10,100,1));
    assert(jkgm::gpu_3do_sphere_outside(f,true,0,10,-100,1));
    assert(!jkgm::gpu_3do_sphere_outside(f,true,10,10,0,1));
    assert(!jkgm::gpu_3do_sphere_outside(f,true,0,100,0,2));
    assert(!jkgm::gpu_3do_sphere_outside(f,true,0,110,0,20));
    // A large model can intersect the view while its *individual draw
    // batches* lie completely offscreen. Reject a batch only if all
    // corners are outside the same native frustum plane.
    jkgm::gpu_3do_matrix34 id{{1,0,0,0,1,0,0,0,1,0,0,0}};
    auto bounds_out=[&](std::array<float,3> lo,std::array<float,3> hi,
                        jkgm::gpu_3do_matrix34 const &m) {
        return jkgm::gpu_3do_batch_outside_frustum(f,m,lo,hi);
    };
    assert(!bounds_out({{-1,8,-1}},{{1,12,1}},id));
    assert(bounds_out({{20,8,-1}},{{24,12,1}},id)); // right
    assert(bounds_out({{-24,8,-1}},{{-20,12,1}},id)); // left
    assert(bounds_out({{-1,8,20}},{{1,12,24}},id)); // top
    assert(bounds_out({{-1,8,-24}},{{1,12,-20}},id)); // bottom
    assert(bounds_out({{-1,-10,-1}},{{1,-4,1}},id)); // behind
    assert(bounds_out({{-1,120,-1}},{{1,125,1}},id)); // beyond far
    assert(!bounds_out({{9,8,-1}},{{12,12,1}},id)); // partly visible
    auto moved=id; moved[9]=-20; // shift geometry left in view
    assert(bounds_out({{-1,8,-1}},{{1,12,1}},moved));
    auto mirror=id; mirror[0]=-1;
    assert(!bounds_out({{-1,8,-1}},{{1,12,1}},mirror));
    auto stretched=id;stretched[0]=25;
    assert(!bounds_out({{-1,8,-1}},{{1,12,1}},stretched));
    bool inside=false;
    assert(!jkgm::gpu_3do_batch_outside_frustum(f,id,{{-1,8,-1}},{{1,12,1}},&inside) && inside);
    assert(!jkgm::gpu_3do_batch_outside_frustum(f,id,{{9,8,-1}},{{12,12,1}},&inside) && !inside);
    assert(jkgm::gpu_3do_batch_outside_frustum(f,id,{{20,8,-1}},{{24,12,1}},&inside) && !inside);
    assert(!jkgm::gpu_3do_batch_outside_frustum(f,id,{{-1,1,-1}},{{1,3,1}},&inside) && !inside);
    assert(!jkgm::gpu_3do_batch_outside_frustum(f,id,{{-1,98,-1}},{{1,100,1}},&inside) && !inside);
    assert(!jkgm::gpu_3do_batch_outside_frustum(f,mirror,{{-1,8,-1}},{{1,12,1}},&inside) && inside);
    assert(!jkgm::gpu_3do_batch_outside_frustum(f,stretched,{{-1,8,-1}},{{1,12,1}},&inside) && !inside);
    f.clip_far=0;
    assert(!jkgm::gpu_3do_batch_outside_frustum(f,id,{{-1,120,-1}},{{1,125,1}},&inside) && inside);
    assert(!jkgm::gpu_3do_batch_outside_frustum(f,id,{{2,8,-1}},{{1,12,1}},&inside) && !inside);
    using jkgm::radial_range;
    using jkgm::classify_radial_bounds;
    using jkgm::classify_radial_sphere;
    std::array<float,3> const origin{{0,0,0}};
    assert(classify_radial_sphere({{0,5,0}},1,origin,10)==radial_range::inside);
    assert(classify_radial_sphere({{0,10,0}},1,origin,10)==radial_range::intersecting);
    assert(classify_radial_sphere({{0,12,0}},1,origin,10)==radial_range::outside);
    assert(classify_radial_sphere({{0,9,0}},1,origin,10)==radial_range::intersecting);
    assert(classify_radial_sphere({{0,11,0}},1,origin,10)==radial_range::intersecting);
    assert(classify_radial_sphere(origin,20,origin,10)==radial_range::intersecting);
    assert(classify_radial_sphere({{0,12,0}},0,origin,10)==radial_range::intersecting);
    assert(classify_radial_sphere({{0,12,0}},1,origin,0)==radial_range::intersecting);
    // Translated camera and an object beyond radial distance but inside
    // the planar depth threshold.
    assert(classify_radial_sphere({{100,105,0}},1,{{100,100,0}},10)==radial_range::inside);
    assert(classify_radial_sphere({{8,8,0}},1,origin,10)==radial_range::outside);
    assert(classify_radial_bounds(id,{{-1,3,-1}},{{1,5,1}},10)==radial_range::inside);
    assert(classify_radial_bounds(id,{{-1,9,-1}},{{1,12,1}},10)==radial_range::intersecting);
    assert(classify_radial_bounds(id,{{-1,12,-1}},{{1,13,1}},10)==radial_range::outside);
    assert(classify_radial_bounds(id,{{8,8,-1}},{{9,9,1}},10)==radial_range::outside);
    assert(classify_radial_bounds(id,{{-20,-20,-20}},{{20,20,20}},10)==radial_range::intersecting);
    assert(classify_radial_bounds(id,{{0,10,0}},{{0,10,0}},10)==radial_range::intersecting);
    assert(classify_radial_bounds(id,{{2,0,0}},{{1,0,0}},10)==radial_range::intersecting);
    assert(classify_radial_bounds(id,{{-1,12,-1}},{{1,13,1}},0)==radial_range::intersecting);
    auto translated=id;translated[10]=8;
    assert(classify_radial_bounds(translated,{{-1,3,-1}},{{1,5,1}},10)==radial_range::outside);
    auto rotated=id;rotated[0]=0;rotated[1]=1;rotated[3]=-1;rotated[4]=0;
    assert(classify_radial_bounds(rotated,{{-1,3,-1}},{{1,5,1}},10)==radial_range::inside);
    assert(classify_radial_bounds(rotated,{{-1,12,-1}},{{1,13,1}},10)==radial_range::outside);
    auto bad=id;bad[9]=std::numeric_limits<float>::quiet_NaN();
    assert(classify_radial_bounds(bad,{{-1,12,-1}},{{1,13,1}},10)==radial_range::intersecting);
    assert(classify_radial_sphere({{bad[9],0,0}},1,origin,10)==radial_range::intersecting);
    using jkgm::classify_radial_world_bounds;
    assert(classify_radial_world_bounds({{99,103,-1}},{{101,105,1}},{{100,100,0}},10)==radial_range::inside);
    assert(classify_radial_world_bounds({{99,109,-1}},{{101,112,1}},{{100,100,0}},10)==radial_range::intersecting);
    assert(classify_radial_world_bounds({{108,108,-1}},{{109,109,1}},{{100,100,0}},10)==radial_range::outside);
    assert(classify_radial_world_bounds({{-20,-20,-20}},{{20,20,20}},origin,10)==radial_range::intersecting);
    assert(classify_radial_world_bounds({{0,10,0}},{{0,10,0}},origin,10)==radial_range::intersecting);
    assert(classify_radial_world_bounds({{0,12,0}},{{0,13,0}},origin,0)==radial_range::intersecting);
    assert(classify_radial_world_bounds({{0,12,0}},{{0,13,0}},{{bad[9],0,0}},10)==radial_range::intersecting);
    // A large source coordinate gets an outward roundoff margin.
    assert(classify_radial_world_bounds({{0,0,100012}},{{1,1,100013}},{{0,0,100000}},10)==radial_range::intersecting);
    assert(jkgm::reflection_probe_sphere_outside_range({{0,12,0}},1,origin,10));
    assert(!jkgm::reflection_probe_sphere_outside_range({{0,11,0}},1,origin,10));
    // Stage 3: the depth interval is conservative for every visible ray,
    // including both frustum corners on wide and portrait viewports.
    auto depth=jkgm::make_radial_depth_limits(10.0f,1.0f,2.0f);
    assert(depth.enabled() && depth.accept<10.0f/1.5f && depth.reject>10.0f);
    bool depth_decided=false;
    // A box may extend outside the sphere offscreen, yet every visible
    // fragment of its shallow portion is still inside.
    assert(classify_radial_bounds(id,{{-20,3,-20}},{{20,5,20}},10,
        &depth,&depth_decided)==radial_range::inside && depth_decided);
    assert(classify_radial_bounds(id,{{-2,11,-2}},{{2,12,2}},10,
        &depth,&depth_decided)==radial_range::outside && depth_decided);
    assert(classify_radial_bounds(id,{{8,8,-1}},{{9,9,1}},10,
        &depth,&depth_decided)==radial_range::outside && !depth_decided);
    assert(classify_radial_bounds(id,{{0,10,0}},{{0,10,0}},10,
        &depth,&depth_decided)==radial_range::intersecting && !depth_decided);
    assert(classify_radial_bounds(bad,{{0,12,0}},{{0,13,0}},10,
        &depth,&depth_decided)==radial_range::intersecting && !depth_decided);
    for(float h:{0.2f,0.7f,1.0f,2.0f})
        for(float aspect:{0.5f,1.0f,1.7778f,3.0f}) {
            auto const limits=jkgm::make_radial_depth_limits(10,h,aspect);
            auto const params=limits.shader_parameters(10);
            assert(limits.enabled() && params[0]==100.0f && params[1]>params[2]);
            for(int z=1;z<=1500;++z) {
                float const y=float(z)*0.01f;
                for(float x_ratio:{0.0f,0.5f,1.0f})
                    for(float z_ratio:{0.0f,0.5f,1.0f}) {
                        float const x=y*h*x_ratio,v=y*h/aspect*z_ratio;
                        bool const radial=x*x+y*y+v*v>params[0];
                        float const inv=1.0f/y;
                        bool const fast=inv<params[2] ||
                            (inv<params[1] && radial);
                        assert(fast==radial);
                    }
            }
        }
    auto const world_depth=jkgm::make_radial_world_depth_limits(10,1,2,id,origin);
    assert(world_depth.enabled() && world_depth.accept<=depth.accept);
    assert(!jkgm::make_radial_world_depth_limits(10,1,2,stretched,origin).enabled());
    assert(!jkgm::make_radial_depth_limits(10,1,0).enabled());
    assert(!jkgm::make_radial_depth_limits(0,1,2).enabled());
    assert((jkgm::radial_depth_limits{}.shader_parameters(10)==
        std::array<float,3>{{100,0,0}}));
    return 0;
}
