#include "renderer_compositor_bloom.hpp"
#include "math/colors.hpp"
#include "base/log.hpp"
#include "opengl_state.hpp"
#include "frameblend.hpp"
#include "postfx.hpp"
#include "auto_exposure.hpp"
#include "color_grading.hpp"
#include "glad/gl.h"

void jkgm::renderer_compositor_bloom::end_frame(opengl_state *ogs,
                                                size<2, int> screen_size,
                                                gl::texture_view composed_screen,
                                                postfx_gpu_profile *timing)
{
    if(timing)timing->timestamp(postfx_exposure,true);
    update_auto_exposure(ogs,composed_screen);
    if(timing)timing->timestamp(postfx_exposure,false);
    if(timing)timing->timestamp(postfx_bloom,true);

    // Optimized fused bloom and redundant-clear elimination are standard.
    // Scissored FBO draws cannot overwrite all pixels: preserve the safe path.
    bool const full_viewport=glIsEnabled(GL_SCISSOR_TEST)==GL_FALSE;
    bool const bilinear=full_viewport && bool(ogs->post_bloom_fast_scale);
    bool const hierarchical=full_viewport && ogs->bloom_hierarchical_accumulation;
    int const bloom_path=(bilinear?1:0)|(hierarchical?2:0);
    if(bloom_path!=last_bloom_path) {
        LOG_INFO("BLOOM active bilinear=",bilinear?1:0,
                 " hierarchical=",hierarchical?1:0,
                 " scissored=",full_viewport?0:1);
        last_bloom_path=bloom_path;
    }
    if(full_viewport) {
        // A skipped clear is safe only if each pass overwrites ALL pixels.
        // In particular, retained GL blending would otherwise accumulate
        // previous-frame bloom data into the temporary FBOs.
        gl::disable(gl::capability::blend);
        gl::disable(gl::capability::depth_test);
    }
    gl::bind_vertex_array(ogs->postmdl.vao);
    if(!full_viewport) {
        // Scissored fallback: extract full-resolution bloom first.
        gl::bind_framebuffer(gl::framebuffer_bind_target::any,
                             ogs->screen_postbuffer2.fbo);
        gl::set_viewport(make_box(make_point(0,0),screen_size));
        if(!full_viewport) {
            gl::set_clear_color(solid(colors::black));
            gl::clear({gl::clear_flag::color,gl::clear_flag::depth});
        }
        ogs->post_low_pass.use_program();
        ogs->post_low_pass.set_fbuf_sampler(0);
        bind_bloom_exposure(ogs);
        gl::set_active_texture_unit(0);
        gl::bind_texture(gl::texture_bind_target::texture_2d,composed_screen);
        gl::draw_elements(gl::element_type::triangles,
                          ogs->postmdl.num_indices,gl::index_type::uint32);
    }

    // Normally threshold source pixels within the first downsample shader,
    // avoiding a full-resolution intermediate bright-pass texture.
    gl::texture_view src_tx=full_viewport
        ?composed_screen:gl::texture_view(ogs->screen_postbuffer2.tex);
    bool const adaptive=auto_exposure_enabled(ogs) &&
                        ogs->auto_exposure_history_valid;
    if(full_viewport) {
        gl::set_active_texture_unit(1);
        gl::bind_texture(gl::texture_bind_target::texture_2d,
            adaptive
                ?(ogs->auto_exposure_next_a
                    ?gl::texture_view(ogs->auto_exposure_b.tex)
                    :gl::texture_view(ogs->auto_exposure_a.tex))
                :gl::default_texture);
        gl::set_active_texture_unit(0);
    }
    auto &scale=bilinear?*ogs->post_bloom_fast_scale:ogs->post_scale;
    scale.use_program();
    scale.set_fbuf_sampler(0);
    unsigned level=0U;
    for(auto &hdr_stack_em : ogs->bloom_layers.elements) {
        if(bilinear && level==1U) {
            ogs->post_bloom_downsample->use_program();
            ogs->post_bloom_downsample->set_fbuf_sampler(0);
        }
        if(!bilinear || level==0U)
            scale.set_fused_bloom(full_viewport && level==0U,1,
                adaptive,hdr_enabled(ogs)?ogs->hdr_exposure_compensation:0.0f);
        gl::bind_framebuffer(gl::framebuffer_bind_target::any,
                             hdr_stack_em.a.fbo);
        gl::set_viewport(hdr_stack_em.a.viewport);
        if(!full_viewport) {
            gl::set_clear_color(solid(colors::black));
            gl::clear({gl::clear_flag::color,gl::clear_flag::depth});
        }
        gl::bind_texture(gl::texture_bind_target::texture_2d,src_tx);
        gl::draw_elements(gl::element_type::triangles,
                          ogs->postmdl.num_indices,gl::index_type::uint32);
        src_tx=hdr_stack_em.a.tex;
        ++level;
    }

    // Blur:
    gl::set_active_texture_unit(0);

    auto &layers=ogs->bloom_layers.elements;
    for(size_t step=0;step<layers.size();++step) {
        size_t const index=hierarchical?layers.size()-1U-step:step;
        auto &hdr_stack_em=layers[index];
        size_t kernel=0;
        shaders::post_gauss_shader *curr_prog = &ogs->post_gauss3;
        switch(hdr_stack_em.taps) {
        case 15:
            curr_prog = &ogs->post_gauss15;
            kernel=3U;
            break;

        case 9:
            curr_prog = &ogs->post_gauss9;
            kernel=2U;
            break;

        case 7:
            curr_prog = &ogs->post_gauss7;
            kernel=1U;
            break;

        default:
        case 3:
            curr_prog = &ogs->post_gauss3;
            break;
        }

        auto *fast=(bilinear || hierarchical)?ogs->post_bloom_gauss[kernel].get():nullptr;
        if(fast)curr_prog=fast;
        curr_prog->use_program();
        curr_prog->set_fbuf_sampler(0);
        if(hierarchical) {
            // Horizontal pass stays unweighted; no texture feedback.
            fast->set_accumulation(1,false,1.0f);
            gl::set_active_texture_unit(1);
            gl::bind_texture(gl::texture_bind_target::texture_2d,gl::default_texture);
            gl::set_active_texture_unit(0);
        }

        // Blur horizontally
        gl::bind_framebuffer(gl::framebuffer_bind_target::any, hdr_stack_em.b.fbo);
        gl::set_viewport(hdr_stack_em.b.viewport);

        if(!full_viewport) {
            gl::set_clear_color(solid(colors::black));
            gl::clear({gl::clear_flag::color,gl::clear_flag::depth});
        }
        curr_prog->set_blur_direction(make_direction(1, 0));
        gl::bind_texture(gl::texture_bind_target::texture_2d, hdr_stack_em.a.tex);
        gl::draw_elements(
            gl::element_type::triangles, ogs->postmdl.num_indices, gl::index_type::uint32);

        // Blur vertically
        gl::bind_framebuffer(gl::framebuffer_bind_target::any, hdr_stack_em.a.fbo);

        if(!full_viewport) {
            gl::set_clear_color(solid(colors::black));
            gl::clear({gl::clear_flag::color,gl::clear_flag::depth});
        }
        curr_prog->set_blur_direction(make_direction(0, 1));
        if(hierarchical) {
            // Vertical blur writes the weighted current layer plus the
            // already accumulated coarser image. Distinct source/FBO.
            bool const has_coarse=index+1U<layers.size();
            fast->set_accumulation(1,has_coarse,hdr_stack_em.weight);
            gl::set_active_texture_unit(1);
            gl::bind_texture(gl::texture_bind_target::texture_2d,
                has_coarse?gl::texture_view(layers[index+1U].a.tex):gl::default_texture);
            gl::set_active_texture_unit(0);
        }
        gl::bind_texture(gl::texture_bind_target::texture_2d, hdr_stack_em.b.tex);
        gl::draw_elements(
            gl::element_type::triangles, ogs->postmdl.num_indices, gl::index_type::uint32);
    }

    if(timing) {
        timing->timestamp(postfx_bloom,false);
        timing->timestamp(postfx_final,true);
    }
    // The inactive-trail fast path writes directly to the window, skipping
    // both full-resolution history passes. A future trail fade enters the
    // history path on its first frame; Retro always retains its HUD staging.
    bool const direct_present=frame_blend_can_present_directly(ogs);
    bool const spatial_aa=use_spatial_aa(ogs);
    if(direct_present && !spatial_aa) {
        gl::bind_framebuffer(gl::framebuffer_bind_target::any,
            ogs->final_presentation_staged() && ogs->retro_present_buffer
                ?ogs->retro_present_buffer->fbo:gl::default_framebuffer);
        ogs->frame_blend_history_valid=false;
    }
    else {
        gl::bind_framebuffer(gl::framebuffer_bind_target::any,
                             ogs->screen_postbuffer1.fbo);
    }
    gl::set_viewport(make_box(make_point(0, 0), screen_size));

    gl::set_clear_color(solid(colors::black));
    gl::clear({gl::clear_flag::color, gl::clear_flag::depth});
    gl::disable(gl::capability::depth_test);
    gl::disable(gl::capability::cull_face);
    gl::disable(gl::capability::blend);

    // Render the finished post-processed presentation (including bloom and
    // optional effects) into linear HDR staging. Frame blending/presentation
    // happens in the shared final pass after this shader completes.
    ogs->post_to_srgb.use_program();
    ogs->post_to_srgb.set_fbuf_sampler(0);
    bind_auto_exposure(ogs);
    bind_color_grading(ogs);

    gl::set_active_texture_unit(0);
    gl::bind_texture(gl::texture_bind_target::texture_2d, composed_screen);

    std::array<int, shaders::post_to_srgb_shader::num_bloom_layers> bloom_samplers;
    std::array<float, shaders::post_to_srgb_shader::num_bloom_layers> bloom_weights;

    int curr_sampler = 1;
    for(int i = 0; i < shaders::post_to_srgb_shader::num_bloom_layers; ++i) {
        auto const &hdr_stack_em = ogs->bloom_layers.elements.at(i);

        if(hierarchical && i!=0) {
            // Existing uniform-zero branches skip all unused layer fetches.
            bloom_samplers.at(i)=1;
            bloom_weights.at(i)=0.0f;
        }
        else {
            bloom_samplers.at(i) = curr_sampler;
            gl::set_active_texture_unit(curr_sampler);
            gl::bind_texture(gl::texture_bind_target::texture_2d, hdr_stack_em.a.tex);
            ++curr_sampler;
            bloom_weights.at(i) = hierarchical?1.0f:hdr_stack_em.weight;
        }
    }

    ogs->post_to_srgb.set_bloom_samplers(make_span(bloom_samplers));
    ogs->post_to_srgb.set_bloom_weights(make_span(bloom_weights));
    auto const grain=apply_post_fx(ogs->post_to_srgb,ogs->enable_post,spatial_aa);

    gl::draw_elements(
        gl::element_type::triangles, ogs->postmdl.num_indices, gl::index_type::uint32);

    if(timing) {
        timing->timestamp(postfx_final,false);
        timing->timestamp(postfx_antialiasing,true);
    }
    if(spatial_aa)
        present_spatial_aa(ogs,screen_size,direct_present,grain);
    if(timing) {
        timing->timestamp(postfx_antialiasing,false);
        timing->timestamp(postfx_trails,true);
    }
    if(direct_present) {
        ogs->frame_blend_history_valid=false;
        // Match present_frame_blend's GL depth state for the next frame.
        gl::set_depth_mask(true);
    }
    else {
        present_frame_blend(ogs,screen_size,spatial_aa
            ?gl::texture_view(ogs->screen_postbuffer2.tex)
            :gl::texture_view(ogs->screen_postbuffer1.tex));
    }
    if(timing)timing->timestamp(postfx_trails,false);
}