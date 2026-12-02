#pragma once
// Supplemental core entry points for the experimental renderer. The generated
// GLAD 3.3 loader remains unchanged, including all existing extensions.
// No new entry point is called by rendering until a feature opts in.
#include "glad/glad.h"
#include <array>
#include <cstdint>
#include <limits>
#include <type_traits>
#include <cstddef>

namespace jkgm::modern_gl {
inline std::array<int,5> context_candidates(int requested) {
    std::array<int,5> result{};
    if(requested==33) {result[0]=33;return result;}
    int const maximum=requested==0?46:requested;
    size_t i=0;
    for(int v=46;v>=43;--v)if(v<=maximum)result[i++]=v;
    result[i]=33;
    return result;
}
inline bool valid_address(uintptr_t p) {
    // WGL implementations can report these sentinels rather than nullptr.
    return p>3 && p!=std::numeric_limits<uintptr_t>::max();
}
struct capabilities {
    int version=0;
    bool compute=false,ssbo=false,image_load_store=false,indirect=false,
         multi_draw_indirect=false,buffer_storage=false,direct_state_access=false,
         draw_parameters=false,indirect_count=false;
};
inline constexpr GLenum max_compute_work_group_invocations=0x90EB;
inline constexpr GLenum max_compute_work_group_count=0x91BE;
inline constexpr GLenum max_compute_work_group_size=0x91BF;
inline constexpr GLenum max_shader_storage_buffer_bindings=0x90DD;
inline constexpr GLenum compute_shader=0x91B9;
inline constexpr GLenum shader_storage_buffer=0x90D2;
inline constexpr GLenum draw_indirect_buffer=0x8F3F;
inline constexpr GLenum parameter_buffer=0x80EE;
inline constexpr GLbitfield shader_storage_barrier_bit=0x2000;
inline constexpr GLbitfield command_barrier_bit=0x0040;
inline constexpr GLbitfield shader_image_access_barrier_bit=0x0020;
inline constexpr GLbitfield texture_fetch_barrier_bit=0x0008;
inline constexpr GLbitfield buffer_update_barrier_bit=0x0200;
inline constexpr GLbitfield map_persistent_bit=0x0040;
inline constexpr GLbitfield map_coherent_bit=0x0080;
inline constexpr GLbitfield dynamic_storage_bit=0x0100;

struct functions {
    capabilities caps{};
    using dispatch_fn=void(APIENTRY *)(GLuint,GLuint,GLuint);
    using barrier_fn=void(APIENTRY *)(GLbitfield);
    using image_fn=void(APIENTRY *)(GLuint,GLuint,GLint,GLboolean,GLint,GLenum,GLenum);
    using draw_indirect_fn=void(APIENTRY *)(GLenum,GLenum,void const*);
    using multi_draw_fn=void(APIENTRY *)(GLenum,GLenum,void const*,GLsizei,GLsizei);
    using buffer_storage_fn=void(APIENTRY *)(GLenum,GLsizeiptr,void const*,GLbitfield);
    using storage_binding_fn=void(APIENTRY *)(GLuint,GLuint,GLuint);
    using create_buffers_fn=void(APIENTRY *)(GLsizei,GLuint*);
    using named_storage_fn=void(APIENTRY *)(GLuint,GLsizeiptr,void const*,GLbitfield);
    using named_subdata_fn=void(APIENTRY *)(GLuint,GLintptr,GLsizeiptr,void const*);
    using map_named_range_fn=void*(APIENTRY *)(GLuint,GLintptr,GLsizeiptr,GLbitfield);
    using unmap_named_fn=GLboolean(APIENTRY *)(GLuint);
    using indirect_count_fn=void(APIENTRY *)(GLenum,GLenum,void const*,GLintptr,GLsizei,GLsizei);
    dispatch_fn dispatch_compute=nullptr;
    barrier_fn memory_barrier=nullptr;
    image_fn bind_image_texture=nullptr;
    draw_indirect_fn draw_elements_indirect=nullptr;
    multi_draw_fn multi_draw_elements_indirect=nullptr;
    buffer_storage_fn buffer_storage=nullptr;
    storage_binding_fn shader_storage_block_binding=nullptr;
    create_buffers_fn create_buffers=nullptr;
    named_storage_fn named_buffer_storage=nullptr;
    named_subdata_fn named_buffer_sub_data=nullptr;
    map_named_range_fn map_named_buffer_range=nullptr;
    unmap_named_fn unmap_named_buffer=nullptr;
    indirect_count_fn multi_draw_elements_indirect_count=nullptr;

    template<class Resolve>
    void load(int actual,int selected,Resolve resolve) {
        *this=functions{};
        // Some drivers return a higher version than requested. Preserve
        // forced 3.3 as a genuine feature baseline even on such drivers.
        caps.version=actual<selected?actual:selected;
        auto get=[&](auto& dst,char const* name) {
            auto const p=resolve(name);
            if(valid_address(reinterpret_cast<uintptr_t>(p)))
                dst=reinterpret_cast<std::remove_reference_t<decltype(dst)>>(p);
        };
        if(caps.version>=40)get(draw_elements_indirect,"glDrawElementsIndirect");
        if(caps.version>=42) {
            get(memory_barrier,"glMemoryBarrier");
            get(bind_image_texture,"glBindImageTexture");
        }
        if(caps.version>=43) {
            get(dispatch_compute,"glDispatchCompute");
            get(shader_storage_block_binding,"glShaderStorageBlockBinding");
            get(multi_draw_elements_indirect,"glMultiDrawElementsIndirect");
        }
        if(caps.version>=44)get(buffer_storage,"glBufferStorage");
        if(caps.version>=45) {
            get(create_buffers,"glCreateBuffers");
            get(named_buffer_storage,"glNamedBufferStorage");
            get(named_buffer_sub_data,"glNamedBufferSubData");
            get(map_named_buffer_range,"glMapNamedBufferRange");
            get(unmap_named_buffer,"glUnmapNamedBuffer");
        }
        if(caps.version>=46)
            get(multi_draw_elements_indirect_count,"glMultiDrawElementsIndirectCount");
        caps.compute=dispatch_compute && memory_barrier;
        caps.ssbo=caps.version>=43 && shader_storage_block_binding && memory_barrier;
        caps.image_load_store=bind_image_texture && memory_barrier;
        caps.indirect=draw_elements_indirect!=nullptr;
        caps.multi_draw_indirect=caps.indirect && multi_draw_elements_indirect;
        caps.buffer_storage=buffer_storage!=nullptr;
        caps.direct_state_access=create_buffers && named_buffer_storage && named_buffer_sub_data &&
            map_named_buffer_range && unmap_named_buffer; // buffer DSA subset
        caps.draw_parameters=caps.version>=46;
        caps.indirect_count=caps.multi_draw_indirect && multi_draw_elements_indirect_count;
    }
};
inline functions api{};
} // namespace jkgm::modern_gl
