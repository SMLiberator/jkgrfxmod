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
    inline resource_result read_resource(std::string const& name,std::vector<uint8_t>& bytes)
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
        auto const path=std::string("misc\\lut\\")+name;
        int const fd=open(path.c_str(),"rb");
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

    // Separate units from 2D scene/bloom/exposure/grain.
    constexpr int lut_unit=8, next_lut_unit=9;
    using resource=color_grading_state::resource;
    inline resource upload(color_lut_data lut) {
        GLint max_size=0;
        glGetIntegerv(GL_MAX_3D_TEXTURE_SIZE,&max_size);
        if(lut.size>max_size || !glTexImage3D)return {};
        auto image=std::make_shared<color_grading_resource>();
        image->data=std::move(lut);
        int n=image->data.size;
        gl::set_active_texture_unit(lut_unit);
        gl::bind_texture_raw(GL_TEXTURE_3D,*image->texture);
        glTexImage3D(GL_TEXTURE_3D,0,GL_RGBA16,n,n,n,
                     0,GL_RGBA,GL_UNSIGNED_SHORT,image->data.rgba.data());
        glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_WRAP_R,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_MAX_LEVEL,0);
        GLint uploaded=0;glGetTexLevelParameteriv(GL_TEXTURE_3D,0,GL_TEXTURE_WIDTH,&uploaded);
        gl::set_active_texture_unit(0);
        return uploaded==n?image:resource{};
    }
    // Cache native resources (including failed lookups) for this level.
    // Bound named cache to 4 volumes; active and interrupted endpoints
    // may temporarily hold another two. Eviction never destroys live endpoints.
    inline resource lookup(color_grading_state& state,std::string const& name) {
        auto found=state.cache.find(name);
        if(found!=state.cache.end()){found->second.used=++state.serial;return found->second.image;}
        std::vector<uint8_t> bytes;
        auto status=read_resource(name,bytes);
        resource image;
        color_lut_data lut;
        if(status==resource_result::ready&&decode_color_lut(bytes,lut))image=upload(std::move(lut));
        if(!image && (name!="dflt.lut" || status!=resource_result::missing))
            LOG_WARNING("Color grading: cannot load misc/lut/",name);
        if(image)LOG_INFO("Color grading: loaded misc/lut/",name,", size=",image->data.size);
        if(state.cache.size()>=4){
            auto oldest=state.cache.begin();
            for(auto i=state.cache.begin();i!=state.cache.end();++i)
                if(i->second.used<oldest->second.used)oldest=i;
            state.cache.erase(oldest);
        }
        state.cache.emplace(name,color_grading_state::entry{image,++state.serial});
        return image;
    }
    inline bool prepare_fast(color_grading_resource& image,int mode) {
        if(image.fast_attempted)return image.fast_texture.has_value();
        image.fast_attempted=true;
        int n=fast_color_lut_size(image.data.size,mode);
        GLint max_size=0;
        glGetIntegerv(GL_MAX_3D_TEXTURE_SIZE,&max_size);
        if(n>max_size || !glTexImage3D)return false;
        auto data=prepare_fast_color_lut(image.data,n,mode);
        image.fast_texture.emplace();
        gl::set_active_texture_unit(lut_unit);
        gl::bind_texture_raw(GL_TEXTURE_3D,*(*image.fast_texture));
        glTexImage3D(GL_TEXTURE_3D,0,GL_RGBA16,n,n,n,0,GL_RGBA,GL_UNSIGNED_SHORT,data.rgba.data());
        glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_WRAP_R,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_3D,GL_TEXTURE_MAX_LEVEL,0);
        GLint uploaded=0;glGetTexLevelParameteriv(GL_TEXTURE_3D,0,GL_TEXTURE_WIDTH,&uploaded);
        gl::set_active_texture_unit(0);
        if(uploaded!=n){image.fast_texture.reset();LOG_WARNING("Color grading: fast LUT upload failed; using reference");return false;}
        image.fast_size=n;
        LOG_INFO("Color grading: prepared fast LUT, mode=",mode,", source=",image.data.size,", runtime=",n);
        return true;
    }
    inline void settle(color_grading_state& s,double now) {
        if(s.duration>0&&color_lut_fade(s.start,s.duration,now)>=1){
            s.from.reset();s.duration=0;
        }
    }
    inline bool transition(color_grading_state& s,resource target,float seconds,double now) {
        settle(s,now);
        if(seconds<=0){s.from.reset();s.to=std::move(target);s.duration=0;return true;}
        if(target==s.to)return true;
        resource origin=s.to;
        if(s.duration>0){
            float t=color_lut_fade(s.start,s.duration,now);
            if(t<=0)origin=s.from;
            else if(t<1){
                origin=upload(blend_color_luts(s.from?&s.from->data:nullptr,s.to?&s.to->data:nullptr,t));
                if(!origin){LOG_WARNING("Color grading: interrupted fade upload failed");return false;}
            }
        }
        s.from=std::move(origin);s.to=std::move(target);s.start=now;s.duration=seconds;
        return true;
    }
}
inline void reset_color_grading_menu(opengl_state* ogs) {
    uint32_t world=0;
    if(engine_material_debug::matches_tested_executable())
        engine_material_debug::read_object(engine_material_debug::current_world_global,world);
    // Do not discard startup COG commands for a new world that is already
    // initialized while menu rendering winds down.
    if(!world){get_color_lut_controls().observe(0);ogs->color_grading={};}
}
inline void bind_color_grading(opengl_state* ogs)
{
    using namespace color_grading_detail;
    auto& s=ogs->color_grading;
    uint32_t world=0;
    if(engine_material_debug::matches_tested_executable())
        engine_material_debug::read_object(engine_material_debug::current_world_global,world);
    bool const enabled=ogs->enable_post&&ogs->enable_color_grading&&
                       ogs->auto_exposure_scene&&world!=0;
    auto batch=get_color_lut_controls().consume(world,enabled);
    if(s.generation!=batch.generation){s={};s.generation=batch.generation;}
    double now=effect_clock_now();
    if(enabled){
        if(s.serial==0)s.to=lookup(s,"dflt.lut");
        for(auto const& c:batch.commands){
            switch(c.kind){
            case color_lut_command_kind::select:{
                auto target=lookup(s,c.name);
                if(target)transition(s,target,c.seconds,now);
                break;
            }
            case color_lut_command_kind::clear:transition(s,{},c.seconds,now);break;
            case color_lut_command_kind::reset:
                if(transition(s,lookup(s,"dflt.lut"),c.seconds,now))
                    s.strength.fade_to({1.f},c.seconds,now);
                break;
            case color_lut_command_kind::strength:s.strength.fade_to({c.value},c.seconds,now);break;
            }
        }
    }
    settle(s,now);
    float strength=enabled?s.strength.value(now)[0]:0.f;
    float t=s.duration>0?color_lut_fade(s.start,s.duration,now):1.f;
    auto a=s.duration>0?s.from:s.to,b=s.duration>0?s.to:resource{};
    if(s.duration<=0)t=0;
    // Steady state: one sample. Identity endpoints need no texture sample.
    int na=strength>0&&a?a->data.size:0,nb=strength>0&&b?b->data.size:0;
    // Full-strength steady state is the common case. Keep the exact sRGB
    // pipeline for transitions and fractional strengths, preserving their
    // original interpolation semantics.
    bool fast=ogs->experimental_color_grading_fast>0&&na&&s.duration<=0&&strength==1.f&&
              prepare_fast(*a,ogs->experimental_color_grading_fast);
    if(fast)na=a->fast_size;
    ogs->post_to_srgb.set_color_grading(lut_unit,na,next_lut_unit,nb,t,strength,fast?ogs->experimental_color_grading_fast:0);
    if(na){gl::set_active_texture_unit(lut_unit);gl::bind_texture_raw(GL_TEXTURE_3D,fast?*(*a->fast_texture):*a->texture);}
    if(nb){gl::set_active_texture_unit(next_lut_unit);gl::bind_texture_raw(GL_TEXTURE_3D,*b->texture);}
    gl::set_active_texture_unit(0);
}
}
