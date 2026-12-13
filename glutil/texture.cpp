#include "texture.hpp"
#include "glad/gl.h"
#include <unordered_map>

namespace {
    // Track storage allocations, not binds or draws. One renderer GL context.
    std::unordered_map<GLuint,uint64_t> empty_texture_storage;
    unsigned bytes_per_texel(GLint fmt) {
        switch(fmt) {
            case GL_RGB: case GL_SRGB8: return 3;
            case GL_RGBA: case GL_SRGB8_ALPHA8: case GL_RGB10_A2:
            case GL_R11F_G11F_B10F: case GL_DEPTH_COMPONENT24: return 4;
            case GL_RGB16F: return 6;
            case GL_RGBA16F: case GL_RG32F: return 8;
            case GL_RGBA32F: return 16;
            case GL_R16F: case GL_DEPTH_COMPONENT16: return 2;
            case GL_R8: return 1;
            default:return 0;
        }
    }
    void record_texture_storage(GLenum target,GLint level,GLint fmt,int w,int h,
                                unsigned samples,bool empty) {
        if(level!=0 || (target!=GL_TEXTURE_2D && target!=GL_TEXTURE_2D_MULTISAMPLE))return;
        if(!empty && empty_texture_storage.empty())return;
        GLint id=0;
        glGetIntegerv(target==GL_TEXTURE_2D?GL_TEXTURE_BINDING_2D:
                       GL_TEXTURE_BINDING_2D_MULTISAMPLE,&id);
        if(!id)return;
        if(empty && w>0 && h>0)
            empty_texture_storage[GLuint(id)]=uint64_t(w)*h*samples*bytes_per_texel(fmt);
        else empty_texture_storage.erase(GLuint(id));
    }
}
uint64_t jkgm::gl::empty_texture_payload_bytes() {
    uint64_t total=0;
    for(auto const &entry:empty_texture_storage)total+=entry.second;
    return total;
}


GLuint jkgm::gl::texture_traits::create()
{
    GLuint rv = 0;
    glGenTextures(1, &rv);
    return rv;
}

void jkgm::gl::texture_traits::destroy(GLuint id)
{
    empty_texture_storage.erase(id);
    glDeleteTextures(1, &id);
    invalidate_cached_state(); // Deleted names may be recycled.
}

void jkgm::gl::bind_texture(texture_bind_target target, texture_view tex)
{
    bind_texture_raw(static_cast<GLenum>(target), *tex);
}

void jkgm::gl::generate_mipmap(texture_bind_target target)
{
    glGenerateMipmap(static_cast<GLenum>(target));
}

void jkgm::gl::set_active_texture_unit(int unit)
{
    set_active_texture_unit_raw(unit);
}

void jkgm::gl::set_texture_border_color(texture_bind_target target, color c)
{
    glTexParameterfv(static_cast<GLenum>(target), GL_TEXTURE_BORDER_COLOR, c.data.data());
}

void jkgm::gl::set_texture_compare_mode(texture_bind_target target, texture_compare_mode mode)
{
    glTexParameteri(static_cast<GLenum>(target), GL_TEXTURE_COMPARE_MODE, static_cast<GLint>(mode));
}

void jkgm::gl::set_texture_compare_function(texture_bind_target target, comparison_function func)
{
    glTexParameteri(static_cast<GLenum>(target), GL_TEXTURE_COMPARE_FUNC, static_cast<GLint>(func));
}

void jkgm::gl::set_texture_max_anisotropy(texture_bind_target target, float max_anisotropy)
{
    glTexParameterf(static_cast<GLenum>(target), GL_TEXTURE_MAX_ANISOTROPY_EXT, max_anisotropy);
}

void jkgm::gl::set_texture_max_level(texture_bind_target target, int max_level)
{
    glTexParameteri(static_cast<GLenum>(target), GL_TEXTURE_MAX_LEVEL, max_level);
}

void jkgm::gl::set_texture_mag_filter(texture_bind_target target, mag_filter filter)
{
    glTexParameteri(static_cast<GLenum>(target), GL_TEXTURE_MAG_FILTER, static_cast<GLint>(filter));
}

void jkgm::gl::set_texture_min_filter(texture_bind_target target, min_filter filter)
{
    glTexParameteri(static_cast<GLenum>(target), GL_TEXTURE_MIN_FILTER, static_cast<GLint>(filter));
}

void jkgm::gl::set_texture_wrap_mode(texture_bind_target target,
                                     texture_direction dir,
                                     texture_wrap_mode mode)
{
    glTexParameteri(
        static_cast<GLenum>(target), static_cast<GLenum>(dir), static_cast<GLint>(mode));
}

void jkgm::gl::tex_image_2d(texture_bind_target target,
                            int level,
                            texture_internal_format int_fmt,
                            size<2, int> dimensions,
                            texture_pixel_format pix_fmt,
                            texture_pixel_type pix_type,
                            span<char const> data)
{
    glTexImage2D(static_cast<GLenum>(target),
                 level,
                 static_cast<GLint>(int_fmt),
                 get<x>(dimensions),
                 get<y>(dimensions),
                 /*per standard, must always be 0*/ 0,
                 static_cast<GLenum>(pix_fmt),
                 static_cast<GLenum>(pix_type),
                 data.data());
    record_texture_storage(static_cast<GLenum>(target),level,static_cast<GLint>(int_fmt),
                           get<x>(dimensions),get<y>(dimensions),1U,data.data()==nullptr);
}

void jkgm::gl::tex_sub_image_2d(texture_bind_target target,
                                int level,
                                box<2, int> region,
                                texture_pixel_format pix_fmt,
                                texture_pixel_type pix_type,
                                span<char const> data)
{
    auto rgn_size = region.size();
    glTexSubImage2D(static_cast<GLenum>(target),
                    level,
                    get<x>(region.start),
                    get<y>(region.start),
                    get<x>(rgn_size),
                    get<y>(rgn_size),
                    static_cast<GLenum>(pix_fmt),
                    static_cast<GLenum>(pix_type),
                    data.data());
}

void jkgm::gl::tex_image_2d_multisample(texture_bind_target target,
                                        size_type num_samples,
                                        texture_internal_format int_fmt,
                                        size<2, int> dimensions,
                                        bool fixed_sample_locations)
{
    glTexImage2DMultisample(static_cast<GLenum>(target),
                            num_samples,
                            static_cast<GLenum>(int_fmt),
                            get<x>(dimensions),
                            get<y>(dimensions),
                            fixed_sample_locations ? GL_TRUE : GL_FALSE);
    record_texture_storage(static_cast<GLenum>(target),0,static_cast<GLint>(int_fmt),
                           get<x>(dimensions),get<y>(dimensions),unsigned(num_samples),true);
}

namespace jkgm::gl {
    static_assert(mag_filter::nearest == mag_filter(GL_NEAREST));
    static_assert(mag_filter::linear == mag_filter(GL_LINEAR));

    static_assert(min_filter::nearest == min_filter(GL_NEAREST));
    static_assert(min_filter::linear == min_filter(GL_LINEAR));
    static_assert(min_filter::nearest_mipmap_nearest == min_filter(GL_NEAREST_MIPMAP_NEAREST));
    static_assert(min_filter::linear_mipmap_nearest == min_filter(GL_LINEAR_MIPMAP_NEAREST));
    static_assert(min_filter::nearest_mipmap_linear == min_filter(GL_NEAREST_MIPMAP_LINEAR));
    static_assert(min_filter::linear_mipmap_linear == min_filter(GL_LINEAR_MIPMAP_LINEAR));

    static_assert(texture_bind_target::texture_2d == texture_bind_target(GL_TEXTURE_2D));
    static_assert(texture_bind_target::texture_2d_multisample ==
                  texture_bind_target(GL_TEXTURE_2D_MULTISAMPLE));
    static_assert(texture_bind_target::cube_map == texture_bind_target(GL_TEXTURE_CUBE_MAP));
    static_assert(texture_bind_target::cube_map_positive_x ==
                  texture_bind_target(GL_TEXTURE_CUBE_MAP_POSITIVE_X));
    static_assert(texture_bind_target::cube_map_negative_x ==
                  texture_bind_target(GL_TEXTURE_CUBE_MAP_NEGATIVE_X));
    static_assert(texture_bind_target::cube_map_positive_y ==
                  texture_bind_target(GL_TEXTURE_CUBE_MAP_POSITIVE_Y));
    static_assert(texture_bind_target::cube_map_negative_y ==
                  texture_bind_target(GL_TEXTURE_CUBE_MAP_NEGATIVE_Y));
    static_assert(texture_bind_target::cube_map_positive_z ==
                  texture_bind_target(GL_TEXTURE_CUBE_MAP_POSITIVE_Z));
    static_assert(texture_bind_target::cube_map_negative_z ==
                  texture_bind_target(GL_TEXTURE_CUBE_MAP_NEGATIVE_Z));

    static_assert(texture_compare_mode::compare_ref_to_texture ==
                  texture_compare_mode(GL_COMPARE_REF_TO_TEXTURE));
    static_assert(texture_compare_mode::none == texture_compare_mode(GL_NONE));

    static_assert(texture_direction::s == texture_direction(GL_TEXTURE_WRAP_S));
    static_assert(texture_direction::t == texture_direction(GL_TEXTURE_WRAP_T));
    static_assert(texture_direction::r == texture_direction(GL_TEXTURE_WRAP_R));

    static_assert(texture_internal_format::rgb == texture_internal_format(GL_RGB));
    static_assert(texture_internal_format::rgba == texture_internal_format(GL_RGBA));
    static_assert(texture_internal_format::srgb == texture_internal_format(GL_SRGB8));
    static_assert(texture_internal_format::srgb_a8 == texture_internal_format(GL_SRGB8_ALPHA8));
    static_assert(texture_internal_format::rgb16f == texture_internal_format(GL_RGB16F));
    static_assert(texture_internal_format::rgba16f == texture_internal_format(GL_RGBA16F));
    static_assert(texture_internal_format::rgba32f == texture_internal_format(GL_RGBA32F));
    static_assert(texture_internal_format::r16f == texture_internal_format(GL_R16F));
    static_assert(texture_internal_format::rg32f == texture_internal_format(GL_RG32F));
    static_assert(texture_internal_format::depth_component_16 ==
                  texture_internal_format(GL_DEPTH_COMPONENT16));
    static_assert(texture_internal_format::depth_component_24 ==
                  texture_internal_format(GL_DEPTH_COMPONENT24));

    static_assert(texture_pixel_format::rgb == texture_pixel_format(GL_RGB));
    static_assert(texture_pixel_format::rgba == texture_pixel_format(GL_RGBA));
    static_assert(texture_pixel_format::red == texture_pixel_format(GL_RED));
    static_assert(texture_pixel_format::rg == texture_pixel_format(GL_RG));
    static_assert(texture_pixel_format::bgra == texture_pixel_format(GL_BGRA));
    static_assert(texture_pixel_format::depth_component ==
                  texture_pixel_format(GL_DEPTH_COMPONENT));

    static_assert(texture_pixel_type::uint8 == texture_pixel_type(GL_UNSIGNED_BYTE));
    static_assert(texture_pixel_type::float32 == texture_pixel_type(GL_FLOAT));

    static_assert(texture_wrap_mode::clamp_to_edge == texture_wrap_mode(GL_CLAMP_TO_EDGE));
    static_assert(texture_wrap_mode::clamp_to_border == texture_wrap_mode(GL_CLAMP_TO_BORDER));
    static_assert(texture_wrap_mode::mirrored_repeat == texture_wrap_mode(GL_MIRRORED_REPEAT));
    static_assert(texture_wrap_mode::repeat == texture_wrap_mode(GL_REPEAT));
}
