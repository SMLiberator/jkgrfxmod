#include "../renderer/gpu_particle_cloud.hpp"
#include "../renderer/native_particle_texture.hpp"
#include <cassert>
#include <cmath>
#include <limits>
using namespace jkgm;
static bool near(float a,float b) {return std::fabs(a-b)<0.0001f;}
int main() {
    auto a=sample_particle_shape(32,128,true,{},15,0);
    assert(near(a.width_scale,.25f) && near(a.height_scale,1.f) && a.roll==0.f);
    a=sample_particle_shape(128,32,true,{},15,0);
    assert(near(a.width_scale,1.f) && near(a.height_scale,.25f));
    a=sample_particle_shape(32,128,false,{},15,0);
    assert(a.width_scale==1.f && a.height_scale==1.f);
    a=sample_particle_shape(64,64,true,{},15,0);
    assert(a.width_scale==1.f && a.height_scale==1.f);
    particle_variation v{.5f,1.5f,-180.f,180.f};
    assert(valid_particle_variation(v));
    assert(!valid_particle_variation({2,1,0,0}));
    assert(!valid_particle_variation({0,1,0,0}));
    assert(!valid_particle_variation({1,9,0,0}));
    assert(!valid_particle_variation({1,1,10,-10}));
    assert(!valid_particle_variation({1,1,0,std::numeric_limits<float>::infinity()}));
    a=sample_particle_shape(32,128,true,v,42,0);
    auto b=sample_particle_shape(32,128,true,v,42,0);
    assert(a.width_scale==b.width_scale && a.height_scale==b.height_scale && a.roll==b.roll);
    assert(a.height_scale>=.5f && a.height_scale<=1.5f && near(a.width_scale/a.height_scale,.25f));
    assert(a.roll>=-180.f && a.roll<=180.f);
    b=sample_particle_shape(32,128,true,v,42,1);
    assert(b.height_scale!=a.height_scale && b.roll!=a.roll);
    b=sample_particle_shape(32,128,true,v,43,0);
    assert(b.height_scale!=a.height_scale && b.roll!=a.roll);
    for(unsigned i=0;i<256;++i) {
        auto c=sample_particle_shape(32,128,true,v,42,i);
        assert(c.height_scale>=.5f && c.height_scale<=1.5f);
        assert(c.roll>=-180.f && c.roll<=180.f);
    }
    particle_variation_registry registry;
    assert(registry.set(0x10000,42,v));
    assert(registry.get(0x10000,42).max_size==1.5f);
    assert(default_particle_variation(registry.get(0x10000,43)));
    assert(registry.set(0x10000,42,{}));
    assert(default_particle_variation(registry.get(0x10000,42)));
    assert(registry.set(0x10000,43,v));
    registry.clear();
    assert(default_particle_variation(registry.get(0x10000,43)));
    gpu_particle_dot d{};
    d.material=1;d.textured=true;d.radius=2;d.width=32;d.height=128;
    d.view_position={{10,5,20}};
    auto g=make_gpu_particle_cloud({d});
    assert(g && g->vertices.size()==4 && g->indices.size()==6);
    assert(g->groups.size()==1 && g->groups[0].bounds_min[0]==8.f);
    assert(g->groups[0].bounds_max[2]==22.f);
    assert(g->vertices[0].u==.5f && g->vertices[0].v==127.5f);
    d.shape=sample_particle_shape(d.width,d.height,true,{},0,0);
    g=make_gpu_particle_cloud({d});
    assert(g && near(g->groups[0].bounds_min[0],9.5f));
    assert(near(g->groups[0].bounds_max[0],10.5f));
    assert(near(g->groups[0].bounds_min[2],18.f));
    d.shape.roll=90.f;
    g=make_gpu_particle_cloud({d});
    assert(g && near(g->groups[0].bounds_min[0],8.f));
    assert(near(g->groups[0].bounds_max[0],12.f));
    assert(near(g->groups[0].bounds_min[2],19.5f));
    assert(near(g->groups[0].bounds_max[2],20.5f));
    assert(g->vertices[0].u==.5f && g->vertices[0].v==127.5f);
    d.shape={};d.textured=false;
    g=make_gpu_particle_cloud({d});
    assert(g && g->groups[0].solid_color && near(g->groups[0].bounds_min[0],10.f-2.f*std::sqrt(2.f)));
    d.shape=sample_particle_shape(1,1,false,{.5f,.5f,90,90},0,0);
    g=make_gpu_particle_cloud({d});
    assert(g && near(g->groups[0].bounds_max[0],11.f));
    particle_clip_vertex p[4]={{-2.8284271f,5,0},{0,5,-2},{2.8284271f,5,0},{0,5,2}};
    particle_clip_bounds bounds{};
    assert(particle_make_textured_square(p,4,bounds,.25f,1.f));
    assert(near(bounds.min_x,-.5f) && near(bounds.max_z,2.f));
    particle_texture_uv uv[4]{};
    assert(particle_texture_clipped_uvs(bounds,p,4,32,128,uv));
    assert(near(uv[0].u,.5f) && near(uv[0].v,127.5f));
    assert(near(uv[2].u,31.5f) && near(uv[2].v,.5f));
    particle_clip_vertex clipped[3]={{0,5,0},{.5f,5,0},{.5f,5,1}};
    assert(particle_texture_clipped_uvs(bounds,clipped,3,32,128,uv));
    assert(near(uv[0].u,16.f) && near(uv[0].v,64.f));
}
