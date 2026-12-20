#include "../renderer/gpu_particle_cloud.hpp"
#include "../renderer/native_particle_texture.hpp"
#include "../renderer/sprite_instance_info.hpp"
#include <cassert>
#include <cmath>
#include <cstring>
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
    // Flag values leave native 0..0x40 unchanged and range overrides are
    // independently inherited, including an explicitly authored zero.
    static_assert(particle_extension_mask==0x3f80U);
    static_assert(particle_smooth_curve==0x100U);
    assert((particle_extension_mask&0x7fU)==0U);
    particle_parameters params{};
    assert(default_particle_variation(particle_flag_variation(0U,params)));
    assert(default_particle_variation(particle_flag_variation(particle_animated_roll,params)));
    assert(default_particle_variation(particle_flag_variation(0x40U,params)));
    assert(default_particle_variation(particle_flag_variation(0x100U,params)));
    assert(params.opacity_curve.identity() && params.scale_curve.identity());
    assert(!params.curves_vary() && params.curve_peak==.5f && params.curve_tension==0.f);
    assert(parse_particle_parameter("0.4",particle_parameter::size,params));
    assert(parse_particle_parameter("120 ",particle_parameter::roll,params));
    assert(parse_particle_parameter("0.06",particle_parameter::stretch,params));
    assert(parse_particle_parameter("5",particle_parameter::limit,params));
    assert(parse_particle_parameter("(0.8/0.5/0.2)",particle_parameter::opacity_curve,params));
    assert(parse_particle_parameter("(1/2/3)",particle_parameter::scale_curve,params));
    assert(parse_particle_parameter("0.2",particle_parameter::curve_peak,params));
    assert(parse_particle_parameter("0.3",particle_parameter::curve_tension,params));
    assert(!parse_particle_parameter("(1/0/9)",particle_parameter::scale_curve,params));
    assert(!parse_particle_parameter("(1/2/0)",particle_parameter::opacity_curve,params));
    assert(!parse_particle_parameter("(1/0)",particle_parameter::opacity_curve,params));
    assert(!parse_particle_parameter("(1/nan/1)",particle_parameter::scale_curve,params));
    assert(!parse_particle_parameter("(1/0/1)junk",particle_parameter::scale_curve,params));
    assert(!parse_particle_parameter("1",particle_parameter::opacity_curve,params));
    assert(!parse_particle_parameter("0",particle_parameter::curve_peak,params));
    assert(!parse_particle_parameter("1",particle_parameter::curve_peak,params));
    assert(!parse_particle_parameter("nan",particle_parameter::curve_peak,params));
    assert(!parse_particle_parameter("-0.1",particle_parameter::curve_tension,params));
    assert(!parse_particle_parameter("1.1",particle_parameter::curve_tension,params));
    assert(near(params.opacity_curve.start,.8f) && near(params.opacity_curve.middle,.5f) &&
           near(params.opacity_curve.end,.2f) && params.scale_curve.end==3.f &&
           near(params.curve_peak,.2f) && near(params.curve_tension,.3f));
    auto vflags=particle_flag_variation(0U,params);
    assert(near(vflags.min_size,.6f) && near(vflags.max_size,1.4f));
    assert(vflags.min_roll==-120.f && vflags.max_roll==120.f);
    vflags=particle_flag_variation(particle_animated_roll,params);
    assert(vflags.min_roll==-180.f && vflags.max_roll==180.f);
    vflags=particle_flag_variation(particle_animated_roll|particle_velocity_axis,params);
    assert(vflags.min_roll==0.f && vflags.max_roll==0.f);
    // Individual angular speeds are reproducible and independent of angle.
    auto speed=particle_roll_delta(particle_animated_roll,params,1.f,42,3);
    assert(std::abs(speed)<=120.f);
    assert(near(particle_roll_delta(particle_animated_roll,params,2.f,42,3),speed*2.f));
    assert(speed!=particle_roll_delta(particle_animated_roll,params,1.f,42,4));
    assert(speed!=particle_roll_delta(particle_animated_roll,params,1.f,43,3));
    assert(particle_roll_delta(particle_animated_roll,params,0.f,42,3)==0.f);
    assert(particle_roll_delta(0U,params,1.f,42,3)==0.f);
    assert(particle_roll_delta(particle_animated_roll|particle_velocity_axis,params,1.f,42,3)==0.f);
    assert(particle_roll_delta(particle_animated_roll,{},1.f,42,3)==0.f);
    assert(std::isfinite(particle_roll_delta(particle_animated_roll,params,1e20f,42,3)));
    auto beginning=sample_particle_modifiers(params,0.f,0U);
    assert(near(beginning.opacity,.8f) && near(beginning.scale,1.f));
    auto mid=sample_particle_modifiers(params,.2f,0U);
    assert(near(mid.opacity,.5f) && near(mid.scale,2.f));
    auto early=sample_particle_modifiers(params,.1f,0U);
    assert(near(early.opacity,.65f) && near(early.scale,1.5f));
    auto late=sample_particle_modifiers(params,.6f,0U);
    assert(near(late.opacity,.35f) && near(late.scale,2.5f));
    auto end=sample_particle_modifiers(params,1.f,particle_smooth_curve);
    assert(near(end.opacity,.2f) && near(end.scale,3.f));
    // Independent curve overrides and individual shape controls inherit.
    particle_parameters reset_curves{};
    assert(parse_particle_parameter(" (1 / 1 / 1) ",particle_parameter::opacity_curve,reset_curves));
    assert(reset_curves.set(particle_parameter::curve_tension,0.f));
    reset_curves.inherit_missing(params);
    assert(reset_curves.opacity_curve.identity() && reset_curves.scale_curve.end==3.f &&
           near(reset_curves.curve_peak,.2f) && reset_curves.curve_tension==0.f);
    particle_parameters zero{};
    assert(zero.set_curve(particle_parameter::opacity_curve,{0,1,0}));
    assert(zero.set_curve(particle_parameter::scale_curve,{0,1,0}));
    auto start_zero=sample_particle_modifiers(zero,0.f,0U);
    auto end_zero=sample_particle_modifiers(zero,1.f,particle_smooth_curve);
    assert(start_zero.opacity==0.f && start_zero.scale==0.f);
    assert(end_zero.opacity==0.f && end_zero.scale==0.f);
    // Unevenly spaced keys: a linear ramp stays linear at tension=0.
    particle_curve line{0,2,8};
    assert(near(sample_particle_curve(line,.125f,.25f,0.f,true),1.f));
    assert(near(sample_particle_curve(line,.625f,.25f,0.f,true),5.f));
    // Zero tangents at tension=1 give smoothstep, and tension is ignored
    // for the linear flag mode.
    particle_curve peak{0,1,0};
    assert(near(sample_particle_curve(peak,.125f,.5f,1.f,true),.15625f));
    assert(near(sample_particle_curve(peak,.125f,.5f,0.f,false),.25f));
    assert(near(sample_particle_curve(peak,.125f,.5f,1.f,false),.25f));
    // Monotonicity and no overshoot for rising/falling/turning/flat curves,
    // including short segments and all representative tension settings.
    for(particle_curve c: {particle_curve{0,1,8},{8,1,0},{0,8,0},
                          {8,0,8},{1,1,8},{8,1,1},{2,2,2}})
        for(float x: {.0001f,.05f,.5f,.9f,.9999f})
            for(float k: {0.f,.2f,.5f,1.f}) {
                assert(sample_particle_curve(c,0.f,x,k,true)==c.start);
                assert(sample_particle_curve(c,x,x,k,true)==c.middle);
                assert(sample_particle_curve(c,1.f,x,k,true)==c.end);
                for(unsigned segment=0;segment<2;++segment) {
                    float const t0=segment?x:0.f,t1=segment?1.f:x;
                    float const a=segment?c.middle:c.start,b=segment?c.end:c.middle;
                    float previous=a;
                    for(unsigned i=1;i<=100;++i) {
                        float const t=(i==100)?t1:t0+(t1-t0)*float(i)/100.f;
                        float const v=sample_particle_curve(c,t,x,k,true);
                        assert(std::isfinite(v) && v>=std::min(a,b)-1e-5f &&
                               v<=std::max(a,b)+1e-5f);
                        assert(a<=b?v>=previous-1e-5f:v<=previous+1e-5f);
                        previous=v;
                    }
                }
            }
    // Shared nonzero midpoint derivative for monotonic curves; turning
    // points have zero derivative. Check both sides with unequal spacing.
    for(particle_curve c: {particle_curve{0,2,3},{3,2,0},{0,2,0}}) {
        float const x=.2f,eps=.0001f;
        float const l=(c.middle-sample_particle_curve(c,x-eps,x,0.f,true))/eps;
        float const r=(sample_particle_curve(c,x+eps,x,0.f,true)-c.middle)/eps;
        assert(std::abs(l-r)<.04f);
        if(c.start==c.end)assert(std::abs(l)<.04f && std::abs(r)<.04f);
        else assert(std::abs(l)>1.f);
    }
    // COG opacity remains independent of the curve and uses the existing
    // signature-keyed timing registry. Multiplication never changes scale.
    assert(thing_opacity_supported_type(11U,5U));
    assert(thing_opacity_supported_type(2U,1U));
    assert(!thing_opacity_supported_type(2U,5U));
    assert(!thing_opacity_supported_type(11U,3U));
    assert(!thing_opacity_supported_type(0U,1U));
    thing_opacity_registry opacities;
    int thing=0;
    assert(opacities.set(&thing,42,0.f,false,1000,2.f));
    float const cog=opacities.sample(&thing,42,2000).opacity;
    assert(near(cog,.5f));
    auto combined=sample_particle_modifiers(params,.2f,particle_smooth_curve,cog);
    assert(near(combined.opacity,.25f) && near(combined.scale,2.f));
    combined=sample_particle_modifiers(params,.2f,particle_smooth_curve,
        opacities.sample(&thing,42,3000).opacity);
    assert(combined.opacity==0.f && near(combined.scale,2.f));
    combined=sample_particle_modifiers(params,.2f,particle_smooth_curve,
        opacities.sample(&thing,43,3000).opacity);
    assert(near(combined.opacity,.5f));
    // No secondary timer: a first view late in the lifetime still gets the
    // right value; permanent clouds keep the initial scale/opacity.
    auto life=resolve_particle_lifetime(1.f,3000U,64U,64U);
    assert(life.age==1.f && near(life.progress,.25f));
    life=resolve_particle_lifetime(2.f,0U,64U,64U);
    assert(life.age==2.f && life.progress==0.f);
    life=resolve_particle_lifetime(4.f,200U,64U,60U);
    assert(life.progress==1.f);
    life=resolve_particle_lifetime(4.5f,175U,64U,48U);
    assert(life.progress==1.f);
    life=resolve_particle_lifetime(std::numeric_limits<float>::quiet_NaN(),1500,64,64);
    assert(life.age==0.f && life.progress==0.f);
    assert(!parse_particle_parameter("nan",particle_parameter::stretch,params));
    assert(!parse_particle_parameter("0.2junk",particle_parameter::size,params));
    assert(!parse_particle_parameter("-1",particle_parameter::roll,params));
    assert(!parse_particle_parameter("0",particle_parameter::limit,params));
    assert(!parse_particle_parameter("1.1",particle_parameter::size,params));
    particle_parameters child{};
    assert(child.set(particle_parameter::stretch,0.f));
    child.inherit_missing(params);
    assert(near(child.size_range,.4f) && child.roll_range==120.f &&
           child.stretch==0.f && child.stretch_limit==5.f &&
           child.scale_curve.end==3.f && near(child.opacity_curve.middle,.5f) &&
           near(child.curve_peak,.2f) && near(child.curve_tension,.3f) &&
           child.authored==particle_parameters::all);
    particle_parameter_registry parameter_registry;
    parameter_registry.prepare_world(0x20000,true);
    assert(parameter_registry.set(0x30000,0,params,true,true));
    parameter_registry.prepare_world(0x40000);
    assert(parameter_registry.set(0x50000,21,child));
    particle_parameters loaded{};
    assert(parameter_registry.get(0x50000,21,loaded) && loaded.stretch==0.f);
    assert(!parameter_registry.get(0x50000,22,loaded));
    parameter_registry.prepare_world(0x60000);
    assert(!parameter_registry.get(0x50000,21,loaded));
    assert(parameter_registry.get(0x30000,0,loaded) && near(loaded.stretch,.06f));
    parameter_registry.prepare_world(0x70000,true);
    assert(parameter_registry.empty());
    // Exercise the same verified native field reader through an artificial
    // Thing image, including physics, path, stationary and invalid reads.
    std::array<unsigned char,0x200> native{};
    constexpr uintptr_t fake_owner=0x10000;
    auto put=[&](size_t offset,auto const &value) {
        std::memcpy(native.data()+offset,&value,sizeof(value));
    };
    auto read=[&](uintptr_t address,void *out,size_t count) {
        if(address<fake_owner || address-fake_owner>native.size() ||
           count>native.size()-(address-fake_owner))return false;
        std::memcpy(out,native.data()+(address-fake_owner),count);
        return true;
    };
    particle_lifetime_sample native_life{};
    put(0x15c,2.f);put(0x18,uint32_t(2000));put(0x134,uint32_t(64));
    assert(read_particle_native_lifetime(read,fake_owner,64,true,native_life));
    assert(native_life.age==2.f && near(native_life.progress,.5f));
    put(0x18,uint32_t(250));
    assert(read_particle_native_lifetime(read,fake_owner,60,true,native_life));
    assert(native_life.progress==1.f);
    assert(read_particle_native_lifetime(read,fake_owner,60,false,native_life));
    assert(native_life.age==2.f && native_life.progress==0.f);
    put(0x15c,std::numeric_limits<float>::infinity());
    assert(!read_particle_native_lifetime(read,fake_owner,64,true,native_life));
    assert(!read_particle_native_lifetime(read,fake_owner+0x200U,64,true,native_life));
    particle_native_motion native_motion{};
    put(0x10,uint32_t(1));put(0x1d4,std::array<float,3>{{2,3,4}});
    put(0x140,2.f);put(0x158,4.f);
    assert(read_particle_native_motion(read,fake_owner,1,native_motion));
    assert(native_motion.velocity[0]==2.f && native_motion.velocity[2]==4.f);
    assert(near(native_motion.expansion_per_scale,.5f));
    native_motion={};put(0x10,uint32_t(2));
    put(0x1e0,std::array<float,3>{{0,-1,0}});put(0x1f0,3.f);
    assert(read_particle_native_motion(read,fake_owner,0,native_motion));
    assert(native_motion.velocity[1]==-3.f && native_motion.expansion_per_scale==0.f);
    native_motion={};put(0x10,uint32_t(0));
    assert(read_particle_native_motion(read,fake_owner,1,native_motion));
    assert(native_motion.velocity[0]==0.f && near(native_motion.expansion_per_scale,.5f));
    native_motion={};put(0x158,std::numeric_limits<float>::quiet_NaN());
    assert(!read_particle_native_motion(read,fake_owner,1,native_motion));
    assert(!read_particle_native_motion(read,fake_owner+0x200,1,native_motion));
    // Translation in world units plus expansion of a scaled cloud.
    // View axes are rotated: world Y -> right, Z -> up.
    std::array<float,12> view{{0,-1,0, 1,0,0, 0,0,1, 100,200,300}};
    std::array<float,12> modelview{{0,-2,0, 2,0,0, 0,0,2, 100,200,300}};
    auto const translation=particle_project_thing_velocity(view,{{4,5,6}});
    auto vel=particle_projected_velocity(translation,modelview,{{1,2,3}},.5f);
    assert(near(vel[0],7.f) && near(vel[1],-5.f) && near(vel[2],9.f));
    vel=particle_projected_velocity(translation,modelview,{{1,2,3}},0.f);
    assert(near(vel[0],5.f) && near(vel[1],-4.f) && near(vel[2],6.f));
    // The shape is made from the real width/height before velocity is applied.
    // Unit radius 0.5, base dimensions 1x1, travel +X at 3u/s.
    particle_parameters motion{};
    assert(motion.set(particle_parameter::stretch,1.f));
    particle_shape shape{};
    assert(apply_particle_velocity_shape(shape,.5f,true,particle_velocity_axis,motion,{{3,0}}));
    assert(shape.velocity_aligned && shape.visible && near(shape.width_scale,3.f));
    assert(near(shape.center_shift,-1.f) && shape.height_scale==1.f);
    d.textured=true;d.radius=.5f;d.width=d.height=64;d.view_position={{0,5,0}};
    d.shape=shape;
    g=make_gpu_particle_cloud({d});
    assert(g && near(g->groups[0].bounds_min[0],-2.5f));
    assert(near(g->groups[0].bounds_max[0],.5f));
    assert(near(g->groups[0].bounds_min[2],-.5f));
    assert(near(g->groups[0].bounds_max[2],.5f));
    // Right texture edge (U max) points at the particle head.
    assert(near(g->vertices[1].x,.5f) && near(g->vertices[1].u,63.5f));
    shape={};
    assert(apply_particle_velocity_shape(shape,.5f,true,particle_velocity_axis,motion,{{0,3}}));
    d.shape=shape;g=make_gpu_particle_cloud({d});
    assert(g && near(g->groups[0].bounds_min[2],-2.5f));
    assert(near(g->groups[0].bounds_max[2],.5f));
    assert(near(g->vertices[1].z,.5f));
    shape={};
    assert(apply_particle_velocity_shape(shape,.5f,true,particle_velocity_axis,motion,{{-3,0}}));
    d.shape=shape;g=make_gpu_particle_cloud({d});
    assert(g && near(g->groups[0].bounds_min[0],-.5f));
    assert(near(g->groups[0].bounds_max[0],2.5f));
    shape={};
    assert(apply_particle_velocity_shape(shape,.5f,true,particle_velocity_axis,motion,{{.25f,0}}));
    assert(near(shape.width_scale,.25f) && shape.center_shift==0.f);
    shape={};
    assert(apply_particle_velocity_shape(shape,.5f,true,particle_velocity_axis,motion,{{0,0}}));
    assert(!shape.visible);
    shape={};
    assert(apply_particle_velocity_shape(shape,.5f,true,
        particle_velocity_axis|particle_minimum_length,motion,{{0,0}}));
    assert(shape.visible && shape.width_scale==1.f && shape.center_shift==0.f);
    shape={};
    assert(apply_particle_velocity_shape(shape,.5f,true,
        particle_velocity_axis|particle_minimum_length,motion,{{.25f,0}}));
    assert(shape.width_scale==1.f);
    shape={};
    assert(apply_particle_velocity_shape(shape,.5f,true,particle_velocity_axis,motion,{{1e6f,0}}));
    assert(near(shape.width_scale,8.f) && near(shape.center_shift,-3.5f));
    // A naturally elongated CEL preserves its short-axis head size.
    shape=sample_particle_shape(128,32,true,{},42,0);
    assert(apply_particle_velocity_shape(shape,.5f,true,particle_velocity_axis,motion,{{3,0}}));
    assert(near(shape.center_shift,-1.375f) && near(shape.height_scale,.25f));
    // Stretch=0 means pure orientation, no shift or width change.
    assert(motion.set(particle_parameter::stretch,0.f));
    shape=sample_particle_shape(128,32,true,{},42,0);
    shape.roll=50;
    assert(apply_particle_velocity_shape(shape,.5f,true,particle_velocity_axis,motion,{{0,2}}));
    assert(shape.width_scale==1.f && shape.center_shift==0.f && shape.roll==0.f);
    assert(near(shape.axis_x,0.f) && near(shape.axis_z,1.f));
    // Min-length alone has no effect.
    shape={};
    assert(apply_particle_velocity_shape(shape,.5f,true,particle_minimum_length,motion,{{0,2}}));
    assert(!shape.velocity_aligned && shape.width_scale==1.f);
    // Original solid-color diamond extent survives minimum-length clamping.
    assert(motion.set(particle_parameter::stretch,1.f));
    shape={};
    assert(apply_particle_velocity_shape(shape,.5f,false,
        particle_velocity_axis|particle_minimum_length,motion,{{0,0}}));
    assert(near(shape.width_scale,1.f) && near(shape.center_shift,(1.f-std::sqrt(2.f))*.5f));
    shape={};
    assert(!apply_particle_velocity_shape(shape,.5f,true,particle_velocity_axis,motion,
        {{std::numeric_limits<float>::infinity(),0}}));

    // All four authored head edges face +travel, preserve UV winding,
    // and have identical trailing extents for equivalent transposed CELs.
    assert(motion.set(particle_parameter::stretch,1.f));
    d.textured=true;d.radius=.5f;d.view_position={{0,5,0}};
    for(unsigned mode=0;mode<4;++mode) {
        bool const vertical=(mode&1U)!=0, inverted=(mode&2U)!=0;
        uint32_t const flags=particle_velocity_axis|
            (vertical?particle_vertical_axis:0U)|(inverted?particle_invert_axis:0U);
        d.width=vertical?32:128;d.height=vertical?128:32;
        shape=sample_particle_shape(d.width,d.height,true,{},42,0);
        assert(apply_particle_velocity_shape(shape,d.radius,true,flags,motion,{{3,0}}));
        assert(shape.vertical_axis==vertical && shape.inverted_axis==inverted);
        assert(near(vertical?shape.height_scale:shape.width_scale,3.f));
        assert(near(vertical?shape.width_scale:shape.height_scale,.25f));
        assert(near(shape.center_shift,-1.375f));
        d.shape=shape;g=make_gpu_particle_cloud({d});
        assert(g && near(g->groups[0].bounds_min[0],-2.875f));
        assert(near(g->groups[0].bounds_max[0],.125f));
        assert(near(g->groups[0].bounds_min[2],-.125f));
        assert(near(g->groups[0].bounds_max[2],.125f));
        assert(near(g->groups[0].centroid[0],-1.375f));
        for(auto const &v:g->vertices) {
            float const head_uv=vertical?v.v:v.u;
            // Texture top is V=.5, bottom is V=height-.5.
            float const expected_head=vertical?(inverted?127.5f:.5f):
                (inverted?.5f:127.5f);
            assert(near(v.x,near(head_uv,expected_head)?.125f:-2.875f));
        }
        auto const &a0=g->vertices[0],&a1=g->vertices[1],&a2=g->vertices[2];
        assert((a1.x-a0.x)*(a2.z-a0.z)-(a1.z-a0.z)*(a2.x-a0.x)>0.f);
        // Oblique velocity must rotate the entire trail, not just the head.
        shape=sample_particle_shape(d.width,d.height,true,{},42,0);
        assert(apply_particle_velocity_shape(shape,d.radius,true,flags,motion,{{0,-3}}));
        d.shape=shape;g=make_gpu_particle_cloud({d});
        assert(g && near(g->groups[0].bounds_min[2],-.125f));
        assert(near(g->groups[0].bounds_max[2],2.875f));
        assert(near(g->groups[0].centroid[2],1.375f));
        // Stationary, no minimum-length flag: skip.
        shape=sample_particle_shape(d.width,d.height,true,{},42,0);
        assert(apply_particle_velocity_shape(shape,d.radius,true,flags,motion,{{0,0}}));
        assert(!shape.visible);
        // Minimum-length flag protects the selected (not necessarily longest) axis.
        shape=sample_particle_shape(128,32,true,{},42,0);
        assert(apply_particle_velocity_shape(shape,d.radius,true,
            flags|particle_minimum_length,motion,{{0,0}}));
        assert(shape.visible && near(shape.width_scale,1.f) && near(shape.height_scale,.25f));
    }
    // Modifiers do nothing without velocity orientation.
    shape={};
    assert(apply_particle_velocity_shape(shape,.5f,true,
        particle_vertical_axis|particle_invert_axis,motion,{{3,0}}));
    assert(!shape.velocity_aligned && !shape.vertical_axis && !shape.inverted_axis);
    // A vertical stretched diamond retains its native wider transverse extent.
    shape={};
    assert(apply_particle_velocity_shape(shape,.5f,false,
        particle_velocity_axis|particle_vertical_axis,motion,{{3,0}}));
    assert(near(shape.width_scale,1.f) && near(shape.height_scale,3.f));
    assert(near(shape.center_shift,(std::sqrt(2.f)-3.f)*.5f));
    // Pure vertical+inverted orientation doesn't resize or move the pivot.
    assert(motion.set(particle_parameter::stretch,0.f));
    shape=sample_particle_shape(32,128,true,{},42,0);
    assert(apply_particle_velocity_shape(shape,.5f,true,
        particle_velocity_axis|particle_vertical_axis|particle_invert_axis,motion,{{1,0}}));
    assert(near(shape.width_scale,.25f) && near(shape.height_scale,1.f) &&
           shape.center_shift==0.f);


    // The 3D axis changes view depth and foreshortens naturally, rather
    // than using a projected speed and drawing an eye-facing plane.
    assert(motion.set(particle_parameter::stretch,1.f));
    shape={};
    auto const dir=particle_resolve_velocity({{0,3,4}});
    assert(near(float(dir.speed),5.f) && near(dir.y,.6f) && near(dir.z,.8f));
    assert(apply_particle_velocity_direction(shape,.5f,true,
        particle_velocity_axis,motion,dir));
    assert(near(shape.width_scale,5.f));
    d.width=d.height=64;d.shape=shape;d.view_position={{0,10,0}};
    g=make_gpu_particle_cloud({d});
    assert(g && near(g->groups[0].bounds_min[1],7.3f));
    assert(near(g->groups[0].bounds_max[1],10.3f));
    assert(near(g->groups[0].bounds_min[2],-3.6f));
    assert(near(g->groups[0].bounds_max[2],.4f));
    assert(near(g->groups[0].centroid[1],8.8f));
    auto const &p0=g->vertices[0],&p1=g->vertices[1],&p3=g->vertices[3];
    assert(near(p1.y-p0.y,3.f) && near(p1.z-p0.z,4.f));
    assert(near(std::hypot(p3.x-p0.x,p3.y-p0.y,p3.z-p0.z),1.f));
    assert(near(p0.ny*.6f+p0.nz*.8f,0.f));
    // Exactly on-axis: finite edge-on geometry, not a full-size billboard.
    shape={};
    assert(apply_particle_velocity_direction(shape,.5f,true,
        particle_velocity_axis,motion,particle_resolve_velocity({{0,3,0}})));
    d.shape=shape;g=make_gpu_particle_cloud({d});
    assert(g && near(g->groups[0].bounds_max[1]-g->groups[0].bounds_min[1],3.f));
    // Uniform-volume CDF, preserving restricted direction and inner radius.
    std::array<float,3> point{{.5f,0,0}};
    assert(redistribute_particle_point(point,0,1,false,123,0));
    assert(near(point[0],std::cbrt(.5f)) && point[1]==0.f && point[2]==0.f);
    point={{0,1.5f,0}};
    assert(redistribute_particle_point(point,1,2,false,123,0));
    assert(near(point[1],std::cbrt(4.5f)));
    point={{0,0,1}};
    assert(redistribute_particle_point(point,1,1,true,123,0));
    assert(near(std::hypot(point[0],point[1],point[2]),1.f));
    assert(!redistribute_particle_point(point,2,1,false,123,0));
    unsigned inner=0;double mean_z=0.;
    for(unsigned i=0;i<8192;++i) {
        float const radius=(float(i)+.5f)/8192.f;
        point={{radius,0,0}};
        assert(redistribute_particle_point(point,0,1,true,123,i));
        float const r=std::hypot(point[0],point[1],point[2]);
        if(r<.5f)++inner;
        mean_z+=point[2]/r;
    }
    assert(inner==1024U && std::abs(mean_z/8192.)<.035);
    // Replacement aspect is independent of original MAT UV normalization.
    d.width=d.height=32;d.shape=sample_particle_shape(256,64,true,{},42,0);
    g=make_gpu_particle_cloud({d});
    assert(g && near(g->groups[0].bounds_max[0]-g->groups[0].bounds_min[0],1.f));
    assert(near(g->groups[0].bounds_max[2]-g->groups[0].bounds_min[2],.25f));
    assert(near(g->vertices[1].u,31.5f) && near(g->vertices[1].v,31.5f));
    // Lifetime scale multiplies the complete visual, including a trailing
    // pivot, but leaves native points, UVs and ages untouched.
    d.shape={};
    assert(apply_particle_velocity_shape(d.shape,.5f,true,
        particle_velocity_axis,motion,{{3,0}}));
    auto const before=d.shape;
    apply_particle_fade_scale(d.shape,2.f);
    assert(near(d.shape.width_scale,before.width_scale*2.f) &&
           near(d.shape.height_scale,before.height_scale*2.f) &&
           near(d.shape.center_shift,before.center_shift*2.f));
    g=make_gpu_particle_cloud({d});
    assert(g);
    apply_particle_fade_scale(d.shape,0.f);
    assert(!d.shape.visible);
    // Largest legal COG size and fade scale must not reject the cloud.
    d.shape=sample_particle_shape(32,32,true,{8,8,0,0},42,0);
    apply_particle_fade_scale(d.shape,8.f);
    assert(make_gpu_particle_cloud({d}));
    // Reconstruct the shared procedural quad in cloud-local coordinates,
    // checking both native diamonds and textured rolled/stretched particles.
    for(bool textured:{false,true})for(unsigned flags:{0U,particle_velocity_axis,
        particle_velocity_axis|particle_vertical_axis|particle_invert_axis}) {
        d.textured=textured;d.radius=.5f;d.width=64;d.height=32;
        d.view_position={{.3f,4.f,-.7f}};
        d.shape=sample_particle_shape(d.width,d.height,textured,{},42,0);
        d.shape.roll=37.f;
        assert(apply_particle_velocity_direction(d.shape,d.radius,textured,flags,
            motion,particle_resolve_velocity({{1,2,3}})));
        auto expanded=make_gpu_particle_cloud({d});
        auto compact=make_gpu_particle_cloud({d},true);
        assert(expanded && compact && compact->procedural_sprite);
        assert(compact->vertices.empty() && compact->indices.empty());
        assert(compact->groups.size()==1 && compact->particle_quads.size()==1);
        assert(compact->groups[0].bounds_min==expanded->groups[0].bounds_min);
        assert(compact->groups[0].bounds_max==expanded->groups[0].bounds_max);
        assert(compact->groups[0].centroid==expanded->groups[0].centroid);
        auto const &packet=compact->particle_quads[0];
        auto const &a=packet.axes;
        float nx=a[1]*a[8]-a[2]*a[7],ny=a[2]*a[6]-a[0]*a[8],
              nz=a[0]*a[7]-a[1]*a[6];
        float const norm=std::sqrt(nx*nx+ny*ny+nz*nz);
        auto const &v0=expanded->vertices[0];
        assert(near(nx/norm,v0.nx) && near(ny/norm,v0.ny) && near(nz/norm,v0.nz));
        auto other=d;other.cel=2;other.view_position[1]+=1.f;
        auto multiple=make_gpu_particle_cloud({d,other},true);
        assert(multiple && multiple->groups.size()==2 &&
               multiple->particle_quads.size()==2);
        assert(multiple->groups[1].cel==2 && multiple->groups[1].offset==0U);
        for(unsigned k=0;k<4;++k) {
            float const x=(k==1||k==2)?1.f:-1.f,z=k>=2?1.f:-1.f;
            auto const &v=expanded->vertices[k];
            std::array<float,3> pos{};
            for(unsigned j=0;j<3;++j)
                pos[j]=packet.axes[9+j]+packet.axes[j]*x+packet.axes[6+j]*z;
            assert(near(pos[0],v.x) && near(pos[1],v.y) && near(pos[2],v.z));
            assert(near(packet.uv[x>0?1:0],v.u) && near(packet.uv[z>0?2:3],v.v));
            assert(packet.axes[3]==v.fax && packet.axes[4]==v.fay && packet.axes[5]==v.faz);
        }
    }
    particle_clip_vertex q[4]={{-2,5,0},{0,5,-1},{2,5,0},{0,5,1}};
    assert(particle_scale_native_quad(q,4,3.f));
    assert(near(q[0].x,-6.f) && near(q[1].z,-3.f) && q[0].y==5.f);
    assert(particle_make_textured_square(q,4,bounds,2.f,3.f));
    assert(near(bounds.max_x,6.f) && near(bounds.max_z,9.f));
}
