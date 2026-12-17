#pragma once

#include "base/filesystem.hpp"
#include "base/md5.hpp"
#include "common/config.hpp"
#include "common/material.hpp"
#include "glutil/texture.hpp"
#include "math/size.hpp"
#include "renderer_fwd.hpp"
#include <memory>
#include <optional>

namespace jkgm {
    class texture_cache {
    public:
        virtual ~texture_cache() = default;
        virtual void log_texture_profile() const {}

        virtual std::optional<material const *> get_replacement_material(md5 const &sig) = 0;
        virtual std::optional<fs::path> get_pack_image(fs::path const &pack, int id) const = 0;

        virtual srgb_texture_id create_srgb_texture_from_buffer(size<2, int> const &dims,
                                                                span<char const> data) = 0;
        // Explicit native albedo entry point. Generic buffers (palette
        // masks and other generated images) never opt into compression.
        // A hit retains the texture for the new surface. The signature
        // already includes dimensions and the original 16-bit source bytes.
        virtual std::optional<srgb_texture_id> find_native_albedo_texture(
            md5 const &signature,bool rgba5551,bool normal_blend)
        {
            return std::nullopt;
        }
        virtual srgb_texture_id create_native_albedo_texture(size<2,int> const &dims,
                                                              span<char const> data,
                                                              md5 const &signature,
                                                              bool rgba5551,
                                                              bool normal_blend)
        {
            return create_srgb_texture_from_buffer(dims,data);
        }
        virtual srgb_texture_id get_srgb_texture_from_filename(fs::path const &file) = 0;
        virtual linear_texture_id get_linear_texture_from_filename(fs::path const &file) = 0;

        // Explicit reference for GL images used beyond native D3D residency.
        virtual void retain_srgb_texture(srgb_texture_id id) = 0;
        virtual void release_srgb_texture(srgb_texture_id id) = 0;
        virtual void release_linear_texture(linear_texture_id id) = 0;

        virtual gl::texture_view get_texture_handle(srgb_texture_id id) const = 0;
        virtual bool has_nonopaque_alpha(srgb_texture_id id) const = 0;
        virtual size<2,int> get_srgb_texture_dimensions(srgb_texture_id id) const = 0;
        virtual gl::texture_view get_texture_handle(linear_texture_id id) const = 0;
    };

    std::unique_ptr<texture_cache> create_texture_cache(config const *the_config);
}