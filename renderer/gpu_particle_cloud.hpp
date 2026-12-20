#pragma once
// Immutable GPU submission snapshot of one native rdParticle cloud.
// JKGM emits camera-facing quads from a per-Thing vertex list. Reproduce
// those quads in GPU-owned geometry; no rdCache triangle submission needed.
#include "gpu_3do_preview.hpp"
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <memory>
#include <utility>
#include <vector>
#include <unordered_map>

namespace jkgm {
// Appearance overrides belong to generated type=particle Things, not the
// shared MAT or rdParticle resource. Keep native radius as the longest half-side.
struct particle_variation {
    float min_size=1.0f,max_size=1.0f;
    float min_roll=0.0f,max_roll=0.0f; // degrees
};
inline bool valid_particle_variation(particle_variation const &v) {
    return std::isfinite(v.min_size) && std::isfinite(v.max_size) &&
           std::isfinite(v.min_roll) && std::isfinite(v.max_roll) &&
           v.min_size>=0.01f && v.max_size<=8.0f && v.min_size<=v.max_size &&
           v.min_roll>=-36000.0f && v.max_roll<=36000.0f &&
           v.min_roll<=v.max_roll;
}
inline bool default_particle_variation(particle_variation const &v) {
    return v.min_size==1.f && v.max_size==1.f &&
           v.min_roll==0.f && v.max_roll==0.f;
}
class particle_variation_registry {
    struct entry { uint32_t signature; particle_variation variation; };
    std::unordered_map<uintptr_t,entry> entries;
public:
    bool set(uintptr_t thing,uint32_t signature,particle_variation const &v) {
        if(!thing || !valid_particle_variation(v))return false;
        if(default_particle_variation(v)) { entries.erase(thing);return true; }
        if(entries.size()>=65536U && entries.find(thing)==entries.end())return false;
        entries[thing]={signature,v};
        return true;
    }
    particle_variation get(uintptr_t thing,uint32_t signature) const {
        auto const it=entries.find(thing);
        return it!=entries.end() && it->second.signature==signature
            ?it->second.variation:particle_variation{};
    }
    void clear() {entries.clear();}
};
// Preserve the entire stock low seven bits (including 0x40).
constexpr uint32_t particle_animated_roll=0x80U;
constexpr uint32_t particle_smooth_curve=0x100U;
constexpr uint32_t particle_velocity_axis=0x200U;
constexpr uint32_t particle_minimum_length=0x400U;
constexpr uint32_t particle_vertical_axis=0x800U; // top instead of right
constexpr uint32_t particle_invert_axis=0x1000U; // opposite authored edge
constexpr uint32_t particle_uniform_volume=0x2000U;
constexpr uint32_t particle_extension_mask=0x3f80U;
enum class particle_parameter : unsigned {
    size,roll,stretch,limit,opacity_curve,scale_curve,curve_peak,curve_tension
};
struct particle_curve {
    float start=1.f,middle=1.f,end=1.f;
    bool valid(float max_value) const {
        auto const valid_value=[max_value](float v) {
            return std::isfinite(v) && v>=0.f && v<=max_value;
        };
        return valid_value(start) && valid_value(middle) && valid_value(end);
    }
    bool constant() const {return start==middle && middle==end;}
    bool identity() const {return constant() && start==1.f;}
};
struct particle_parameters {
    float size_range=0.f,roll_range=0.f,stretch=0.f,stretch_limit=8.f;
    particle_curve opacity_curve{},scale_curve{};
    float curve_peak=.5f,curve_tension=0.f;
    unsigned authored=0U;
    static constexpr unsigned all=255U;
    bool curves_vary() const {
        return !opacity_curve.constant() || !scale_curve.constant();
    }
    bool set_curve(particle_parameter key,particle_curve const &value) {
        if(key==particle_parameter::opacity_curve) {
            if(!value.valid(1.f))return false;
            opacity_curve=value;
        } else if(key==particle_parameter::scale_curve) {
            if(!value.valid(8.f))return false;
            scale_curve=value;
        } else return false;
        authored|=1U<<unsigned(key);
        return true;
    }
    bool set(particle_parameter key,float value) {
        if(!std::isfinite(value))return false;
        switch(key) {
        case particle_parameter::size:
            if(value<0.f || value>.99f)return false;
            size_range=value;break;
        case particle_parameter::roll:
            if(value<0.f || value>36000.f)return false;
            roll_range=value;break;
        case particle_parameter::stretch:
            if(value<0.f || value>3600.f)return false;
            stretch=value;break;
        case particle_parameter::limit:
            if(value<1.f || value>64.f)return false;
            stretch_limit=value;break;
        case particle_parameter::curve_peak:
            // The interior control point must not duplicate either endpoint.
            if(value<=0.f || value>=1.f)return false;
            curve_peak=value;break;
        case particle_parameter::curve_tension:
            if(value<0.f || value>1.f)return false;
            curve_tension=value;break;
        default:return false;
        }
        authored|=1U<<unsigned(key);
        return true;
    }
    void inherit_missing(particle_parameters const &parent) {
        if(!(authored&1U) && (parent.authored&1U))size_range=parent.size_range;
        if(!(authored&2U) && (parent.authored&2U))roll_range=parent.roll_range;
        if(!(authored&4U) && (parent.authored&4U))stretch=parent.stretch;
        if(!(authored&8U) && (parent.authored&8U))stretch_limit=parent.stretch_limit;
        if(!(authored&16U) && (parent.authored&16U))opacity_curve=parent.opacity_curve;
        if(!(authored&32U) && (parent.authored&32U))scale_curve=parent.scale_curve;
        if(!(authored&64U) && (parent.authored&64U))curve_peak=parent.curve_peak;
        if(!(authored&128U) && (parent.authored&128U))curve_tension=parent.curve_tension;
        authored|=parent.authored;
    }
};
inline bool parse_particle_parameter(char const *value,particle_parameter key,
    particle_parameters &parameters)
{
    if(!value)return false;
    if(key==particle_parameter::opacity_curve || key==particle_parameter::scale_curve) {
        auto const space=[](char const *&p) {
            while(*p==' ' || *p=='\t' || *p=='\r' || *p=='\n')++p;
        };
        char const *p=value;
        space(p);
        if(*p!='(')return false;
        ++p;
        float fields[3]{};
        for(unsigned i=0;i<3;++i) {
            space(p);
            char *end=nullptr;
            fields[i]=std::strtof(p,&end);
            if(end==p)return false;
            p=end;
            space(p);
            if(*p!=(i<2U?'/':')'))return false;
            ++p;
        }
        space(p);
        return !*p && parameters.set_curve(key,{fields[0],fields[1],fields[2]});
    }
    char *end=nullptr;
    float const v=std::strtof(value,&end);
    if(end==value)return false;
    while(*end==' ' || *end=='\t' || *end=='\r' || *end=='\n')++end;
    return !*end && parameters.set(key,v);
}
// Like Thing LOD bias, template parameters live outside native structs.
// Static templates survive local-world replacement. Live entries match the
// engine signature; template records are refreshed by the native parser.
class particle_parameter_registry {
    struct entry {
        uint32_t signature=0;
        particle_parameters parameters{};
        bool is_template=false,static_template=false;
    };
    std::unordered_map<uintptr_t,entry> entries;
    uintptr_t world_=0,static_world_=0;
public:
    bool empty() const {return entries.empty();}
    void clear() {entries.clear();world_=static_world_=0;}
    void prepare_world(uintptr_t world,bool is_static=false) {
        if(!world)return;
        if(is_static) {
            if(static_world_!=world) {clear();static_world_=world;}
        } else if(world_!=world) {
            for(auto it=entries.begin();it!=entries.end();) {
                if(it->second.static_template)++it;
                else it=entries.erase(it);
            }
            world_=world;
        }
    }
    bool get(uintptr_t thing,uint32_t signature,particle_parameters &out) const {
        auto const i=entries.find(thing);
        if(i==entries.end() ||
            (!i->second.is_template && i->second.signature!=signature))return false;
        out=i->second.parameters;
        return true;
    }
    bool set(uintptr_t thing,uint32_t signature,particle_parameters const &p,
             bool is_template=false,bool is_static=false) {
        if(!thing)return false;
        if(!p.authored) {entries.erase(thing);return true;}
        if(entries.size()>=65536U && entries.find(thing)==entries.end())return false;
        entries[thing]={signature,p,is_template,is_template&&is_static};
        return true;
    }
};
inline particle_variation particle_flag_variation(uint32_t flags,
    particle_parameters const &p)
{
    particle_variation v{};
    v.min_size=1.f-p.size_range;v.max_size=1.f+p.size_range;
    if(p.roll_range>0.f && !(flags&particle_velocity_axis)) {
        float const range=(flags&particle_animated_roll)?180.f:p.roll_range;
        v.min_roll=-range;v.max_roll=range;
    }
    return v;
}
inline float particle_random_fraction(uint32_t signature,uint32_t slot,uint32_t salt) {
    // Stateless independent samples, stable across camera passes and frames.
    uint32_t x=signature ^ ((slot+1U)*0x9e3779b9U) ^ salt;
    x^=x>>16U;x*=0x7feb352dU;x^=x>>15U;x*=0x846ca68bU;x^=x>>16U;
    return float(x>>8U)*(1.0f/16777216.0f);
}
// The engine already accumulates the simulation age in seconds at +0x15c.
// Its lifetime countdown at +0x18 is in milliseconds; +0x134 retains the
// original generated count, while rdParticle +0x24 is reduced on 0x8 expiry.
// Derive normalized progress from native state, not a second renderer timer.
// A timer rearm during native tail-removal must never restart a fade.
struct particle_lifetime_sample {
    float age=0.f,progress=0.f;
};
inline particle_lifetime_sample resolve_particle_lifetime(float age,uint32_t remaining_ms,
    uint32_t original_count,uint32_t current_count)
{
    if(!std::isfinite(age) || age<0.f)return {};
    if(original_count>0U && current_count<original_count)return {age,1.f};
    // Zero timer is an unlimited lifetime (native update skips countdown).
    if(remaining_ms==0U)return {age,0.f};
    double const elapsed=double(age);
    return {age,float(elapsed/(elapsed+double(remaining_ms)*.001))};
}
template<class Read>
bool read_particle_native_lifetime(Read const &read,uintptr_t owner,
    uint32_t current_count,bool need_progress,particle_lifetime_sample &out)
{
    float age=0.f;
    if(!read(owner+0x15cU,&age,4U) || !std::isfinite(age) || age<0.f)return false;
    if(!need_progress) {out={age,0.f};return true;}
    uint32_t remaining=0U,original=0U;
    if(!read(owner+0x18U,&remaining,4U) || !read(owner+0x134U,&original,4U))
        return false;
    out=resolve_particle_lifetime(age,remaining,original,current_count);
    return true;
}
// Shape-preserving piecewise cubic Hermite (PCHIP) for three keys at
// 0, peak, 1. The middle derivative is shared by both segments. Unequal
// segment lengths matter: use a weighted harmonic mean of the secants, and
// one-sided endpoint derivatives limited to preserve each interval's range.
// Tension reduces every tangent toward zero; at 1 the segments are smoothstep.
inline float sample_particle_curve(particle_curve const &c,float progress,
    float peak,float tension,bool smooth)
{
    if(c.constant() || progress<=0.f || !std::isfinite(progress))return c.start;
    if(progress>=1.f)return c.end;
    if(progress==peak)return c.middle;
    // Parameters are validated at parse time. Double precision keeps even
    // very short valid intervals well behaved without dividing by zero.
    double const x=peak;
    if(!(x>0. && x<1.))return c.start;
    double const h0=x,h1=1.-x;
    bool const first=progress<peak;
    double const h=first?h0:h1;
    double const u=std::clamp((double(progress)-(first?0.:x))/h,0.,1.);
    double const a=first?c.start:c.middle,b=first?c.middle:c.end;
    if(a==b)return float(a);
    if(!smooth)return float(a+(b-a)*u);
    double const strength=1.-std::clamp(double(tension),0.,1.);
    double const d0=(double(c.middle)-c.start)/h0;
    double const d1=(double(c.end)-c.middle)/h1;
    auto const endpoint=[](double h_this,double h_other,double d_this,double d_other) {
        if(d_this==0.)return 0.;
        double const m=((2.*h_this+h_other)*d_this-h_this*d_other)/(h_this+h_other);
        // Ratio form preserves both increasing and decreasing segments.
        return d_this*std::clamp(m/d_this,0.,3.);
    };
    double const m0=endpoint(h0,h1,d0,d1),m2=endpoint(h1,h0,d1,d0);
    double m1=0.;
    if((d0>0. && d1>0.) || (d0<0. && d1<0.)) {
        double const w0=2.*h1+h0,w1=h1+2.*h0;
        m1=(w0+w1)/(w0/d0+w1/d1);
    }
    double const ma=(first?m0:m1)*h*strength;
    double const mb=(first?m1:m2)*h*strength;
    double const u2=u*u,u3=u2*u;
    // The clamp only guards numerical roundoff: the derivative construction
    // already prevents overshoot, including with arbitrarily unequal spacing.
    double const value=a+(b-a)*(3.*u2-2.*u3)+
        ma*(u3-2.*u2+u)+mb*(u3-u2);
    return float(std::clamp(value,std::min(a,b),std::max(a,b)));
}
struct particle_modifier_sample {
    float opacity=1.f,scale=1.f;
};
inline particle_modifier_sample sample_particle_modifiers(particle_parameters const &p,
    float progress,uint32_t flags,float thing_opacity=1.f)
{
    bool const smooth=(flags&particle_smooth_curve)!=0U;
    return {thing_opacity*sample_particle_curve(
                p.opacity_curve,progress,p.curve_peak,p.curve_tension,smooth),
            sample_particle_curve(
                p.scale_curve,progress,p.curve_peak,p.curve_tension,smooth)};
}
inline float particle_roll_delta(uint32_t flags,particle_parameters const &p,
    float age,uint32_t signature,uint32_t slot)
{
    if(!(flags&particle_animated_roll) || (flags&particle_velocity_axis) ||
       p.roll_range==0.f || age==0.f)return 0.f;
    // Independent hash for signed angular speed, so size and initial roll
    // are not correlated. Reduce in double precision before converting back.
    double const speed=(2.0*particle_random_fraction(signature,slot,0xfbc58a31U)-1.0)
        *double(p.roll_range);
    return float(std::fmod(speed*double(age),360.0));
}
// Convert native uniform-radius samples to uniform-volume samples, without
// changing the native RNG stream, CEL choices, or restricted angular ranges.
inline bool redistribute_particle_point(std::array<float,3> &point,float min_radius,
    float max_radius,bool full_sphere,uint32_t signature,uint32_t slot)
{
    if(!std::isfinite(min_radius) || !std::isfinite(max_radius) ||
       min_radius<0.f || max_radius<min_radius)return false;
    for(float v:point)if(!std::isfinite(v))return false;
    double const radius=std::hypot(double(point[0]),double(point[1]),double(point[2]));
    double const lo=min_radius,hi=max_radius;
    double const t=hi>lo?std::clamp((radius-lo)/(hi-lo),0.,1.):0.;
    double const r=std::cbrt(lo*lo*lo+t*(hi*hi*hi-lo*lo*lo));
    if(full_sphere) {
        // Hash the original random samples too: signatures need not yet be
        // unique during native initialization.
        uint32_t bits=0;
        for(float v:point) {
            uint32_t b=0;std::memcpy(&b,&v,sizeof(b));
            bits=(bits*16777619U)^b;
        }
        double const z=2.*particle_random_fraction(signature^bits,slot,0x20c1d9d3U)-1.;
        double const azimuth=6.283185307179586*particle_random_fraction(signature^bits,slot,0x64b1e277U);
        double const horizontal=std::sqrt(std::max(0.,1.-z*z));
        point={{float(r*horizontal*std::cos(azimuth)),float(r*horizontal*std::sin(azimuth)),float(r*z)}};
    } else if(radius>0.) {
        for(float &v:point)v=float(double(v)*r/radius);
    }
    return true;
}
struct particle_shape {
    float width_scale=1.f,height_scale=1.f,roll=0.f;
    float axis_x=1.f,axis_y=0.f,axis_z=0.f,center_shift=0.f;
    bool velocity_aligned=false,visible=true;
    bool vertical_axis=false,inverted_axis=false;
};
inline particle_shape sample_particle_shape(unsigned width,unsigned height,
    bool aspect,particle_variation const &v,uint32_t signature,uint32_t slot)
{
    particle_shape r{};
    if(aspect && width && height) {
        float const longest=float(std::max(width,height));
        r.width_scale=float(width)/longest;
        r.height_scale=float(height)/longest;
    }
    float const size=v.min_size==v.max_size?v.min_size:
        v.min_size+(v.max_size-v.min_size)*particle_random_fraction(signature,slot,0xa341316cU);
    r.width_scale*=size;r.height_scale*=size;
    r.roll=v.min_roll==v.max_roll?v.min_roll:
        v.min_roll+(v.max_roll-v.min_roll)*particle_random_fraction(signature,slot,0xc8013ea4U);
    return r;
}
inline void apply_particle_fade_scale(particle_shape &shape,float scale)
{
    if(scale==0.f) {shape.visible=false;return;}
    shape.width_scale*=scale;
    shape.height_scale*=scale;
    shape.center_shift*=scale;
}
// Native offsets verified directly against the owner's jkgm(5).exe:
// parser writes flags at +130; update uses +140 growth/+158 scale.
// GetThingVel at 5033F0 distinguishes physics (1) from path (2).
struct particle_native_motion {
    std::array<float,3> velocity{};
    float expansion_per_scale=0.f;
};
template<class Read>
bool read_particle_native_motion(Read const &read,uintptr_t owner,
    uint32_t flags,particle_native_motion &motion)
{
    uint32_t move_type=0;
    if(!read(owner+0x10U,&move_type,4U))return false;
    if(move_type==1U) {
        if(!read(owner+0x1d4U,motion.velocity.data(),12U))return false;
    } else if(move_type==2U) {
        float speed=0.f;
        if(!read(owner+0x1e0U,motion.velocity.data(),12U) ||
           !read(owner+0x1f0U,&speed,4U) || !std::isfinite(speed))return false;
        for(float &v:motion.velocity)v*=speed;
    }
    for(float v:motion.velocity)if(!std::isfinite(v))return false;
    if(flags&1U) {
        float rate=0.f,scale=0.f;
        if(!read(owner+0x140U,&rate,4U) || !read(owner+0x158U,&scale,4U) ||
           !std::isfinite(rate) || !std::isfinite(scale))return false;
        // The native update clamps a cloud below .01 before expanding.
        if(scale>=.01f)motion.expansion_per_scale=rate/scale;
    }
    return std::isfinite(motion.expansion_per_scale);
}
// Translation and radial expansion share the same camera-space basis.
// local is the native unexpanded point; modelview has the current scaled
// basis. No translation or subtraction of large world positions is needed.
inline std::array<float,3> particle_project_thing_velocity(
    std::array<float,12> const &view,std::array<float,3> const &velocity)
{
    return {{view[0]*velocity[0]+view[3]*velocity[1]+view[6]*velocity[2],
             view[1]*velocity[0]+view[4]*velocity[1]+view[7]*velocity[2],
             view[2]*velocity[0]+view[5]*velocity[1]+view[8]*velocity[2]}};
}
inline std::array<float,3> particle_projected_velocity(
    std::array<float,3> const &translation,std::array<float,12> const &modelview,
    std::array<float,3> const &local,float expansion_per_scale)
{
    auto result=translation;
    if(expansion_per_scale!=0.f) {
        result[0]+=expansion_per_scale*(modelview[0]*local[0]+
                   modelview[3]*local[1]+modelview[6]*local[2]);
        result[1]+=expansion_per_scale*(modelview[1]*local[0]+
                   modelview[4]*local[1]+modelview[7]*local[2]);
        result[2]+=expansion_per_scale*(modelview[2]*local[0]+
                   modelview[5]*local[1]+modelview[8]*local[2]);
    }
    return result;
}
struct particle_velocity_direction {
    double speed=0.0;
    float x=1.f,y=0.f,z=0.f;
    bool valid=true;
};
inline particle_velocity_direction particle_resolve_velocity(
    std::array<float,3> const &velocity)
{
    particle_velocity_direction result{};
    if(!std::isfinite(velocity[0]) || !std::isfinite(velocity[1]) || !std::isfinite(velocity[2])) {
        result.valid=false;return result;
    }
    result.speed=std::hypot(double(velocity[0]),double(velocity[1]),double(velocity[2]));
    if(result.speed>1.e-8) {
        result.x=float(double(velocity[0])/result.speed);
        result.y=float(double(velocity[1])/result.speed);
        result.z=float(double(velocity[2])/result.speed);
    }
    return result;
}
// Native solid dots are diamonds widened by sqrt(2); measure their actual
// longitudinal extent too so the no-shortening flag preserves their size.
inline bool apply_particle_velocity_direction(particle_shape &s,float radius,
    bool textured,uint32_t flags,particle_parameters const &p,
    particle_velocity_direction const &direction)
{
    if(!(flags&particle_velocity_axis))return true;
    if(!direction.valid)return false;
    s.velocity_aligned=true;s.roll=0.f;
    s.axis_x=direction.x;s.axis_y=direction.y;s.axis_z=direction.z;
    s.vertical_axis=(flags&particle_vertical_axis)!=0U;
    s.inverted_axis=(flags&particle_invert_axis)!=0U;
    // Pure orientation keeps the original center and dimensions intact.
    if(p.stretch==0.f)return true;
    double const factor=textured?1.0:1.4142135623730951;
    double const width=2.0*radius*s.width_scale*factor;
    double const height=2.0*radius*s.height_scale;
    double const base=s.vertical_axis?height:width;
    double const cross=s.vertical_axis?width:height;
    if(!(base>0.0) || !(cross>0.0))return false;
    double length=std::min(base*double(p.stretch_limit),direction.speed*double(p.stretch));
    if(flags&particle_minimum_length)length=std::max(length,base);
    // A collapsed element must not fall through to native rendering.
    if(length<=1.e-8) {s.visible=false;return true;}
    if(s.vertical_axis)s.height_scale=float(length/(2.0*radius));
    else s.width_scale=float(length/(2.0*radius*factor));
    // Front edge stays half a head diameter ahead of the physical point;
    // the remaining longitudinal extent trails behind, regardless of the
    // authored texture edge. center_shift is always along actual velocity.
    s.center_shift=float(.5*(std::min(length,cross)-length));
    return std::isfinite(s.width_scale) && std::isfinite(s.height_scale) &&
           std::isfinite(s.center_shift);
}
inline bool apply_particle_velocity_shape(particle_shape &s,float radius,
    bool textured,uint32_t flags,particle_parameters const &p,
    std::array<float,2> const &velocity)
{
    return apply_particle_velocity_direction(s,radius,textured,flags,p,
        particle_resolve_velocity({{velocity[0],0.f,velocity[1]}}));
}
struct gpu_particle_dot {
    std::array<float,3> view_position{};
    uintptr_t material=0;
    int32_t cel=-1;
    float radius=0.0f; // rdParticle +0x34 already is a HALF size
    uint32_t light_mode=0U;
    bool textured=false;
    unsigned width=1,height=1;
    particle_shape shape{};
};
inline std::shared_ptr<gpu_3do_geometry const> make_gpu_particle_cloud(
    std::vector<gpu_particle_dot> const &dots,bool procedural=false)
{
    if(dots.empty() || dots.size()>256U)return {};
    auto geometry=std::make_shared<gpu_3do_geometry>();
    geometry->procedural_sprite=procedural;
    if(procedural)geometry->particle_quads.reserve(dots.size());
    else {
        geometry->vertices.reserve(dots.size()*4U);
        geometry->indices.reserve(dots.size()*6U);
    }
    geometry->groups.reserve(dots.size());
    for(auto const &dot:dots) {
        if(!dot.material || !std::isfinite(dot.radius) ||
           dot.radius<=0.0f || dot.radius>1000.0f ||
           dot.light_mode>3U ||
           (dot.textured && (dot.width==0U || dot.width>4096U ||
                             dot.height==0U || dot.height>4096U)))
            return {};
        for(float v:dot.view_position)if(!std::isfinite(v))return {};
        auto const &shape=dot.shape;
        if(!std::isfinite(shape.width_scale) || !std::isfinite(shape.height_scale) ||
           !std::isfinite(shape.roll) || !std::isfinite(shape.center_shift) ||
           !std::isfinite(shape.axis_x) || !std::isfinite(shape.axis_y) || !std::isfinite(shape.axis_z) ||
           !shape.visible || shape.width_scale<=0.f || shape.height_scale<=0.f ||
           shape.width_scale>((shape.velocity_aligned && !shape.vertical_axis)?4096.f:64.f) ||
           shape.height_scale>((shape.velocity_aligned && shape.vertical_axis)?4096.f:64.f))
            return {};
        float const hw=dot.radius*shape.width_scale,hh=dot.radius*shape.height_scale;
        float const wide=hw*1.4142135623730951f;
        std::array<std::array<float,2>,4> point=dot.textured
            ?std::array<std::array<float,2>,4>{{
                {{-hw,-hh}},{{hw,-hh}},{{hw,hh}},{{-hw,hh}}}}
            :std::array<std::array<float,2>,4>{{
                {{-wide,0}},{{0,-hh}},{{wide,0}},{{0,hh}}}};
        std::array<std::array<float,3>,4> offsets{};
        std::array<float,3> normal{{0.f,-1.f,0.f}};
        if(shape.velocity_aligned) {
            // The longitudinal axis is actual 3D travel. Rotate only about
            // that axis to face the eye, so it foreshortens naturally.
            std::array<float,3> const axis{{shape.axis_x,shape.axis_y,shape.axis_z}};
            auto const cross=[](auto const &a,auto const &b) {
                return std::array<float,3>{{a[1]*b[2]-a[2]*b[1],
                    a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]}};
            };
            auto const length=[](auto const &a) {
                return std::sqrt(a[0]*a[0]+a[1]*a[1]+a[2]*a[2]);
            };
            std::array<float,3> eye{{-dot.view_position[0],-dot.view_position[1],-dot.view_position[2]}};
            float const distance=length(eye);
            if(distance>1.e-8f)for(float &v:eye)v/=distance;
            else eye={{0.f,-1.f,0.f}};
            auto transverse_axis=cross(eye,axis);
            float transverse_length=length(transverse_axis);
            if(transverse_length<1.e-5f) {
                // Looking along the axis: any transverse direction is valid.
                std::array<float,3> const fallback=std::abs(axis[2])<.9f?
                    std::array<float,3>{{0,0,1}}:std::array<float,3>{{1,0,0}};
                transverse_axis=cross(fallback,axis);
                transverse_length=length(transverse_axis);
            }
            if(!(transverse_length>0.f) || !std::isfinite(transverse_length))return {};
            for(float &v:transverse_axis)v/=transverse_length;
            normal=cross(axis,transverse_axis);
            for(size_t k=0;k<point.size();++k) {
                auto const &p=point[k];
                float longitudinal=shape.vertical_axis?p[1]:p[0];
                float transverse=shape.vertical_axis?-p[0]:p[1];
                if(shape.inverted_axis) {
                    longitudinal=-longitudinal;transverse=-transverse;
                }
                longitudinal+=shape.center_shift;
                for(unsigned j=0;j<3;++j)
                    offsets[k][j]=longitudinal*axis[j]+transverse*transverse_axis[j];
            }
        } else {
            if(shape.roll!=0.f) {
                float const rad=shape.roll*0.01745329251994329577f;
                float const c=std::cos(rad),sn=std::sin(rad);
                for(auto &p:point) {
                    float const x=p[0],z=p[1];
                    p={{x*c-z*sn,x*sn+z*c}};
                }
            }
            for(size_t k=0;k<point.size();++k)
                offsets[k]={{point[k][0],0.f,point[k][1]}};
        }
        float const u0=0.5f, v0=0.5f;
        float const u1=float(dot.width)-0.5f;
        float const v1=float(dot.height)-0.5f;
        std::array<std::array<float,2>,4> const uv{{
            {{u0,v1}},{{u1,v1}},{{u1,v0}},{{u0,v0}}
        }};
        gpu_3do_group group{};
        group.offset=static_cast<uint32_t>(geometry->indices.size());
        group.count=6;
        group.face_type=1U;
        group.material=dot.material;
        group.cel=dot.cel;
        group.solid_color=!dot.textured;
        group.centroid=dot.view_position;
        if(shape.velocity_aligned) {
            group.centroid[0]+=shape.center_shift*shape.axis_x;
            group.centroid[1]+=shape.center_shift*shape.axis_y;
            group.centroid[2]+=shape.center_shift*shape.axis_z;
        }
        if(procedural) {
            gpu_3do_geometry::particle_quad quad{};
            for(unsigned j=0;j<3;++j) {
                quad.axes[j]=(offsets[1][j]-offsets[0][j])*.5f;
                quad.axes[3+j]=dot.view_position[j];
                quad.axes[6+j]=(offsets[3][j]-offsets[0][j])*.5f;
                quad.axes[9+j]=group.centroid[j];
            }
            quad.uv={{u0,u1,v0,v1}};
            quad.light_mode=dot.light_mode==0U?0.f:1.f;
            // Degenerate or nonfinite bases cannot reconstruct a normal.
            // Let the caller retry the original expanded geometry route.
            auto const &a=quad.axes;
            float const nx=a[1]*a[8]-a[2]*a[7];
            float const ny=a[2]*a[6]-a[0]*a[8];
            float const nz=a[0]*a[7]-a[1]*a[6];
            float const area2=nx*nx+ny*ny+nz*nz;
            if(!(area2>1.e-30f) || !std::isfinite(area2))return {};
            geometry->particle_quads.push_back(quad);
        }
        uint32_t const first=static_cast<uint32_t>(geometry->vertices.size());
        for(int k=0;k<4;++k) {
            std::array<float,3> pos{};
            for(unsigned j=0;j<3;++j) {
                pos[j]=dot.view_position[j]+offsets[k][j];
                if(k==0)group.bounds_min[j]=group.bounds_max[j]=pos[j];
                else {
                    group.bounds_min[j]=std::min(group.bounds_min[j],pos[j]);
                    group.bounds_max[j]=std::max(group.bounds_max[j],pos[j]);
                }
            }
            if(procedural)continue;
            gpu_3do_vertex v{};
            v.x=pos[0];v.y=pos[1];v.z=pos[2];
            v.u=uv[k][0];v.v=uv[k][1];
            v.nx=v.lnx=normal[0];v.ny=v.lny=normal[1];v.nz=v.lnz=normal[2];
            v.fax=dot.view_position[0];
            v.fay=dot.view_position[1];
            v.faz=dot.view_position[2];
            v.cr=v.cg=v.cb=1.0f;
            v.light_mode=dot.light_mode==0U?0.0f:1.0f;
            geometry->vertices.push_back(v);
        }
        if(!procedural)geometry->indices.insert(geometry->indices.end(),
                                  {first,first+1,first+2,
                                   first,first+2,first+3});
        geometry->groups.push_back(group);
        auto const pair=std::make_pair(group.material,group.cel);
        if(group.solid_color)geometry->solid_material_refs.push_back(pair);
        else geometry->material_refs.push_back(pair);
    }
    auto deduplicate=[](auto &refs) {
        std::sort(refs.begin(),refs.end());
        refs.erase(std::unique(refs.begin(),refs.end()),refs.end());
    };
    deduplicate(geometry->material_refs);
    deduplicate(geometry->solid_material_refs);
    return geometry;
}
} // namespace jkgm
