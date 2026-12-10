#pragma once
#include "color_lut.hpp"
#include "compressed_sound_read.hpp"
#include "engine_material_debug.hpp"
#include "opengl_state.hpp"
#include "base/log.hpp"
#include "glad/gl.h"

namespace jkgm {
namespace color_grading_detail {
    // Audited JK 2.3 HostServices layout, also used by compressed_sound_io.
    // Check the unhooked WAV reader and the independent engine build signature:
    // sithSound_Load itself may already have been detoured by the sound bridge.
    inline bool supported()
    {
        constexpr uint8_t sig[]={0xA1,0xC0,0x6B,0x86,0x00,0x83,0xEC,0x14,0x53};
        return engine_material_debug::matches_tested_executable() &&
            reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))==0x00400000U &&
            engine_material_debug::has_signature(0x00437A30U,sig,sizeof(sig));
    }

    inline bool executable_callback(uint32_t address)
    {
        MEMORY_BASIC_INFORMATION mb{};
        if(!address || VirtualQuery(reinterpret_cast<void const*>(uintptr_t(address)),
                                     &mb,sizeof(mb))!=sizeof(mb) ||
           mb.State!=MEM_COMMIT || (mb.Protect&(PAGE_GUARD|PAGE_NOACCESS)))return false;
        DWORD const protect=mb.Protect&0xff;
        return protect==PAGE_EXECUTE || protect==PAGE_EXECUTE_READ ||
            protect==PAGE_EXECUTE_READWRITE || protect==PAGE_EXECUTE_WRITECOPY;
    }

    enum class resource_result { unavailable, missing, invalid, ready };
    inline resource_result read_default(std::vector<uint8_t>& bytes)
    {
        using namespace engine_material_debug;
        if(!supported())return resource_result::unavailable;
        uint32_t host=0,standard=0;
        if(!read_object(0x0082F0ECU,host) || !host ||
           !read_object(0x00866BC0U,standard) || !standard)
            return resource_result::unavailable;
        uint32_t callbacks[3]{},other[3]{};
        for(unsigned i=0;i<3;++i) {
            if(!read_object(uintptr_t(host)+0x30+4*i,callbacks[i]) ||
               !read_object(uintptr_t(standard)+0x30+4*i,other[i]) ||
               callbacks[i]!=other[i] || !executable_callback(callbacks[i]))
                return resource_result::unavailable;
        }
        using open_fn=int (__cdecl*)(char const*,char const*);
        using close_fn=int (__cdecl*)(int);
        using read_fn=size_t (__cdecl*)(int,void*,size_t);
        auto const open=reinterpret_cast<open_fn>(uintptr_t(callbacks[0]));
        auto const close=reinterpret_cast<close_fn>(uintptr_t(callbacks[1]));
        auto const read=reinterpret_cast<read_fn>(uintptr_t(callbacks[2]));
        // Native callbacks preserve JK's loose/mod/GOB search priority.
        int const fd=open("misc\\lut\\dflt.lut","rb");
        if(!fd)return resource_result::missing;
        struct file_guard {
            int fd;
            close_fn close;
            ~file_guard(){close(fd);}
        } guard{fd,close};
        return read_sound_source_sequential(
            [&](uint8_t* dst,size_t n){return read(fd,dst,n);},
            32U*1024U*1024U,bytes)
            ?resource_result::ready:resource_result::invalid;
    }

    // Distinct from 2D scene (0), bloom (1..5), exposure (6), and optional
    // grain (7). Sampler types cannot alias even when their branch is off.
    constexpr int lut_unit=8;

    inline void load(opengl_state* ogs)
    {
        ogs->color_grading_attempted=true;
        ogs->color_grading_size=0;
        ogs->color_grading_texture.reset();
        std::vector<uint8_t> bytes;
        auto const status=read_default(bytes);
        if(status==resource_result::missing)return;
        if(status==resource_result::unavailable) {
            static bool warned=false;
            if(!warned) {
                LOG_WARNING("Color grading: native resource callbacks unavailable; bypassing LUT");
                warned=true;
            }
            return;
        }
        color_lut_data lut;
        if(status!=resource_result::ready || !decode_color_lut(bytes,lut)) {
            LOG_WARNING("Color grading: invalid misc/lut/dflt.lut; expected RGB(A) PNG strip");
            return;
        }
        GLint max_size=0;
        glGetIntegerv(GL_MAX_3D_TEXTURE_SIZE,&max_size);
        if(lut.size>max_size || !glTexImage3D) {
            LOG_WARNING("Color grading: unsupported 3D texture size");
            return;
        }
        ogs->color_grading_texture.emplace();
        gl::set_active_texture_unit(lut_unit);
        gl::bind_texture_raw(GL_TEXTURE_3D,*(*ogs->color_grading_texture));
        // No color-space conversion or half-float rounding on upload.
        glTexImage3D(GL_TEXTURE_3D,0,GL_RGBA16,lut.size,lut.size,lut.size,
                     0,GL_RGBA,GL_UNSIGNED_SHORT,lut.rgba.data());
        glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_WRAP_R,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_MAX_LEVEL,0);
        GLint uploaded=0;
        glGetTexLevelParameteriv(GL_TEXTURE_3D,0,GL_TEXTURE_WIDTH,&uploaded);
        gl::set_active_texture_unit(0);
        if(uploaded!=lut.size) {
            ogs->color_grading_texture.reset();
            LOG_WARNING("Color grading: 3D texture upload failed");
            return;
        }
        ogs->color_grading_size=lut.size;
        LOG_INFO("Color grading: loaded misc/lut/dflt.lut, size=",lut.size);
    }
}
inline void bind_color_grading(opengl_state* ogs)
{
    using namespace color_grading_detail;
    // Same gameplay-only / non-Retro condition as HDR, but independent of
    // enable_hdr. Load only on the first eligible frame after a menu/context.
    bool const enabled=ogs->enable_post && ogs->enable_color_grading &&
                       ogs->auto_exposure_scene;
    if(enabled && !ogs->color_grading_attempted)load(ogs);
    int const n=enabled?ogs->color_grading_size:0;
    // Always set the sampler to a separate unit, even on the disabled path.
    ogs->post_to_srgb.set_color_grading(lut_unit,n);
    if(n>1 && ogs->color_grading_texture) {
        gl::set_active_texture_unit(lut_unit);
        gl::bind_texture_raw(GL_TEXTURE_3D,*(*ogs->color_grading_texture));
        gl::set_active_texture_unit(0);
    }
}
}
