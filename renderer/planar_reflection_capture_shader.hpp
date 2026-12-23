#pragma once
// Dedicated minimal shader for a planar reflected scene. This lives outside
// the main G-buffer and never alters the native JK camera or its draw queue.
#include "shaders.hpp"
#include "modern_gl.hpp"
#include "texture_units.hpp"
#include "gpu_3do_modelview.hpp"
#include "gpu_3do_uv.hpp"
#include "offscreen_capture_projection.hpp"
#include "world_cache_sky.hpp"
#include <array>
#include <algorithm>

namespace jkgm {
class planar_reflection_capture_shader : public opengl_shader {
    gl::uniform_location_id vr_,vf_,vu_,origin_,projection_,clip_,impostor_depth_encoding_,impostor_packing_;
    gl::uniform_location_id clip_enabled_,ortho_mode_,capture_unlit_,radial_clip_;
    std::array<float,3> radial_clip_cache_{};
    gl::uniform_location_id model_,sampler_,uv_scale_,uv_scroll_;
    gl::uniform_location_id tint_,has_albedo_,alpha_;
    gl::uniform_location_id fog_params_,fog_color_,jk_filter_,jk_tint_,jk_fade_,jk_limit_;
    gl::uniform_location_id model_ambient_,model_mode_,model_cmp_,model_sector_;
    gl::uniform_location_id capture_instance_count_,capture_instance_data_,capture_instance_offset_;
    bool capture_instances_active_=false;
    gl::uniform_location_id packed_vertex_format_;
    gl::uniform_location_id world_surface_descriptor_mode_,world_surface_descriptors_;
    gl::uniform_location_id world_sector_descriptors_;
    gl::uniform_location_id emission_sampler_,emission_factor_,emission_scroll_;
    gl::uniform_location_id emission_enabled_,emission_only_;
    gl::uniform_location_id impostor_metal_sampler_,impostor_metal_params_;
    gl::uniform_location_id thing_opacity_,thing_mode_;
    gl::uniform_location_id sky_mode_,sky_horizon_,sky_angles_;
    gl::uniform_location_id sky_origin_,sky_right_,sky_forward_,sky_up_;
    gl::uniform_location_id sky_ceiling_,sky_offset_,sky_face_,sky_viewport_;
    bool model_uv_=false; // World/SKY UVs use full MAT size, 3DOs cap at 256.
public:
    explicit planar_reflection_capture_shader(fs::path const &root)
        :opengl_shader("planar_capture",
            root/"shaders/planar_capture.vert",
            root/"shaders/planar_capture.frag"),
         vr_(gl::get_uniform_location(the_program,"view_right")),
         vf_(gl::get_uniform_location(the_program,"view_forward")),
         vu_(gl::get_uniform_location(the_program,"view_up")),
         origin_(gl::get_uniform_location(the_program,"view_origin")),
         projection_(gl::get_uniform_location(the_program,"projection")),
         clip_(gl::get_uniform_location(the_program,"clip_plane_view")),
         impostor_depth_encoding_(gl::get_uniform_location(the_program,"impostor_depth_encoding")),
         impostor_packing_(gl::get_uniform_location(the_program,"impostor_packing")),
         clip_enabled_(gl::get_uniform_location(the_program,"clip_enabled")),
         ortho_mode_(gl::get_uniform_location(the_program,"orthographic_mode")),
         capture_unlit_(gl::get_uniform_location(the_program,"capture_unlit")),
         radial_clip_(gl::get_uniform_location(the_program,"radial_clip")),
         model_(gl::get_uniform_location(the_program,"is_model")),
         sampler_(gl::get_uniform_location(the_program,"albedo_map")),
         uv_scale_(gl::get_uniform_location(the_program,"uv_scale")),
         uv_scroll_(gl::get_uniform_location(the_program,"uv_scroll")),
         tint_(gl::get_uniform_location(the_program,"material_tint")),
         has_albedo_(gl::get_uniform_location(the_program,"use_albedo")),
         alpha_(gl::get_uniform_location(the_program,"alpha_cutoff")),
         fog_params_(gl::get_uniform_location(the_program,"fog_params")),
         fog_color_(gl::get_uniform_location(the_program,"fog_color")),
         jk_filter_(gl::get_uniform_location(the_program,"jk_color_filter")),
         jk_tint_(gl::get_uniform_location(the_program,"jk_color_tint")),
         jk_fade_(gl::get_uniform_location(the_program,"jk_color_add_fade")),
         jk_limit_(gl::get_uniform_location(the_program,"jk_light_limit")),
         model_ambient_(gl::get_uniform_location(the_program,"model_ambient")),
         model_mode_(gl::get_uniform_location(the_program,"model_effective_light_mode")),
         model_cmp_(gl::get_uniform_location(the_program,"model_cmp_tint")),
         model_sector_(gl::get_uniform_location(the_program,"model_sector_tint")),
         capture_instance_count_(gl::get_uniform_location(the_program,"capture_instance_count")),
         capture_instance_data_(gl::get_uniform_location(the_program,"capture_instance_data[0]")),
         capture_instance_offset_(gl::get_uniform_location(the_program,"capture_instance_offset")),
         packed_vertex_format_(gl::get_uniform_location(the_program,"packed_vertex_format")),
         world_surface_descriptor_mode_(gl::get_uniform_location(the_program,"world_surface_descriptor_mode")),
         world_surface_descriptors_(gl::get_uniform_location(the_program,"world_surface_descriptors")),
         world_sector_descriptors_(gl::get_uniform_location(the_program,"world_sector_descriptors")),
         emission_sampler_(gl::get_uniform_location(the_program,"emissive_map")),
         emission_factor_(gl::get_uniform_location(the_program,"emissive_factor")),
         emission_scroll_(gl::get_uniform_location(the_program,"emissive_scroll")),
         emission_enabled_(gl::get_uniform_location(the_program,"has_emissive")),
         emission_only_(gl::get_uniform_location(the_program,"emissive_only")),
         impostor_metal_sampler_(gl::get_uniform_location(the_program,"impostor_metal_surface")),
         impostor_metal_params_(gl::get_uniform_location(the_program,"impostor_metal_params")),
         thing_opacity_(gl::get_uniform_location(the_program,"capture_thing_opacity")),
         thing_mode_(gl::get_uniform_location(the_program,"capture_thing_mode")),
         sky_mode_(gl::get_uniform_location(the_program,"capture_sky_mode")),
         sky_horizon_(gl::get_uniform_location(the_program,"capture_sky_horizon")),
         sky_angles_(gl::get_uniform_location(the_program,"capture_sky_angles")),
         sky_origin_(gl::get_uniform_location(the_program,"capture_sky_camera_origin")),
         sky_right_(gl::get_uniform_location(the_program,"capture_sky_camera_right")),
         sky_forward_(gl::get_uniform_location(the_program,"capture_sky_camera_forward")),
         sky_up_(gl::get_uniform_location(the_program,"capture_sky_camera_up")),
         sky_ceiling_(gl::get_uniform_location(the_program,"capture_sky_ceiling_height")),
         sky_offset_(gl::get_uniform_location(the_program,"capture_sky_offset")),
         sky_face_(gl::get_uniform_location(the_program,"capture_sky_face_offset")),
         sky_viewport_(gl::get_uniform_location(the_program,"capture_sky_viewport"))
    {}
    void set_capture_sky(int mode,world_cache_sky_info const &info,
        std::array<float,3> const &angles,engine_camera const &camera,
        float half_fov,int width,int height,
        std::array<float,2> const &face_offset)
    {
        gl::set_uniform_integer(sky_mode_,mode);
        if(!mode)return;
        auto const &offset=mode==1
            ?info.horizon_offset:info.ceiling_offset;
        gl::set_uniform_vector(sky_horizon_,make_point(
            info.horizon_distance*half_fov,
            info.pixels_per_revolution,half_fov,0.0f));
        gl::set_uniform_vector(sky_angles_,make_point(
            angles[0],angles[1],angles[2]));
        gl::set_uniform_vector(sky_origin_,make_point(
            camera.position[0],camera.position[1],camera.position[2]));
        gl::set_uniform_vector(sky_right_,make_point(
            camera.right[0],camera.right[1],camera.right[2]));
        gl::set_uniform_vector(sky_forward_,make_point(
            camera.forward[0],camera.forward[1],camera.forward[2]));
        gl::set_uniform_vector(sky_up_,make_point(
            camera.up[0],camera.up[1],camera.up[2]));
        gl::set_uniform_float(sky_ceiling_,info.ceiling_height);
        gl::set_uniform_vector(sky_offset_,make_point(offset[0],offset[1]));
        gl::set_uniform_vector(sky_face_,make_point(
            face_offset[0],face_offset[1]));
        gl::set_uniform_vector(sky_viewport_,make_point(
            float(width),float(height)));
    }
    // 0=opaque/emissive, 1=premultiplied alpha blend, 2=depth dither,
    // 3=impostor fractional coverage, 4=impostor binary coverage,
    // 5=unquantized impostor fractional compositing/metadata.
    void set_thing_fade(float opacity,int mode) {
        gl::set_uniform_float(thing_opacity_,opacity);
        gl::set_uniform_integer(thing_mode_,mode);
    }
    void set_impostor_depth_encoding(float scale,float offset) {
        gl::set_uniform_vector(impostor_depth_encoding_,make_point(scale,offset));
    }
    void set_impostor_packing(bool color,bool surface) {
        gl::set_uniform_integer(impostor_packing_,(color?1:0)|(surface?2:0));
    }
    void set_impostor_metal(float metal,float strength,bool mapped) {
        gl::set_uniform_integer(impostor_metal_sampler_,2);
        gl::set_uniform_vector(impostor_metal_params_,
            make_point(metal,strength,mapped?1.0f:0.0f));
    }
    void set_radial_clip(std::array<float,3> const &params) {
        if(params==radial_clip_cache_)return;
        gl::set_uniform_vector(radial_clip_,make_point(params[0],params[1],params[2]));
        radial_clip_cache_=params;
    }
    void set_projection(offscreen_capture_projection const &p) {
        // CameraToMat and impostor captures use this shader too, but have no radial cutoff.
        set_radial_clip({});
        set_impostor_metal(0.0f,0.0f,false);
        set_impostor_packing(false,false);
        set_impostor_depth_encoding(0.0f,0.0f);
        gl::set_uniform_vector(projection_,make_point(
            p.half_horizontal,p.aspect,p.reciprocal_far,
            p.orthographic?1.0f:0.0f));
        gl::set_uniform_integer(ortho_mode_,p.orthographic?1:0);
        // The program is also used for reflection captures; reset their
        // lighting state even after a preceding unlit CameraToMat frame.
        gl::set_uniform_integer(capture_unlit_,0);
    }
    void set_capture_unlit(bool unlit) {
        gl::set_uniform_integer(capture_unlit_,unlit?1:0);
    }
    void set_world_surface_descriptors(int mode) {
        gl::set_uniform_integer(world_surface_descriptor_mode_,mode);
        gl::set_uniform_integer(world_surface_descriptors_,
            texture_units::forward_world_surface_descriptors);
        gl::set_uniform_integer(world_sector_descriptors_,
            texture_units::forward_world_sector_descriptors);
    }
    static constexpr size_t max_capture_instances=24U;
    void set_capture_instances(std::array<float,24U*max_capture_instances> const &data,
                               size_t count) {
        if(count==0U || count>max_capture_instances) {
            if(capture_instances_active_) {
                gl::set_uniform_integer(capture_instance_count_,0);
                capture_instances_active_=false;
            }
            return;
        }
        if(modern_gl::instance_ssbo_bytes)
            gl::set_uniform_integer(capture_instance_offset_,-1);
        glUniform4fv(capture_instance_data_.get(),GLsizei(count*6U),data.data());
        gl::set_uniform_integer(capture_instance_count_,int(count));
        capture_instances_active_=true;
    }
    void set_capture_buffered_instances(int texel_offset,size_t count) {
        gl::set_uniform_integer(capture_instance_offset_,texel_offset);
        gl::set_uniform_integer(capture_instance_count_,int(count));
        capture_instances_active_=true;
    }
    void set_modelview(gpu_3do_matrix34 const &m,bool model,int vertex_format=0) {
        if(capture_instances_active_) {
            gl::set_uniform_integer(capture_instance_count_,0);
            capture_instances_active_=false;
        }
        model_uv_=model;
        gl::set_uniform_integer(model_,model?1:0);
        gl::set_uniform_integer(packed_vertex_format_,model?vertex_format:0);
        gl::set_uniform_vector(vr_,make_point(m[0],m[1],m[2],0.0f));
        gl::set_uniform_vector(vf_,make_point(m[3],m[4],m[5],0.0f));
        gl::set_uniform_vector(vu_,make_point(m[6],m[7],m[8],0.0f));
        gl::set_uniform_vector(origin_,make_point(m[9],m[10],m[11],1.0f));
    }
    void set_clip(std::array<float,4> const &p,bool enabled=true) {
        gl::set_uniform_vector(clip_,make_point(p[0],p[1],p[2],p[3]));
        gl::set_uniform_integer(clip_enabled_,enabled?1:0);
    }
    void set_fog(point<4,float> params,point<3,float> color) {
        gl::set_uniform_vector(fog_params_,params);
        gl::set_uniform_vector(fog_color_,color);
    }
    void set_color_effects(point<4,float> filter,point<4,float> tint,
                           point<4,float> fade,float light_limit) {
        gl::set_uniform_vector(jk_filter_,filter);
        gl::set_uniform_vector(jk_tint_,tint);
        gl::set_uniform_vector(jk_fade_,fade);
        gl::set_uniform_float(jk_limit_,light_limit);
    }
    void set_model_lighting(float ambient,float mode,
                            point<3,float> cmp,point<3,float> sector_tint) {
        gl::set_uniform_float(model_ambient_,ambient);
        gl::set_uniform_float(model_mode_,mode);
        gl::set_uniform_vector(model_cmp_,cmp);
        gl::set_uniform_vector(model_sector_,sector_tint);
    }
    void set_emission(bool textured,point<4,float> strength,
                      point<2,float> scroll,bool only) {
        gl::set_uniform_integer(emission_sampler_,1);
        gl::set_uniform_integer(emission_enabled_,textured?1:0);
        gl::set_uniform_integer(emission_only_,only?1:0);
        gl::set_uniform_vector(emission_factor_,strength);
        gl::set_uniform_vector(emission_scroll_,scroll);
    }
    void set_material(float width,float height,
        point<4,float> tint,point<2,float> scroll,
        bool textured,float alpha_cutoff)
    {
        gl::set_uniform_integer(sampler_,0);
        gl::set_uniform_integer(has_albedo_,textured?1:0);
        float const reference_width=model_uv_
            ?gpu_3do_model_uv_extent(width):width;
        float const reference_height=model_uv_
            ?gpu_3do_model_uv_extent(height):height;
        gl::set_uniform_vector(uv_scale_,make_point(
            1.0f/std::max(reference_width,1.0f),
            1.0f/std::max(reference_height,1.0f)));
        gl::set_uniform_vector(uv_scroll_,scroll);
        gl::set_uniform_vector(tint_,tint);
        gl::set_uniform_float(alpha_,alpha_cutoff);
    }
};
} // namespace jkgm
