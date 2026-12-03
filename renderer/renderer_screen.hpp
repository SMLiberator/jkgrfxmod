#pragma once

#include "glutil/texture.hpp"
#include "math/size.hpp"
#include <memory>

namespace jkgm {
    class config;

    class renderer_screen {
    public:
        virtual ~renderer_screen() = default;

        // Preserve completed linear scene color for vanilla-like HOM; depth and
        // all G-buffer attachments are still reset every frame.
        virtual void begin_frame(bool retain_hom_pixels) = 0;
        virtual void invalidate_retained_scene() = 0;

        virtual void begin_opaque_pass() = 0;
        virtual void end_opaque_pass() = 0;
        // Only single-sample hardware depth is safe for this diagnostic.
        virtual unsigned int hiz_depth_framebuffer() const {return 0;}
        virtual gl::texture_view get_resolved_color_texture() = 0;
        virtual gl::texture_view get_resolved_emissive_texture() = 0;
        virtual gl::texture_view get_resolved_normal_texture() = 0;
        virtual gl::texture_view get_resolved_depth_texture() = 0;
        virtual gl::texture_view get_resolved_pigment_texture() = 0;

        virtual void begin_compose_opaque_pass(bool retain_hom_pixels) = 0;
        virtual void end_compose_opaque_pass() = 0;
        // Finished opaque HDR color BEFORE the transparent pass. Unlike the
        // final MSAA resolve this is up-to-date at SSR evaluation time.
        virtual gl::texture_view get_opaque_composite_texture() = 0;

        virtual void begin_transparency_pass() = 0;
        virtual void end_transparency_pass() = 0;

        virtual void end_frame() = 0;

        virtual gl::texture_view get_resolved_final_texture() = 0;
    };

    std::unique_ptr<renderer_screen> create_renderer_screen(config const *the_config,
                                                            size<2, int> screen_res);
}