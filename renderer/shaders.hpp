#pragma once

#include "base/filesystem.hpp"
#include "base/span.hpp"
#include "gpu_3do_preview.hpp"
#include "world_cache_lighting.hpp"
#include "glutil/program.hpp"
#include <array>
#include <vector>

namespace jkgm {
    // Configure before constructing any GL material programs. Compile-time
    // sampling choices add no per-draw uniforms or texture-state changes.
    void configure_material_sampling(bool mipmaps,float bias,float normal_bias);

    enum class material_shader_variant {
        full, simple_opaque, simple_alpha, simple_flare, simple_decal, simple_fluid,
        diffuse_opaque, diffuse_alpha, world_simple_opaque, world_simple_alpha,
        hud_only, emission_only, single_sector_ggx_opaque, single_sector_ggx_alpha,
        composite_no_sun, composite_no_spotlight, composite_no_direct_light,
        composite_shared_sun, composite_no_spotlight_shared_sun,
        postfx_vertex_constants, bloom_bilinear, bloom_hierarchy,
        bloom_bilinear_hierarchy, bloom_scale, bloom_downsample,
        hdr_optimized, postfx_vertex_constants_hdr_optimized, impostor_fragment_depth
    };

    class opengl_shader {
    protected:
        gl::program the_program;
        bool dual_multiply=false;

        opengl_shader(std::string const &name,
                      fs::path const &vertex_part,
                      fs::path const &fragment_part,
                      fs::path const &geometry_part = fs::path(),
                      material_shader_variant variant = material_shader_variant::full,
                      bool fused_ssao=false,int grain_style=0,
                      std::string const &fragment_defines={},bool try_dual_multiply=false);

    public:
        bool supports_dual_multiply() const { return dual_multiply; }
        opengl_shader(opengl_shader const &) = delete;
        opengl_shader(opengl_shader &&) = delete;

        opengl_shader &operator=(opengl_shader const &) = delete;
        opengl_shader &operator=(opengl_shader &&) = delete;

        virtual ~opengl_shader() = default;

        void use_program();
    };

    namespace shaders {
        // The second authored layer is independent of runtime albedo fades.
        // Mode zero disables coordinate transforms/sampling; 1..3 are
        // UV, world XY, and local XY respectively.
        struct authored_albedo_uniforms {
            gl::uniform_location_id primary_mode,primary_transform,
                secondary_mode,secondary_transform,secondary_factor,secondary_blend;
            explicit authored_albedo_uniforms(gl::program_view program);
            void set(int primary,point<4,float> primary_uv,
                     int secondary,point<4,float> secondary_uv,
                     point<4,float> factor,int blend);
        };


        // Shared forward-sun state for native transparent triangles and
        // GPU-cached 3DO translucency. Row vectors map world XYZ to shadow UV.
        struct translucent_sun_uniforms {
            gl::uniform_location_id enabled,maps_ready,dynamic_count;
            gl::uniform_location_id skip_specular_shadows;
            gl::uniform_location_id direction,color,split,bias_scale,pcf_radius;
            gl::uniform_location_id dynamic_pcf_radius;
            gl::uniform_location_id near_depth,far_depth,dynamic_depth;
            gl::uniform_location_id sky_aperture_active,sky_aperture_map;
            gl::uniform_location_id sky_aperture_depth_transform;
            gl::uniform_location_id max_distance;
            std::vector<gl::uniform_location_id> x,y,z,rect;
            explicit translucent_sun_uniforms(gl::program_view program);
            void set_skip_specular_shadows(bool skip);
            void set_state(bool active,bool ready,int dynamic,
                           point<3,float> sun_dir,point<4,float> sun_color,
                           float split_distance,float receiver_bias,
                           float max_distance=0.0f);
            void set_pcf_radius(float near_radius,float far_radius);
            void set_dynamic_pcf_radius(float radius);
            void set_sky_aperture(bool active,int sampler,
                                  point<4,float> near_far_depth_transform);
            void set_map(int slot,point<4,float> row_x,point<4,float> row_y,
                         point<4,float> row_z,point<4,float> tile_rect);
        };

        class menu_shader : public opengl_shader {
        private:
            gl::uniform_location_id tex,display_gamma;

        public:
            explicit menu_shader(fs::path const &data_root, bool fullscreen = false);

            void set_menu_sampler(int sampler);
            void set_display_gamma(float exponent);
        };

        // GPU-first cached-world G-buffer shader. Its vertex filename
        // retains 'wireframe' for compatibility; no wireframe fragment
        // debug shader is loaded.
        class world_cache_preview_shader : public opengl_shader {
            gl::uniform_location_id radial_clip_squared;
            float radial_clip_squared_cached=0.0f;
            gl::uniform_location_id view_right,view_forward,view_up,view_origin;
            gl::uniform_location_id projection;
            gl::uniform_location_id world_surface_descriptor_mode,world_surface_descriptor_sampler;
            gl::uniform_location_id world_sector_descriptor_sampler;
            gl::uniform_location_id albedo_sampler,uv_scale,uv_scroll,material_tint,solid_color;
            gl::uniform_location_id albedo2_sampler,albedo_source,albedo_source2,albedo_transition;
            authored_albedo_uniforms authored_albedo;
            gl::uniform_location_id emissive_sampler,emissive_factor,emissive_scroll,has_emissive;
            gl::uniform_location_id displacement_sampler,displacement_factor;
            gl::uniform_location_id emissive_only;
            gl::uniform_location_id solid_fullbright; // palette-indexed GeoMode 3
            gl::uniform_location_id palette_fullbright_sampler,has_palette_fullbright;
            gl::uniform_location_id reflection_surface_sampler,reflection_normal_sampler;
            gl::uniform_location_id reflection_normal2_sampler,reflection_env_sampler;
            gl::uniform_location_id reflection_env2_sampler;
            gl::uniform_location_id reflection_params,reflection_normal_params;
            gl::uniform_location_id normal_mapped_diffuse;
            gl::uniform_location_id reflection_scroll,reflection_scroll2,environment_info;
            gl::uniform_location_id shared_reflection_sampler,shared_reflection_ready;
            gl::uniform_location_id matcap_sampler,matcap_surface_sampler;
            gl::uniform_location_id matcap_params,matcap_enabled,matcap_has_surface,
                matcap_lighting_influence;
            gl::uniform_location_id coat_surface_sampler,coat_normal_sampler;
            gl::uniform_location_id clearcoat_params,clearcoat_enabled;
            gl::uniform_location_id clearcoat_has_surface,clearcoat_has_normal;
            gl::uniform_location_id camera_world_origin,camera_right_axis;
            gl::uniform_location_id camera_forward_axis,camera_up_axis;
            gl::uniform_location_id planar_sampler,planar_ready,planar_plane;
            gl::uniform_location_id planar_camera_origin,planar_camera_right;
            gl::uniform_location_id planar_camera_forward,planar_camera_up;
            gl::uniform_location_id planar_tan_half_fov;
            gl::uniform_location_id alpha_cutout,alpha_cutoff;
            gl::uniform_location_id transparent_pass,alpha_mode,face_opacity;
            gl::uniform_location_id blend_mode;
            gl::uniform_location_id scene_depth_sampler,fluid_thickness,fluid_debug_mode;
            gl::uniform_location_id fog_params,fog_color;
            gl::uniform_location_id sky_mode,sky_horizon,sky_angles;
            gl::uniform_location_id sky_camera_origin,sky_camera_right;
            gl::uniform_location_id sky_camera_forward,sky_camera_up;
            gl::uniform_location_id sky_ceiling_height,sky_offset;
            gl::uniform_location_id sky_face_offset,sky_viewport;
            gl::uniform_location_id num_lights,light_attenuation,jk_light_limit;
            gl::uniform_location_id world_pixel_dynamic_lighting,world_dynamic_light_specular;
            gl::uniform_location_id jk_color_filter,jk_color_tint,jk_color_add_fade;
            std::vector<gl::uniform_location_id> light_position_radius,light_intensity,light_color;
        public:
            translucent_sun_uniforms translucent_sun;
            explicit world_cache_preview_shader(fs::path const &data_root,
                material_shader_variant variant=material_shader_variant::full,
                bool try_dual_multiply=false);
            void set_radial_clip_squared(float radius_squared);
            bool radial_clip_active() const {return radial_clip_squared_cached>0.0f;}
            void set_surface_descriptors(int mode);
            void set_view_matrix(point<4,float> right,point<4,float> forward,
                                 point<4,float> up,point<4,float> origin);
            void set_projection(point<4,float> params);
            void set_texture(float width,float height,
                             point<4,float> tint,point<2,float> scroll,
                             int source=1);
            void set_albedo_transition(int source2,float weight);
            void set_authored_albedo(int primary,point<4,float> primary_uv,
                                     int secondary,point<4,float> secondary_uv,
                                     point<4,float> factor,int blend) {
                authored_albedo.set(primary,primary_uv,secondary,secondary_uv,factor,blend);
            }
            void set_emissive(bool textured,point<4,float> intensity,
                              point<2,float> scroll);
            void set_parallax(float factor);
            void set_solid_color(point<4,float> tint);
            void set_solid_fullbright(bool enabled);
            void set_palette_fullbright(bool enabled);
            void set_normal_mapped_diffuse(bool enabled);
            void set_reflection(point<4,float> material,point<4,float> normals,
                                point<2,float> scroll,point<2,float> scroll2,
                                bool from,bool to,float weight,int mode);
            void set_shared_reflection(bool ready);
            void set_matcap(bool enabled,point<4,float> params,
                            bool has_surface,float lighting_influence);
            void set_clearcoat(bool enabled,point<4,float> params,
                               bool has_surface,bool has_normal);
            void set_reflection_camera(std::array<float,3> const &position,
                                       std::array<float,3> const &right,
                                       std::array<float,3> const &forward,
                                       std::array<float,3> const &up);
            void set_planar_reflection(bool ready,point<4,float> plane,
                                       point<3,float> origin,
                                       point<3,float> right,
                                       point<3,float> forward,
                                       point<3,float> up,
                                       point<2,float> tan_half_fov);
            void set_alpha_cutout(float cutoff);
            void set_scene_depth(int sampler);
            void set_fluid_thickness(float thickness);
            void set_fluid_debug_mode(int mode);
            void set_alpha_policy(bool transparent,int mode,float cutoff,
                                  float native_opacity,int blend=0,
                                  bool emission_only=false);
            void set_fog(point<4,float> params,point<3,float> color);
            void set_sky(int mode,point<4,float> horizon,point<3,float> angles,
                         point<3,float> camera_origin,point<3,float> right,
                         point<3,float> forward,point<3,float> up,
                         float ceiling_height,point<2,float> offset,
                         point<2,float> face_offset,point<2,float> viewport);
            void set_light_brightness_limit(float limit);
            void set_lights(std::vector<world_cache_point_light> const &lights,
                            float attenuation,
                            std::array<std::array<float,3>,64> const &saber_rgb,
                            std::array<bool,64> const &saber_valid);
            void set_specular_lighting(bool pixel_diffuse,bool point_specular);
            // World-cache world-space positions and camera axes are already
            // supplied by set_reflection_camera(). The shared sun binder
            // also calls the 3DO-specific camera setter: no extra state needed.
            void set_translucent_spotlight_camera(
                point<4,float>,point<4,float>,point<4,float>,
                point<4,float>,point<2,float>) {}
            void set_jk_color_effects(point<4,float> filter,point<4,float> tint,
                                      point<4,float> add_fade);
        };

        class game_pass_shader : public opengl_shader {
        private:
            gl::uniform_location_id screen_resolution;

            gl::uniform_location_id features;
            gl::uniform_location_id blend_mode;
            gl::uniform_location_id world_multiply_fog;
            bool world_multiply_active=false;
            gl::uniform_location_id flare_mode;
            gl::uniform_location_id scene_depth;
            gl::uniform_location_id fluid_thickness;

            gl::uniform_location_id albedo_map;
            gl::uniform_location_id albedo_map2;
            gl::uniform_location_id albedo_transition;
            gl::uniform_location_id albedo_factor;

            gl::uniform_location_id emissive_map;
            gl::uniform_location_id emissive_factor;
            gl::uniform_location_id albedo_uv_offset;
            gl::uniform_location_id emissive_uv_offset;
            gl::uniform_location_id normal_map;
            gl::uniform_location_id normal_map2;
            gl::uniform_location_id normal_uv_offset;
            gl::uniform_location_id normal_uv_offset2;
            gl::uniform_location_id normal_params;

            gl::uniform_location_id alpha_cutoff;

            gl::uniform_location_id displacement_map;
            gl::uniform_location_id displacement_factor;

            gl::uniform_location_id fog_params;
            gl::uniform_location_id fog_color;

            gl::uniform_location_id surface_map;
            gl::uniform_location_id env_map;
            gl::uniform_location_id env_map2;
            gl::uniform_location_id env_transition;
            gl::uniform_location_id reflection_params;
            gl::uniform_location_id env_params;
            gl::uniform_location_id sun_direction;
            gl::uniform_location_id sun_color_intensity;

            gl::uniform_location_id camera_right;
            gl::uniform_location_id camera_forward;
            gl::uniform_location_id camera_up;
            gl::uniform_location_id view_params;
            // Forward-only translucent MAT spotlight receivers.
            gl::uniform_location_id translucent_spotlight_count;
            gl::uniform_location_id translucent_spotlight_resolution;
            gl::uniform_location_id translucent_spotlight_camera_origin;
            gl::uniform_location_id translucent_spotlight_camera_right;
            gl::uniform_location_id translucent_spotlight_camera_forward;
            gl::uniform_location_id translucent_spotlight_camera_up;
            gl::uniform_location_id translucent_shadow_slot;
            gl::uniform_location_id translucent_shadow_image;
            gl::uniform_location_id translucent_shadow_near_range;
            gl::uniform_location_id translucent_shadow_angle_bias_scale;
            std::vector<gl::uniform_location_id> translucent_spotlight_images;
            std::vector<gl::uniform_location_id> translucent_spotlight_origins;
            std::vector<gl::uniform_location_id> translucent_spotlight_rights;
            std::vector<gl::uniform_location_id> translucent_spotlight_ups;
            std::vector<gl::uniform_location_id> translucent_spotlight_forwards;
            std::vector<gl::uniform_location_id> translucent_spotlight_intensities;
            std::vector<gl::uniform_location_id> translucent_spotlight_bounds;

        public:
            translucent_sun_uniforms translucent_sun;
        protected:
            game_pass_shader(std::string const &name,
                             fs::path const &vertex_part,
                             fs::path const &fragment_part);

        public:
            void set_screen_resolution(size<2, float> res);

            void set_features(point<4, float> value);
            // 0 normal, 1 additive, 2 multiply, 3 fluid. Absent in opaque.
            void set_blend_mode(int mode);
            void set_world_multiply_fog(bool enabled) {
                world_multiply_active=enabled && supports_dual_multiply();
                if(supports_dual_multiply())
                    gl::set_uniform_integer(world_multiply_fog,world_multiply_active?1:0);
            }
            bool uses_world_multiply_fog() const { return world_multiply_active; }
            void set_fluid_thickness(float absorption);
            void set_flare_mode(bool enabled);
            void set_scene_depth_sampler(int sampler);

            void set_albedo_map_sampler(int sampler);
            void set_albedo_transition(int sampler, point<4, float> params);
            void set_albedo_factor(color factor);

            void set_emissive_map_sampler(int sampler);
            void set_emissive_factor(color_rgb factor);
            void set_uv_offsets(point<2, float> albedo, point<2, float> emissive);
            void set_normal_map_samplers(int first, int second);
            // x/y = strengths, z/w = has first/second layer.
            void set_normal_params(point<4, float> params,
                                   point<2, float> scroll1,
                                   point<2, float> scroll2);

            void set_alpha_cutoff(float cutoff);

            void set_displacement_map_sampler(int sampler);
            void set_surface_map_sampler(int sampler);
            void set_env_map_sampler(int sampler);
            void set_env_transition(int sampler, point<4, float> params);

            // reflection = (strength, roughness, metalness, has surface map)
            // env        = (has environment image, unused, unused, unused)
            void set_reflection(point<4, float> reflection, point<4, float> env);

            // The engine's camera: its axes in world space (w = 1 if available, 0 if not), and
            // view = (tan of half the horizontal field of view, unused, unused, unused)
            // Direction in view-space (toward sun), with w=0 when camera invalid.
            // Color intensity is linear RGB plus brightness in w.
            void set_sun(point<4, float> direction, point<4, float> color_intensity);
            void set_camera(point<4, float> right,
                            point<4, float> forward,
                            point<4, float> up,
                            point<4, float> view);
            void set_displacement_factor(float factor);

            // params = (enabled 0/1, start, end, opacity)
            void set_fog(point<4, float> params, color_rgb color);
            void set_translucent_spotlight_count(int count);
            void set_translucent_shadow(int slot,float near_plane,float far_plane,
                                        float angle_bias_scale);
            void set_translucent_spotlight_camera(
                point<4,float> origin,point<4,float> right,
                point<4,float> forward,point<4,float> up,
                point<2,float> resolution);
            void set_translucent_spotlight(int slot,
                point<4,float> origin,point<4,float> right,
                point<4,float> up,point<4,float> forward,
                point<2,float> strengths,point<4,float> bounds);
        };

        // Isolated first GPU 3DO mesh test: independent of old D3D vertex format.
        class gpu_3do_preview_shader : public opengl_shader {
            gl::uniform_location_id radial_clip_squared;
            float radial_clip_squared_cached=0.0f;
            gl::uniform_location_id view_right,view_forward,view_up,view_origin;
            gl::uniform_location_id sprite_instance_count,sprite_instance_matrix;
            gl::uniform_location_id buffered_instance_offset,articulated_pose_base,rigid_normal_transform;
            gl::uniform_location_id procedural_sprite,procedural_sprite_uv,
                                    procedural_sprite_light;
            gl::uniform_location_id projection;
            gl::uniform_location_id packed_vertex_format;
            gl::uniform_location_id albedo_sampler,emissive_sampler,uv_scale,has_texture,
                                    has_emissive,transparent_pass,blend_mode,alpha_mode,alpha_cutoff,
                                    native_face_opacity,thing_opacity,albedo_factor,emissive_factor,
                                    albedo_scroll,emissive_scroll,fog_params,fog_color,
                                    emissive_only;
            gl::uniform_location_id jk_color_filter,jk_color_tint,jk_color_add_fade;
            gl::uniform_location_id thing_sector_tint_delta;
            gl::uniform_location_id colormap_tint,preparation_debug_route;
            gl::uniform_location_id sector_crossing_count;
            gl::uniform_location_id sector_crossing_per_vertex;
            gl::uniform_location_id sector_crossing_planes;
            gl::uniform_location_id sector_crossing_camera_origin;
            std::vector<gl::uniform_location_id> sector_crossing_info;
            std::vector<gl::uniform_location_id> sector_crossing_bounds_min;
            std::vector<gl::uniform_location_id> sector_crossing_bounds_max;
            std::vector<gl::uniform_location_id> sector_crossing_inner_min;
            std::vector<gl::uniform_location_id> sector_crossing_inner_max;
            std::vector<gl::uniform_location_id> sector_crossing_cmp;
            std::vector<gl::uniform_location_id> sector_crossing_tint;
            gl::uniform_location_id solid_fullbright;
            gl::uniform_location_id palette_fullbright_sampler,has_palette_fullbright;
            gl::uniform_location_id specular_params,normal_specular_params;
            gl::uniform_location_id normal_mapped_diffuse;
            gl::uniform_location_id dynamic_light_specular_enabled;
            gl::uniform_location_id specular_surface_sampler,specular_normal_sampler;
            gl::uniform_location_id specular_normal2_sampler,specular_environment_sampler;
            gl::uniform_location_id specular_environment2_sampler;
            gl::uniform_location_id albedo2_sampler,albedo_transition_info;
            authored_albedo_uniforms authored_albedo;
            gl::uniform_location_id scene_depth_sampler,multiply_receiver,advanced_material_params;
            gl::uniform_location_id smoke_half_resolution;
            gl::uniform_location_id post_exempt_pass;
            gl::uniform_location_id camera_hud_thing;
            gl::uniform_location_id world_lighting_exempt;
            gl::uniform_location_id camera_near_fade;
            gl::uniform_location_id sprite_receiver;
            gl::uniform_location_id sprite_depth_bias,sprite_flare_center;
            gl::uniform_location_id decal_light_texture,decal_occlusion;
            gl::uniform_location_id decal_receiver_lighting;
            gl::uniform_location_id displacement_sampler,displacement_factor;
            gl::uniform_location_id environment_info;
            gl::uniform_location_id probe_map,probe_info;
            gl::uniform_location_id matcap_sampler,matcap_surface_sampler;
            gl::uniform_location_id matcap_params,matcap_enabled,matcap_has_surface,
                matcap_lighting_influence;
            gl::uniform_location_id coat_surface_sampler,coat_normal_sampler;
            gl::uniform_location_id clearcoat_params,clearcoat_enabled;
            gl::uniform_location_id clearcoat_has_surface,clearcoat_has_normal;
            gl::uniform_location_id camera_right_axis,camera_forward_axis,camera_up_axis;
            gl::uniform_location_id sun_direction,sun_color_intensity;
            gl::uniform_location_id normal_specular_scroll,normal_specular_scroll2,local_eye;
            gl::uniform_location_id translucent_spotlight_count;
            gl::uniform_location_id translucent_spotlight_resolution;
            gl::uniform_location_id translucent_spotlight_camera_origin;
            gl::uniform_location_id translucent_spotlight_camera_right;
            gl::uniform_location_id translucent_spotlight_camera_forward;
            gl::uniform_location_id translucent_spotlight_camera_up;
            gl::uniform_location_id translucent_shadow_slot;
            gl::uniform_location_id translucent_shadow_image;
            gl::uniform_location_id translucent_shadow_near_range;
            gl::uniform_location_id translucent_shadow_angle_bias_scale;
            std::vector<gl::uniform_location_id> translucent_spotlight_images;
            std::vector<gl::uniform_location_id> translucent_spotlight_origins;
            std::vector<gl::uniform_location_id> translucent_spotlight_rights;
            std::vector<gl::uniform_location_id> translucent_spotlight_ups;
            std::vector<gl::uniform_location_id> translucent_spotlight_forwards;
            std::vector<gl::uniform_location_id> translucent_spotlight_intensities;
            std::vector<gl::uniform_location_id> translucent_spotlight_bounds;
        public:
            translucent_sun_uniforms translucent_sun;
        private:
            gl::uniform_location_id ambient_light,attenuation_min,num_lights,
                                    jk_light_limit,
                                    pixel_dynamic_lighting,
                                    nonrigid_light_transform,effective_light_mode,
                                    view_space_lights,light_mask_low,light_mask_high;
            std::vector<gl::uniform_location_id> light_position_radius,light_intensity,light_color;
        public:
            static constexpr size_t max_sprite_instances=32;
            explicit gpu_3do_preview_shader(fs::path const &data_root,
                material_shader_variant variant=material_shader_variant::full,
                bool try_dual_multiply=false);
            void set_multiply_receiver(bool enabled) {
                gl::set_uniform_integer(multiply_receiver,enabled?1:0);
            }
            void set_view_matrix(point<4,float> right,point<4,float> forward,
                                 point<4,float> up,point<4,float> origin);
            // Zero count restores the normal draw path.
            void set_sprite_instances(
                std::array<std::array<float,12>,max_sprite_instances> const &models,
                size_t count);
            void set_buffered_instances(int texel_offset);
            void set_articulated_pose_base(int base_plus_one);
            void set_rigid_normal_transform(bool enabled);
            void set_projection(point<4,float> projection_params);
            void set_packed_vertex_format(int format);
            void set_procedural_sprite(int mode,point<4,float> uv,
                                       float extra_light,float light_mode);
            void set_surface(int albedo_source,float width,float height,bool transparent,
                             int blend,int alpha_policy,float cutoff,float face_opacity,
                             point<4,float> tint,point<2,float> scroll,
                             bool emissive_only);
            void set_thing_opacity(float value);
            void set_emissive(bool textured,point<4,float> intensity,
                              point<2,float> scroll);
            void set_fog(point<4,float> params,point<4,float> color);
            void set_light_brightness_limit(float limit);
            void set_lighting(gpu_3do_instance const &instance,
                              bool pixel_lighting,
                              std::array<std::array<float,3>,64> const &saber_rgb,
                              std::array<bool,64> const &saber_valid,
                              std::array<float,12> const *native_view=nullptr,
                              uint64_t light_mask=0,bool upload_lights=true);
            void set_colormap_tint(std::array<float,3> const &tint);
            void set_preparation_debug_route(int route);
            void set_solid_fullbright(bool enabled);
            void set_palette_fullbright(bool enabled);
            void set_thing_sector_tint_delta(std::array<float,3> const &delta);
            void set_sector_crossing(
                gpu_3do_crossing_state const *state,bool enabled,
                bool allow_sector_tint,bool per_vertex);
            void set_sector_crossing_camera_origin(
                std::array<float,3> const &origin);
            void set_local_eye(std::array<float,3> const &eye);
            void set_dynamic_light_specular(bool enabled);
            void set_normal_mapped_diffuse(bool enabled);
            void set_point_specular(point<4,float> material,
                                    point<4,float> normal,
                                    point<2,float> normal_scroll,
                                    point<2,float> normal_scroll2);
            void set_environment(bool from,bool to,float weight,int mode);
            void set_matcap(bool enabled,point<4,float> params,
                            bool has_surface,float lighting_influence);
            void set_clearcoat(bool enabled,point<4,float> params,
                               bool has_surface,bool has_normal);
            void set_probe_reflection(bool ready,int capture_mode);
            void set_albedo_transition(int source2,float weight);
            void set_authored_albedo(int primary,point<4,float> primary_uv,
                                     int secondary,point<4,float> secondary_uv,
                                     point<4,float> factor,int blend) {
                authored_albedo.set(primary,primary_uv,secondary,secondary_uv,factor,blend);
            }
            void set_scene_depth(int sampler);
            void set_smoke_half_resolution(bool enabled);
            void set_translucent_spotlight_count(int count);
            void set_translucent_shadow(int slot,float near_plane,float far_plane,
                                        float angle_bias_scale);
            void set_translucent_spotlight_camera(
                point<4,float> origin,point<4,float> right,
                point<4,float> forward,point<4,float> up,
                point<2,float> resolution);
            void set_translucent_spotlight(int slot,
                point<4,float> origin,point<4,float> right,
                point<4,float> up,point<4,float> forward,
                point<2,float> strengths,point<4,float> bounds);
            void set_post_exempt(bool enabled);
            void set_camera_hud_thing(bool enabled,bool world_depth);
            void set_world_lighting_exempt(bool enabled);
            void set_radial_clip_squared(float radius_squared);
            bool radial_clip_active() const {return radial_clip_squared_cached>0.0f;}
            void set_camera_near_fade(point<3,float> depths);
            void set_sprite_receiver(bool enabled,bool particle_scattering=false);
            void set_sprite_depth_bias(float depth);
            void set_sprite_flare(point<4,float> center);
            void set_decal_receiver_lighting(bool enabled,int light,int ao);
            void set_advanced_material(bool clipped,float fluid_thickness);
            void set_parallax(float factor);
            void set_sun(point<4,float> direction,point<4,float> color_intensity);
            void set_camera_axes(std::array<float,3> const &right,
                                 std::array<float,3> const &forward,
                                 std::array<float,3> const &up);
            void set_jk_color_effects(point<4,float> filter,point<4,float> tint,
                                      point<4,float> add_fade);
        };

        class game_opaque_pass_shader : public game_pass_shader {
        public:
            explicit game_opaque_pass_shader(fs::path const &data_root);
        };

        class game_post_ssao_shader : public opengl_shader {
        public:
            static constexpr int num_kernel_samples = 16;

        private:
            gl::uniform_location_id normal_image;
            gl::uniform_location_id depth_image;
            gl::uniform_location_id noise_image;

            std::vector<gl::uniform_location_id> samples;

        public:
            explicit game_post_ssao_shader(fs::path const &data_root,bool half_res=false);

            void set_normal_sampler(int sampler);
            void set_depth_sampler(int sampler);
            void set_noise_sampler(int sampler);

            void set_samples(span<point<3, float> const> values);
        };

        // Optional depth-only spotlight pass, constructed only when enabled.
        class spotlight_shadow_depth_shader : public opengl_shader {
            gl::uniform_location_id shadow_origin,shadow_right,shadow_up;
            gl::uniform_location_id shadow_forward,shadow_limits;
            gl::uniform_location_id shadow_orthographic;
            gl::uniform_location_id shadow_model_right,shadow_model_forward;
            gl::uniform_location_id shadow_model_up,shadow_model_origin;
            gl::uniform_location_id shadow_instance_count;
            gl::uniform_location_id shadow_instance_right,shadow_instance_forward;
            gl::uniform_location_id shadow_instance_up,shadow_instance_origin;
            bool shadow_instance_active=false; // avoid extra uniform calls on normal draws
            gl::uniform_location_id shadow_use_alpha,shadow_alpha_texture;
            gl::uniform_location_id shadow_alpha_texture_next;
            gl::uniform_location_id shadow_alpha_uv_scale,shadow_alpha_uv_scroll;
            gl::uniform_location_id shadow_alpha_transition,shadow_alpha_cutoff;
            gl::uniform_location_id shadow_alpha_factor;
            gl::uniform_location_id shadow_dither_enabled,shadow_instance_opacity,
                                    shadow_alpha_masked,shadow_caustic_density;
            gl::uniform_location_id shadow_caustic_from_texture,
                shadow_caustic_to_texture,shadow_caustic_color_factor,
                shadow_caustic_color_blend;
            bool cached_dither_enabled_=false,cached_masked_=false;
            float cached_dither_opacity_=-1.0f;
        public:
            explicit spotlight_shadow_depth_shader(fs::path const &data_root);
            void set_light(point<3,float> origin,point<3,float> right,
                           point<3,float> up,point<3,float> forward,
                           point<4,float> limits);
            void set_orthographic_light(point<3,float> origin,
                                        point<3,float> right,
                                        point<3,float> up,
                                        point<3,float> forward,
                                        point<4,float> limits);
            void set_model(point<3,float> right,point<3,float> forward,
                           point<3,float> up,point<3,float> origin);
            static constexpr size_t max_shadow_instances=16;
            // Packed original node transforms for glDrawElementsInstanced.
            void set_instanced_models(
                std::array<std::array<float,12>,max_shadow_instances> const &models,
                size_t count);
            void set_shadow_dither(bool enabled,float opacity,bool masked);
            void set_caustic_density(float coefficient);
            void set_caustic_color(bool textured,bool next_textured,
                point<3,float> tint,float transition);
            void set_shadow_alpha(bool enabled,point<2,float> uv_scale,
                                  point<2,float> uv_scroll,float cutoff,
                                  float factor,bool has_next,float progress);
        };

        class game_post_opaque_composite_shader : public opengl_shader {
        private:
            gl::uniform_location_id color_image;
            gl::uniform_location_id emissive_image;
            gl::uniform_location_id occlusion_image;
            gl::uniform_location_id depth_image,pigment_image;
            gl::uniform_location_id retain_hom_pixels;
            gl::uniform_location_id fog_params;
            gl::uniform_location_id fog_color;
            gl::uniform_location_id normal_image;
            gl::uniform_location_id camera_origin,camera_right,
                                    camera_forward,camera_up;
            gl::uniform_location_id spotlight_count;
            gl::uniform_location_id spotlight_shadow_slot;
            gl::uniform_location_id spotlight_shadow_image;
            gl::uniform_location_id spotlight_shadow_near_range;
            gl::uniform_location_id spotlight_shadow_angle_bias_scale;
            gl::uniform_location_id sun_lighting_active,sun_shadow_active,sun_shadow_image;
            gl::uniform_location_id sun_shadow_direction,sun_shadow_color_intensity;
            gl::uniform_location_id sun_shadow_origin,sun_shadow_right;
            gl::uniform_location_id sun_shadow_up,sun_shadow_forward;
            gl::uniform_location_id sun_shadow_limits;
            gl::uniform_location_id sun_shadow_far_image,sun_shadow_far_origin;
            gl::uniform_location_id sun_shadow_far_right,sun_shadow_far_up;
            gl::uniform_location_id sun_shadow_far_forward,sun_shadow_far_limits;
            gl::uniform_location_id sun_shadow_split;
            gl::uniform_location_id sun_shadow_receiver_bias_scale;
            gl::uniform_location_id sun_shadow_pcf_radius;
            gl::uniform_location_id sun_sky_aperture_active,sun_sky_aperture_map;
            gl::uniform_location_id sun_sky_aperture_depth_transform;
            gl::uniform_location_id sun_max_distance;
            gl::uniform_location_id sun_caustics_active,sun_caustics_time;
            gl::uniform_location_id sun_half_visibility_active,sun_half_visibility_image;
            gl::uniform_location_id sun_dynamic_count,sun_dynamic_image;
            gl::uniform_location_id sun_dynamic_pcf_radius;
            std::vector<gl::uniform_location_id> sun_dynamic_atlas_rects;
            std::vector<gl::uniform_location_id> sun_dynamic_origin;
            std::vector<gl::uniform_location_id> sun_dynamic_right;
            std::vector<gl::uniform_location_id> sun_dynamic_up;
            std::vector<gl::uniform_location_id> sun_dynamic_forward;
            std::vector<gl::uniform_location_id> sun_dynamic_limits;
            std::vector<gl::uniform_location_id> spotlight_images;
            std::vector<gl::uniform_location_id> spotlight_origins;
            std::vector<gl::uniform_location_id> spotlight_rights;
            std::vector<gl::uniform_location_id> spotlight_ups;
            std::vector<gl::uniform_location_id> spotlight_forwards;
            std::vector<gl::uniform_location_id> spotlight_strengths;
            std::vector<gl::uniform_location_id> spotlight_screen_bounds;

        public:
            explicit game_post_opaque_composite_shader(
                fs::path const &data_root,bool half_sun=false,
                material_shader_variant variant=material_shader_variant::full,
                bool fused_ssao=false);

            void set_color_sampler(int sampler);
            void set_emissive_sampler(int sampler);
            void set_occlusion_sampler(int sampler);
            void set_depth_sampler(int sampler);
            void set_pigment_sampler(int sampler);
            void set_coverage_normal_sampler(int sampler);
            void set_retain_hom_pixels(bool enabled);
            void set_fog(point<4,float> params,color_rgb fog);
            void set_projector_camera(point<4,float> origin,
                                      point<4,float> right,point<4,float> forward,
                                      point<4,float> up);
            void set_spotlight_count(int count);
            void set_spotlight_shadow(int slot,float near_plane,float far_plane,
                                      float angle_bias_scale);
            void set_sun_shadow(bool lighting_enabled,bool shadows_enabled,
                                point<3,float> direction,
                                point<4,float> color_intensity,
                                point<3,float> origin,point<3,float> right,
                                point<3,float> up,point<3,float> forward,
                                point<3,float> limits);
            void set_sun_shadow_far(point<3,float> origin,point<3,float> right,
                                    point<3,float> up,point<3,float> forward,
                                    point<3,float> limits,float split);
            void set_sun_shadow_receiver_bias_scale(float scale);
            void set_sun_shadow_pcf_radius(float near_radius,float far_radius);
            void set_sun_sky_aperture(bool active,int sampler,
                                     point<4,float> near_far_depth_transform);
            void set_sun_caustics(bool enabled,float time_seconds);
            void set_sun_max_distance(float distance);
            void set_sun_half_visibility(bool active,int sampler,bool fast_normal_match=false);
            void set_sun_dynamic_count(int count);
            void set_sun_dynamic_pcf_radius(float radius);
            void set_sun_dynamic_atlas_rect(int slot,point<4,float> rect);
            void set_sun_dynamic(int slot,point<3,float> origin,
                                 point<3,float> right,point<3,float> up,
                                 point<3,float> forward,point<3,float> limits);
            void set_spotlight(int slot,point<4,float> origin,
                               point<4,float> right,point<4,float> up,
                               point<4,float> forward,
                               point<2,float> intensities,
                               point<4,float> screen_bounds);
        };

        class game_transparency_pass_shader : public game_pass_shader {
        public:
            explicit game_transparency_pass_shader(
                fs::path const &data_root);
        };

        // Packed half-resolution AO blur and full-resolution bilateral
        // reconstruction. Construct only for the opt-in experiment.
        class post_ssao_half_blur_shader : public opengl_shader {
            gl::uniform_location_id source_image;
        public:
            explicit post_ssao_half_blur_shader(fs::path const &data_root);
            void set_source_sampler(int sampler);
        };

        class post_ssao_half_upsample_shader : public opengl_shader {
            gl::uniform_location_id source_image,normal_image,depth_image;
        public:
            explicit post_ssao_half_upsample_shader(fs::path const &data_root);
            void set_source_sampler(int sampler);
            void set_normal_sampler(int sampler);
            void set_depth_sampler(int sampler);
        };

        class post_box4_shader : public opengl_shader {
        private:
            gl::uniform_location_id fbuf_image;
            gl::uniform_location_id normal_image;
            gl::uniform_location_id depth_image;

        public:
            explicit post_box4_shader(fs::path const &data_root);

            void set_fbuf_sampler(int sampler);
            void set_normal_sampler(int sampler);
            void set_depth_sampler(int sampler);
        };

        class post_gauss_shader : public opengl_shader {
        public:
            using opengl_shader::opengl_shader;

            virtual void set_fbuf_sampler(int sampler) = 0;
            virtual void set_blur_direction(direction<2, int> dir) = 0;
        };

        class post_gauss3_shader : public post_gauss_shader {
        private:
            gl::uniform_location_id fbuf_image;
            gl::uniform_location_id blur_direction;

        public:
            explicit post_gauss3_shader(fs::path const &data_root);

            void set_fbuf_sampler(int sampler) override;
            void set_blur_direction(direction<2, int> dir) override;
        };

        class post_gauss7_shader : public post_gauss_shader {
        private:
            gl::uniform_location_id fbuf_image;
            gl::uniform_location_id blur_direction;

        public:
            explicit post_gauss7_shader(fs::path const &data_root);

            void set_fbuf_sampler(int sampler) override;
            void set_blur_direction(direction<2, int> dir) override;
        };

        class post_gauss9_shader : public post_gauss_shader {
        private:
            gl::uniform_location_id fbuf_image;
            gl::uniform_location_id blur_direction;

        public:
            explicit post_gauss9_shader(fs::path const &data_root);

            void set_fbuf_sampler(int sampler) override;
            void set_blur_direction(direction<2, int> dir) override;
        };

        class post_gauss15_shader : public post_gauss_shader {
        private:
            gl::uniform_location_id fbuf_image;
            gl::uniform_location_id blur_direction;

        public:
            explicit post_gauss15_shader(fs::path const &data_root);

            void set_fbuf_sampler(int sampler) override;
            void set_blur_direction(direction<2, int> dir) override;
        };

        // Optional bloom-only program; leave other Gaussian users untouched.
        class post_bloom_gauss_shader : public post_gauss_shader {
        private:
            gl::uniform_location_id fbuf_image,blur_direction;
            gl::uniform_location_id coarse_image,coarse_enabled,layer_weight;
            gl::uniform_location_id bloom_offsets;
            int kernel_taps;
        public:
            post_bloom_gauss_shader(fs::path const &data_root,int taps,
                                    bool bilinear,bool hierarchy);
            void set_fbuf_sampler(int sampler) override;
            void set_blur_direction(direction<2,int> dir) override;
            void set_accumulation(int sampler,bool enabled,float weight);
        };

        class post_low_pass_shader : public opengl_shader {
        private:
            gl::uniform_location_id fbuf_image;
            gl::uniform_location_id exposure_image,exposure_enabled;
            gl::uniform_location_id hdr_exposure_compensation;

        public:
            explicit post_low_pass_shader(fs::path const &data_root);

            void set_fbuf_sampler(int sampler);
            void set_exposure(int sampler,bool adaptive,float compensation_ev);
        };

        class post_scale_shader : public opengl_shader {
        private:
            gl::uniform_location_id fbuf_image;
            gl::uniform_location_id fused_bloom_first_pass;
            gl::uniform_location_id exposure_image,exposure_enabled;
            gl::uniform_location_id hdr_exposure_compensation;

        public:
            explicit post_scale_shader(fs::path const &data_root,bool bloom_fast=false,
                                       bool bloom_downsample=false);

            void set_fbuf_sampler(int sampler);
            void set_fused_bloom(bool first_pass,int exposure_sampler,
                                 bool adaptive,float compensation_ev);
        };

        // Pre-multiplied half-size fluid SPR layer -> full-size scene.
        class post_smoke_composite_shader : public opengl_shader {
        private:
            gl::uniform_location_id smoke_image,opaque_depth;
        public:
            explicit post_smoke_composite_shader(fs::path const &data_root);
            void set_samplers(int smoke_sampler,int depth_sampler);
        };

        class post_spatial_blur_shader : public opengl_shader {
        private:
            gl::uniform_location_id source_image;
            gl::uniform_location_id depth_image;
            gl::uniform_location_id blur_axis;
            gl::uniform_location_id screen_size;
            gl::uniform_location_id distance_params;
            gl::uniform_location_id peripheral_params;
            // Only present in the standard half-resolution shader.
            gl::uniform_location_id output_size;

        public:
            explicit post_spatial_blur_shader(fs::path const &data_root,
                                              bool half_resolution=false);
            void set_source_sampler(int sampler);
            void set_depth_sampler(int sampler);
            void set_blur_axis(int axis);
            void set_screen_size(size<2, float> dims);
            void set_output_size(size<2,float> output_dims);
            void set_distance_params(point<4, float> params);
            void set_peripheral_params(point<4, float> params);
        };

        // Full-resolution, depth-guided reconstruction from a half-res
        // blurred source. Tone mapping remains in post_to_srgb.frag.
        class post_spatial_blur_reconstruct_shader : public opengl_shader {
        private:
            gl::uniform_location_id blur_image, original_image, depth_image;
            gl::uniform_location_id screen_size, distance_params, peripheral_params;
        public:
            explicit post_spatial_blur_reconstruct_shader(fs::path const &data_root);
            void set_inputs(int blur_sampler,int original_sampler,int depth_sampler);
            void set_screen_size(size<2,float> dims);
            void set_distance_params(point<4,float> params);
            void set_peripheral_params(point<4,float> params);
        };

        class post_fxaa_shader : public opengl_shader {
            gl::uniform_location_id scene_image, grain_params;
        public:
            explicit post_fxaa_shader(fs::path const &data_root)
                : opengl_shader("post_fxaa",data_root / "shaders/postprocess.vert",
                                data_root / "shaders/post_fxaa.frag")
                , scene_image(gl::get_uniform_location(the_program,"scene_image"))
                , grain_params(gl::get_uniform_location(the_program,"grain_params"))
            {}
            void set_inputs(int sampler,point<4,float> grain)
            {
                gl::set_uniform_integer(scene_image,sampler);
                gl::set_uniform_vector(grain_params,grain);
            }
        };

        class post_frame_blend_shader : public opengl_shader {
        private:
            gl::uniform_location_id current_image;
            gl::uniform_location_id history_image;
            gl::uniform_location_id blend_strength;
            gl::uniform_location_id retro_palette_sampler,retro_palette_enabled,display_gamma;

        public:
            explicit post_frame_blend_shader(fs::path const &data_root);
            void set_current_sampler(int sampler);
            void set_history_sampler(int sampler);
            void set_blend_strength(float strength);
            void set_retro_palette(int sampler,bool enabled);
            void set_display_gamma(float exponent);
        };

        // One-pixel GPU reduction / temporal eye-adaptation shader.
        class post_auto_exposure_shader : public opengl_shader {
            gl::uniform_location_id scene_image, previous_exposure, exposure_params;
        public:
            explicit post_auto_exposure_shader(fs::path const &data_root);
            void set_inputs(int scene_sampler,int history_sampler);
            // sensitivity, dt seconds, has_history, reserved
            void set_params(point<4,float> params);
        };

        class post_to_srgb_shader : public opengl_shader {
        public:
            static constexpr int num_bloom_layers = 5;

        private:
            gl::uniform_location_id fbuf_image;
            gl::uniform_location_id grain_params,grain_noise_image;
            gl::uniform_location_id color_grading_lut,color_grading_size,color_grading_next,color_grading_next_size,color_grading_mix,color_grading_strength;
            gl::uniform_location_id vignette_params;
            gl::uniform_location_id rgb_split_pixels;
            gl::uniform_location_id brightness;
            gl::uniform_location_id contrast;
            gl::uniform_location_id saturation;
            gl::uniform_location_id exposure_image,exposure_enabled;
            gl::uniform_location_id hdr_enabled,hdr_exposure_compensation,hdr_shadow_softness;
            gl::uniform_location_id hdr_color_crispness;
            std::vector<gl::uniform_location_id> bloom_fbuf;
            std::vector<gl::uniform_location_id> bloom_weight;

        public:
            explicit post_to_srgb_shader(fs::path const &data_root,
                                         bool vertex_constants=false,
                                         int grain_style=0,bool hdr_optimized=false);

            void set_fbuf_sampler(int sampler);
            void set_hdr(int sampler,bool hdr,bool adaptive,float compensation_ev,
                         float shadow_softness,float color_crispness);
            void set_bloom_samplers(span<int const> samplers);
            void set_bloom_weights(span<float const> weights);

            // params = (amount, size in pixels, frame seed, unused)
            void set_film_grain(point<4, float> params);
            void set_grain_noise_sampler(int sampler);
            void set_color_grading(int sampler,int size,int next_sampler,int next_size,float mix,float strength);

            // params = (red, green, blue, strength)
            void set_vignette(point<4, float> params);

            // Pixel displacement of red and blue at the viewport corners.
            void set_rgb_split(float pixels);

            void set_color_filter(float brightness_value, float contrast_value, float saturation_value);
        };
    }
}
