#pragma once
#include "atlas_layout.hpp"
#include "impostor_preview.hpp"
#include "../common/json_incl.hpp"
#include <type_traits>
namespace impostor_helper {
using ConfigJson=json::json;
struct Camera {
    float yaw=0.5f,pitch=0.3f,distance=2.6f,fov=40;
    Vec3 target{};bool orthographic=false,autoRotate=false;
    float rotationSpeed=30.0f;
    Vec3 back()const{return {std::sin(yaw)*std::cos(pitch),-std::cos(yaw)*std::cos(pitch),std::sin(pitch)};}
    Vec3 right()const{return unit(cross(Vec3{0,0,1},back()));}
    Vec3 up()const{return cross(back(),right());}
};
struct HelperConfig {
    AtlasOptions atlas;Reconstruction reconstruction;Camera camera;
    int lockedView=-1,targetPixels=64;
    bool pixelPreview=false,wire=false,textures=true;
};
// One field mapping for read and write. Missing keys preserve the supplied
// baseline, allowing a partial jkgm.json to be imported without resetting
// unrelated helper-only experiments.
template<class IO> void gameFields(HelperConfig &c,IO &&io){
    auto &a=c.atlas;auto &r=c.reconstruction;
    io("impostor_atlas_views",a.axis,2,16);
    io("impostor_standard_resolution",a.density,1,4096);
    io("impostor_max_resolution",a.maximum,16,512);
    io("impostor_upper_hemisphere",a.upper,false,true);
    io("impostor_view_interpolation",r.interpolate,false,true);
    io("impostor_view_weight_cutoff",r.cutoff,0.f,.2f);
    io("impostor_depth_parallax",r.parallax,false,true);
    io("impostor_perspective_correction",r.perspective,false,true);
    io("impostor_depth_weighting",r.weighting,false,true);
    io("impostor_parallax_validation",r.validate,false,true);
    io("impostor_parallax_refinement",r.refine,false,true);
    io("impostor_parallax_coverage_recovery",r.recover,false,true);
    io("impostor_parallax_hole_filling",r.holeMode,0,4);
    io("impostor_depth_interpolation",r.depthFiltered,false,true);
    io("impostor_alpha_threshold",r.alpha,.01f,1.f);
    io("impostor_depth_bias",r.bias,-1.f,1.f);
    io("impostor_debug_mode",r.debugMode,0,7);
}
template<class IO> void helperFields(HelperConfig &c,IO &&io){
    auto &a=c.atlas;auto &r=c.reconstruction;auto &v=c.camera;
    io("adaptive_rectangles",a.adaptive,false,true);
    io("projected_mesh_vertices",a.vertices,false,true);
    io("crop_padding",a.padding,0,8);
    io("fixed_capture_size",a.fixed,0,512);
    io("crossfade",r.fade,0.f,1.f);
    io("fold_aware",r.foldAware,false,true);
    io("billboard_bounds_mode",r.boundsMode,0,2);
    io("billboard_bounds_padding",r.boundsPadding,0.f,16.f);
    io("refinement_iterations",r.iterations,0,4);
    io("validation_tolerance",r.tolerance,0.f,8.f);
    io("alignment_min",r.alignmentMin,.01f,.9f);
    io("alignment_fade",r.alignmentFade,.001f,.9f);
    io("perspective_denom_min",r.denomMin,.01f,.9f);
    io("depth_conflict_start",r.conflictStart,0.f,.25f);
    io("depth_conflict_end",r.conflictEnd,0.f,.5f);
    io("depth_weighting_coverage",r.coverageThreshold,.001f,1.f);
    io("recovery_min_alpha",r.recoveryMin,0.f,1.f);
    io("hole_min_alpha",r.holeMin,0.f,1.f);
    io("hole_opposing_support",r.holeSupport,0.f,1.f);
    io("hole_radius",r.holeRadius,.25f,4.f);
    io("camera_yaw",v.yaw,-1e6f,1e6f);
    io("camera_pitch",v.pitch,-1.5533431f,1.5533431f);
    io("camera_distance",v.distance,.15f,30.f);
    io("camera_fov",v.fov,15.f,100.f);
    io("camera_target_x",v.target[0],-1e6f,1e6f);
    io("camera_target_y",v.target[1],-1e6f,1e6f);
    io("camera_target_z",v.target[2],-1e6f,1e6f);
    io("orthographic",v.orthographic,false,true);
    io("auto_orbit",v.autoRotate,false,true);
    io("orbit_speed",v.rotationSpeed,-180.f,180.f);
    io("locked_view",c.lockedView,-1,255);
    io("magnified_preview",c.pixelPreview,false,true);
    io("target_pixels",c.targetPixels,8,256);
    io("wireframe",c.wire,false,true);
    io("native_mat_textures",c.textures,false,true);
}
inline ConfigJson exportConfig(HelperConfig c,bool gameOnly=false){
    ConfigJson j=ConfigJson::object();
    if(gameOnly)c.reconstruction.alpha=std::max(.05f,c.reconstruction.alpha);
    gameFields(c,[&](char const *key,auto &v,auto,auto){j[key]=v;});
    if(!gameOnly){
        ConfigJson h=ConfigJson::object();h["version"]=1;
        helperFields(c,[&](char const *key,auto &v,auto,auto){h[key]=v;});
        j["impostor_helper"]=std::move(h);
    }
    return j;
}
inline HelperConfig importConfig(ConfigJson const &j,HelperConfig baseline={}){
    if(!j.is_object())throw std::runtime_error("Configuration must be a JSON object");
    HelperConfig result=baseline;bool any=false;
    auto read=[&](ConfigJson const &obj,char const *key,auto &v,auto lo,auto hi){
        if(!obj.contains(key))return;
        any=true;auto const &x=obj.at(key);
        using T=std::decay_t<decltype(v)>;
        auto fail=[&](){throw std::runtime_error(std::string("Invalid setting: ")+key);};
        if constexpr(std::is_same_v<T,bool>){
            if(!x.is_boolean())fail();
            v=x.template get<bool>();
        }else{
            if constexpr(std::is_integral_v<T>){
                if(x.is_boolean()&&std::string(key)=="impostor_debug_mode"){v=x.template get<bool>()?1:0;return;}
                if(!x.is_number_integer())fail();
            }else if(!x.is_number())fail();
            double n=x.template get<double>();
            if(!std::isfinite(n)||n<double(lo)||n>double(hi))fail();
            v=static_cast<T>(n);
        }
    };
    gameFields(result,[&](char const *k,auto &v,auto lo,auto hi){read(j,k,v,lo,hi);});
    if(j.contains("impostor_helper")){
        auto const &h=j.at("impostor_helper");
        if(!h.is_object()||!h.contains("version")||!h.at("version").is_number_integer()||h.at("version")!=1)
            throw std::runtime_error("Unsupported Helper configuration version");
        helperFields(result,[&](char const *k,auto &v,auto lo,auto hi){read(h,k,v,lo,hi);});
    }
    if(!any)throw std::runtime_error("No recognized impostor settings");
    // The GUI's resolution choices and capture allocator use powers of two.
    auto power=[](int n){int p=16;while(p<=n/2&&p<512)p*=2;return p;};
    result.atlas.maximum=power(result.atlas.maximum);
    if(result.atlas.fixed)result.atlas.fixed=power(result.atlas.fixed);
    if(result.lockedView>=result.atlas.axis*result.atlas.axis)result.lockedView=-1;
    return result;
}
}
