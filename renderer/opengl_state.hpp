#pragma once

#include "base/filesystem.hpp"
#include "common/config.hpp"
#include "glutil/buffer.hpp"
#include "glutil/framebuffer.hpp"
#include "glutil/program.hpp"
#include "glutil/renderbuffer.hpp"
#include "glutil/shader.hpp"
#include "glutil/texture.hpp"
#include "glutil/vertex_array.hpp"
#include "shaders.hpp"
#include "color_lut_runtime.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace jkgm {
    class post_model {
    public:
        gl::vertex_array vao;
        gl::buffer vb;
        gl::buffer ib;
        unsigned int num_indices = 6U;

        post_model();
    };

    class overlay_model {
    public:
        gl::vertex_array vao;
        gl::buffer vb;
        gl::buffer tcb;
        gl::buffer ib;
        unsigned int num_indices = 6U;

        overlay_model(size<2, int> scr_res, box<2, int> actual_menu_area);
    };

    class hud_model {
    public:
        gl::vertex_array vao;
        gl::buffer vb;
        gl::buffer tcb;
        gl::buffer ib;
        unsigned int num_indices = 0U;

        hud_model(size<2, int> scr_res,
                  size<2, int> int_scr_res,
                  box<2, int> actual_scr_area,
                  float scale);
    };

    class post_buffer {
    public:
        gl::framebuffer fbo;
        gl::texture tex;
        box<2, int> viewport;

        bool packed_rgb=false;
        explicit post_buffer(size<2, int> dims,bool packed=false);
    };

    class hdr_stack_em {
    public:
        post_buffer a;
        post_buffer b;
        int taps;
        float weight;

        hdr_stack_em(size<2, int> dims, int taps, float weight,bool packed=false);
    };

    class hdr_stack {
    public:
        std::vector<hdr_stack_em> elements;

        explicit hdr_stack(size<2, int> dims,bool packed=false);
    };

    struct alignas(32) triangle_buffer_vertex {
        point<4, float> pos;
        point<2, float> texcoords;
        jkgm::color col;
        direction<3, float> normal;
    };

    class triangle_buffer_model {
    private:
        gl::buffer vbo;
        unsigned int vb_capacity = 0U;

    public:
        gl::vertex_array vao;

        span<triangle_buffer_vertex> mmio;
        int num_vertices = 0;

        triangle_buffer_model();

        void maybe_grow_buffers(unsigned int new_capacity);
        void update_buffers();
    };

    struct triangle_buffer_models {
        triangle_buffer_model world_trimdl;
        triangle_buffer_model world_transparent_trimdl;
        triangle_buffer_model flare_trimdl;
        triangle_buffer_model gun_trimdl;
        triangle_buffer_model gun_transparent_trimdl;
        triangle_buffer_model overlay_trimdl;
    };

    class triangle_buffer_sequence {
    private:
        std::vector<triangle_buffer_models> trimdls;
        std::vector<triangle_buffer_models>::iterator it;

    public:
        triangle_buffer_sequence();

        triangle_buffer_models *get_current();
        void swap_next();
    };

    struct color_grading_resource {
        color_lut_data data;
        gl::texture texture;
    };
    struct color_grading_state {
        using resource=std::shared_ptr<color_grading_resource>;
        struct entry {resource image;uint64_t used=0;};
        std::map<std::string,entry> cache;
        resource from,to;
        uint64_t generation=~uint64_t(0),serial=0;
        double start=0;
        float duration=0;
        animated_floats<1> strength{std::array<float,1>{1.f}};
    };
    struct opengl_state {
        fs::path data_root;
        // Master optional post-processing switch (color-space conversion stays active).
        bool enable_post = true;
        bool enable_color_grading = true;
        color_grading_state color_grading;
        bool enable_blur = true;
        bool enable_trails = true;
        bool auto_exposure_scene = false;
        bool enable_hdr = false;
        float auto_exposure_sensitivity = 0.0f;
        float hdr_exposure_compensation = 0.5f;
        float hdr_shadow_softness = 0.6f;
        float hdr_color_crispness = 0.0f;

        shaders::menu_shader menu_program;
        // Fullscreen copy uses position-derived UVs (post_model has no UV attribute).
        shaders::menu_shader menu_present_program;

        shaders::game_opaque_pass_shader game_opaque_pass_program;
        std::unique_ptr<shaders::gpu_3do_preview_shader> gpu_3do_preview_program;
        std::unique_ptr<shaders::gpu_3do_preview_shader> multiply_program;
        std::unique_ptr<shaders::gpu_3do_preview_shader> multiply_diffuse_program;
        std::unique_ptr<shaders::world_cache_preview_shader> multiply_world_program;
        std::unique_ptr<shaders::gpu_3do_preview_shader> gpu_3do_simple_opaque_program;
        std::unique_ptr<shaders::gpu_3do_preview_shader> gpu_3do_simple_alpha_program;
        std::unique_ptr<shaders::gpu_3do_preview_shader> gpu_3do_simple_flare_program;
        std::unique_ptr<shaders::gpu_3do_preview_shader> gpu_3do_simple_decal_program;
        std::unique_ptr<shaders::gpu_3do_preview_shader> gpu_3do_simple_fluid_program;
        std::unique_ptr<shaders::gpu_3do_preview_shader> gpu_3do_diffuse_opaque_program;
        std::unique_ptr<shaders::gpu_3do_preview_shader> gpu_3do_diffuse_alpha_program;
        std::unique_ptr<shaders::gpu_3do_preview_shader> gpu_3do_single_sector_ggx_opaque_program;
        std::unique_ptr<shaders::gpu_3do_preview_shader> gpu_3do_single_sector_ggx_alpha_program;
        std::unique_ptr<shaders::gpu_3do_preview_shader> gpu_3do_hud_only_program;
        std::unique_ptr<shaders::gpu_3do_preview_shader> gpu_3do_emission_only_program;
        std::unique_ptr<shaders::world_cache_preview_shader> world_cache_preview_program;
        std::unique_ptr<shaders::world_cache_preview_shader> world_cache_simple_opaque_program;
        std::unique_ptr<shaders::world_cache_preview_shader> world_cache_simple_alpha_program;
        shaders::game_post_ssao_shader game_post_ssao_program;
        std::unique_ptr<shaders::game_post_ssao_shader>
            game_post_ssao_half_program;
        std::unique_ptr<shaders::post_ssao_half_blur_shader>
            post_ssao_half_blur_program;
        std::unique_ptr<shaders::post_ssao_half_upsample_shader>
            post_ssao_half_upsample_program;
        shaders::game_post_opaque_composite_shader game_post_opaque_composite_program;
        std::unique_ptr<shaders::game_post_opaque_composite_shader>
            game_post_opaque_no_sun_program,game_post_opaque_no_spotlight_program,
            game_post_opaque_no_direct_light_program;
        std::unique_ptr<shaders::game_post_opaque_composite_shader>
            game_post_opaque_half_sun_program;
        std::unique_ptr<shaders::spotlight_shadow_depth_shader> spotlight_shadow_depth_program;
        shaders::game_transparency_pass_shader game_transparency_pass_program;

        shaders::post_box4_shader post_box4;
        shaders::post_gauss3_shader post_gauss3;
        shaders::post_gauss7_shader post_gauss7;
        shaders::post_gauss9_shader post_gauss9;
        shaders::post_gauss15_shader post_gauss15;
        shaders::post_low_pass_shader post_low_pass;
        shaders::post_scale_shader post_scale;
        std::unique_ptr<shaders::post_scale_shader> post_bloom_fast_scale;
        std::unique_ptr<shaders::post_scale_shader> post_bloom_downsample;
        std::array<std::unique_ptr<shaders::post_bloom_gauss_shader>,4> post_bloom_gauss;
        bool bloom_hierarchical_accumulation=false;
        std::unique_ptr<shaders::post_smoke_composite_shader> post_smoke_composite;
        shaders::post_to_srgb_shader post_to_srgb;
        std::unique_ptr<shaders::post_fxaa_shader> post_fxaa;
        shaders::post_auto_exposure_shader post_auto_exposure;
        shaders::post_frame_blend_shader post_frame_blend;
        shaders::post_spatial_blur_shader post_spatial_blur;
        // Optimized half-resolution blur; full-res shader for scissor fallback.
        std::unique_ptr<shaders::post_spatial_blur_shader> post_spatial_blur_fast;
        std::unique_ptr<shaders::post_spatial_blur_reconstruct_shader>
            post_spatial_blur_reconstruct;

        post_model postmdl;
        overlay_model menumdl;
        hud_model hudmdl;
        triangle_buffer_sequence tribuf;

        gl::texture retro_lut_texture;
        std::array<uint8_t,768> retro_source_palette{};
        bool retro_lut_valid=false,retro_mode_active=false;
        float display_gamma_exponent=1.0f;
        bool final_presentation_staged() const {
            return retro_mode_active || display_gamma_exponent!=1.0f;
        }
        bool retro_diagnostic_logged=false,retro_read_failure_logged=false;
        uint32_t retro_logged_identity_cmp=0,retro_logged_world_cmp=0;
        uint32_t retro_logged_world_address=0;

        gl::texture menu_texture;
        std::vector<color_rgba8> menu_texture_data;

        gl::texture hud_texture_a;
        gl::texture_view hud_texture_front;

        post_buffer screen_postbuffer1;
        post_buffer screen_postbuffer2;
        // Allocated when sun shadows are configured for quarter-pixel visibility.
        std::unique_ptr<post_buffer> sun_half_visibility;
        // Allocate lazily for Retro or display gamma. This buffer contains
        // the linear scene PLUS both HUD layers before final presentation.
        std::unique_ptr<post_buffer> retro_present_buffer;

        // Fully GPU-resident 1x1 logarithmic luminance adaptation (no readback).
        post_buffer auto_exposure_a;
        post_buffer auto_exposure_b;
        bool auto_exposure_next_a = true;
        bool auto_exposure_history_valid = false;
        std::chrono::steady_clock::time_point auto_exposure_last_frame{};

        // Separable spatial blur works in linear HDR before final post processing.
        post_buffer spatial_blur_work;
        post_buffer spatial_blur_result;
        // Half-resolution horizontal/vertical targets for standard blur.
        std::unique_ptr<post_buffer> spatial_blur_half_work;
        std::unique_ptr<post_buffer> spatial_blur_half_result;

        // Final post-processed frame is staged in screen_postbuffer1. These two
        // buffers alternate to preserve the accumulated previous output.
        post_buffer frame_blend_history_a;
        post_buffer frame_blend_history_b;
        bool frame_blend_use_a = true;
        bool frame_blend_history_valid = false;
        uint64_t frame_blend_generation = 0;

        hdr_stack bloom_layers;

        opengl_state(size<2, int> screen_res,
                     size<2, int> internal_screen_res,
                     box<2, int> actual_screen_area,
                     box<2, int> actual_menu_area,
                     config const *the_config);
    };
}