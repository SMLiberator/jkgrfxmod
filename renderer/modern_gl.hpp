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
#include <cstring>
#include <string>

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
    using draw_arrays_base_instance_fn=void(APIENTRY *)(GLenum,GLint,GLsizei,GLsizei,GLuint);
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
    draw_arrays_base_instance_fn draw_arrays_instanced_base_instance=nullptr;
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
            get(draw_arrays_instanced_base_instance,"glDrawArraysInstancedBaseInstance");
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
// Validate delayed GPU diagnostic counters without depending on GL.
inline bool visibility_audit_counts_valid(std::array<uint32_t,8> const& v,uint32_t n,
                                          bool compared=true) {
    bool const parity=compared
        ?v[1]<=n && v[3]<=v[2] && v[4]<=v[1] &&
            uint64_t(v[2])+v[4]==uint64_t(v[1])+v[3]
        :v[1]==0 && v[3]==0 && v[4]==0;
    return v[0]==n && uint64_t(v[2])+v[7]==n && parity &&
        v[5]<=v[7] && v[6]<=v[5];
}
// Offset calculations use element units (not bytes) for indirect commands.
inline bool geometry_pool_fits(size_t used,size_t count,size_t stride,size_t capacity) {
    return stride!=0 && used<=capacity && count!=0 &&
        count<=(capacity-used)/stride && used%stride==0;
}
inline bool geometry_pool_range_valid(uint32_t first,uint32_t count,size_t indices) {
    return count!=0 && count%3U==0 && size_t(first)<=indices &&
        size_t(count)<=indices-size_t(first);
}
// Only a multi-range instanced batch replaces more than one legacy draw.
inline bool indirect_batch_profitable(size_t ranges,size_t instances) {
    return ranges>1U && instances>1U;
}
// OpenGL DrawElementsIndirectCommand: five tightly packed 32-bit words.
struct indexed_indirect_command {
    uint32_t count,instance_count,first_index;
    int32_t base_vertex;
    uint32_t base_instance;
};
static_assert(sizeof(indexed_indirect_command)==20 &&
    offsetof(indexed_indirect_command,base_vertex)==12 &&
    offsetof(indexed_indirect_command,base_instance)==16,"indirect command ABI");
inline bool indirect_mesh_range(uintptr_t offset_bytes,size_t stride,
    uint32_t mesh_first,uint32_t mesh_count,uint32_t count,uint32_t& first) {
    if((stride!=2U && stride!=4U) || offset_bytes%stride)return false;
    uint64_t const index=offset_bytes/stride;
    if(index<mesh_first || index>std::numeric_limits<uint32_t>::max() ||
       !geometry_pool_range_valid(uint32_t(index-mesh_first),count,mesh_count))
        return false;
    first=uint32_t(index);return true;
}
inline int hiz_next_size(int n) {return n>1?n/2:1;}
inline int hiz_level_count(int w,int h) {
    if(w<1 || h<1)return 0;
    int n=1;
    while(w>1 || h>1){w=hiz_next_size(w);h=hiz_next_size(h);++n;}
    return n;
}
// For an odd source dimension, adjacent footprints overlap instead of
// dropping the final column/row. Coordinates are half-open.
inline std::array<int,2> hiz_footprint(int i,int source,int destination) {
    return {int(int64_t(i)*source/destination),
        int((int64_t(i+1)*source+destination-1)/destination)};
}

// Chosen once per context, before any graphics shader is compiled.
// A zero limit keeps the original GLSL 330 and texture/uniform paths.
inline constexpr GLuint model_instance_binding=0;
inline constexpr GLuint capture_instance_binding=1;
inline size_t instance_ssbo_bytes=0;
// Separate from ordinary instance storage and compute bindings 0..7.
inline constexpr GLuint articulated_joint_binding=12;
inline bool articulated_joint_ssbo=false;
inline void configure_articulated_joint_ssbo(bool requested) {
    articulated_joint_ssbo=false;
    if(!requested || !instance_ssbo_bytes || !glVertexAttribIPointer || !glBindBufferBase)return;
    GLint blocks=0,bindings=0,combined=0;
    glGetIntegerv(0x90D6,&blocks);
    glGetIntegerv(max_shader_storage_buffer_bindings,&bindings);
    glGetIntegerv(0x90DC,&combined);
    articulated_joint_ssbo=blocks>=2 && combined>=2 && bindings>int(articulated_joint_binding);
}
// Selected before preview shaders are linked; only GL 4.6 core supports
// the draw-parameter variant without relying on optional extensions.
inline bool opaque_group_mdi=false;
inline bool reflection_group_mdi=false;
inline size_t instance_ssbo_limit(int vertex_blocks,int bindings,
                                  uint64_t block_bytes,size_t signed_limit) {
    if(vertex_blocks<1 || bindings<=int(capture_instance_binding))return 0;
    uint64_t const n=block_bytes<uint64_t(signed_limit)?block_bytes:uint64_t(signed_limit);
    return size_t(n/16U)*16U;
}
inline void configure_instance_ssbo(bool requested) {
    instance_ssbo_bytes=0;
    if(!requested || !api.caps.ssbo || !glBindBufferBase || !glGetInteger64v)return;
    GLint vertex_blocks=0,bindings=0;
    GLint64 block_bytes=0;
    glGetIntegerv(0x90D6,&vertex_blocks); // GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS
    glGetIntegerv(max_shader_storage_buffer_bindings,&bindings);
    glGetInteger64v(0x90DE,&block_bytes); // GL_MAX_SHADER_STORAGE_BLOCK_SIZE
    if(block_bytes>0)
        instance_ssbo_bytes=instance_ssbo_limit(vertex_blocks,bindings,
            uint64_t(block_bytes),size_t(std::numeric_limits<GLsizeiptr>::max()));
}
inline bool bind_instance_ssbo(GLuint binding,GLuint buffer) {
    if(!instance_ssbo_bytes || !buffer)return false;
    glBindBufferBase(shader_storage_buffer,binding,buffer);
    glBindBuffer(shader_storage_buffer,0);
    return glGetError()==GL_NO_ERROR;
}

// Dispatch limits are queried once per consumer/context; never silently clamp
// a dispatch (that would leave part of the output unwritten).
inline bool valid_dispatch(std::array<GLuint,3> const& groups,
                           std::array<GLuint,3> const& limits) {
    for(size_t i=0;i<3;++i)if(!groups[i] || groups[i]>limits[i])return false;
    return true;
}
inline std::array<GLuint,3> compute_group_limits() {
    std::array<GLuint,3> limits{};
    if(!api.caps.compute || !glGetIntegeri_v)return limits;
    for(GLuint i=0;i<3;++i) {
        GLint value=0;
        glGetIntegeri_v(max_compute_work_group_count,i,&value);
        if(value>0)limits[i]=GLuint(value);
    }
    return limits;
}
// Caller binds the program and resources. Barriers describe the NEXT
// consumer, not the producer. Do not insert a blanket glFinish.
inline bool dispatch_groups(std::array<GLuint,3> const& groups,
                            std::array<GLuint,3> const& limits,
                            GLbitfield consumer_barriers) {
    if(!api.caps.compute || !api.dispatch_compute || !api.memory_barrier ||
       !valid_dispatch(groups,limits))return false;
    api.dispatch_compute(groups[0],groups[1],groups[2]);
    if(consumer_barriers)api.memory_barrier(consumer_barriers);
    return true;
}
// Reusable compile/link lifetime. Binding is explicit so render-pass callers
// can keep the renderer's existing program/state tracking synchronized.
class compute_program {
    GLuint id_=0;
    static std::string info_log(GLuint id,bool shader) {
        GLint length=0;
        if(shader)glGetShaderiv(id,GL_INFO_LOG_LENGTH,&length);
        else glGetProgramiv(id,GL_INFO_LOG_LENGTH,&length);
        if(length<=1)return {};
        std::string text(size_t(length),'\0');
        GLsizei written=0;
        if(shader)glGetShaderInfoLog(id,length,&written,text.data());
        else glGetProgramInfoLog(id,length,&written,text.data());
        text.resize(written>0?size_t(written):0U);
        return text;
    }
public:
    compute_program()=default;
    compute_program(compute_program const&)=delete;
    compute_program& operator=(compute_program const&)=delete;
    ~compute_program(){release();}
    void release(bool context_current=true) {
        if(id_ && context_current)glDeleteProgram(id_);
        id_=0;
    }
    GLuint id() const{return id_;}
    bool build(char const* source,std::string& error) {
        error.clear();
        if(id_ || !source || !api.caps.compute) {
            error="compute unavailable, invalid source or program already built";return false;
        }
        GLuint shader=glCreateShader(compute_shader);
        if(!shader){error="glCreateShader failed";return false;}
        glShaderSource(shader,1,&source,nullptr);
        glCompileShader(shader);
        GLint ok=GL_FALSE;
        glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
        if(!ok) {
            error="compute compile: "+info_log(shader,true);
            glDeleteShader(shader);return false;
        }
        GLuint program=glCreateProgram();
        if(!program){glDeleteShader(shader);error="glCreateProgram failed";return false;}
        glAttachShader(program,shader);
        glLinkProgram(program);
        glDetachShader(program,shader);
        glDeleteShader(shader);
        glGetProgramiv(program,GL_LINK_STATUS,&ok);
        if(!ok) {
            error="compute link: "+info_log(program,false);
            glDeleteProgram(program);return false;
        }
        id_=program;return true;
    }
};
enum class compute_probe_status { unsupported, passed, failed };
struct compute_probe_result {
    compute_probe_status status=compute_probe_status::unsupported;
    std::string detail;
};
// Startup-only diagnostic: intentionally read back eight integers to verify
// dispatch, std430 layout, SSBO binding and synchronization end to end.
// Never call this on the gameplay frame path.
inline compute_probe_result run_compute_ssbo_probe() {
    if(!api.caps.compute || !api.caps.ssbo || !glBindBufferBase ||
       !glGetBufferSubData || !glGetIntegeri_v)
        return {compute_probe_status::unsupported,"compute/SSBO unavailable"};
    constexpr GLenum ssbo_binding=0x90D3;
    GLint current=0,generic=0,indexed=0;
    glGetIntegerv(GL_CURRENT_PROGRAM,&current);
    glGetIntegerv(ssbo_binding,&generic);
    glGetIntegeri_v(ssbo_binding,0,&indexed);
    if(current || generic || indexed)
        return {compute_probe_status::failed,"requires untouched startup GL state"};
    for(unsigned i=0;i<8 && glGetError()!=GL_NO_ERROR;++i){}
    compute_program program;
    std::string error;
    static constexpr char source[]=R"glsl(#version 430 core
layout(local_size_x=4) in;
layout(std430,binding=0) buffer Probe { uint values[]; };
void main() {
    uint i=gl_GlobalInvocationID.x;
    values[i]=values[i]*3u+7u+i;
}
)glsl";
    if(!program.build(source,error))return {compute_probe_status::failed,error};
    std::array<GLuint,8> values{{0,1,2,3,4,5,6,7}};
    auto const input=values;
    GLuint buffer=0;
    glGenBuffers(1,&buffer);
    if(!buffer)return {compute_probe_status::failed,"SSBO allocation failed"};
    glBindBuffer(shader_storage_buffer,buffer);
    glBufferData(shader_storage_buffer,GLsizeiptr(sizeof(values)),values.data(),GL_DYNAMIC_DRAW);
    glBindBufferBase(shader_storage_buffer,0,buffer);
    glUseProgram(program.id());
    bool const dispatched=glGetError()==GL_NO_ERROR &&
        dispatch_groups({2,1,1},compute_group_limits(),buffer_update_barrier_bit);
    if(dispatched)
        glGetBufferSubData(shader_storage_buffer,0,GLsizeiptr(sizeof(values)),values.data());
    GLenum const status=glGetError();
    glUseProgram(0);
    glBindBufferBase(shader_storage_buffer,0,0);
    glBindBuffer(shader_storage_buffer,0);
    glDeleteBuffers(1,&buffer);
    if(!dispatched || status!=GL_NO_ERROR || glGetError()!=GL_NO_ERROR)
        return {compute_probe_status::failed,"GL dispatch, transfer or cleanup failed"};
    for(size_t i=0;i<values.size();++i)
        if(values[i]!=input[i]*3U+7U+GLuint(i))
            return {compute_probe_status::failed,"SSBO readback mismatch"};
    return {compute_probe_status::passed,"8/8 SSBO values verified"};
}

// Slots retain independent buffer storage. Never overwrite a slot until
// its final draw has completed; never wait for the GPU on the render thread.
// Keep the original mutable buffer separate for all fallback uploads.
inline size_t stream_capacity(size_t old,size_t needed,size_t limit) {
    if(!needed || needed>limit)return 0;
    if(old>=needed && old<=limit)return old;
    size_t n=old?old: (limit<65536U?limit:65536U);
    if(n>limit)n=limit;
    while(n<needed) {
        if(n>limit/2U){n=limit;break;}
        n*=2U;
    }
    return n;
}
class instance_stream {
    struct slot {
        GLuint buffer=0;
        void* mapping=nullptr;
        size_t capacity=0;
        GLsync fence=nullptr;
        bool retired=false;
    };
    std::array<slot,3> slots_{};
    size_t next_=0;
    bool disabled_=false;
public:
    struct counters {
        uint64_t uploads=0,bytes=0,busy=0,failures=0,allocations=0,unsupported=0;
    } stats{};
    instance_stream()=default;
    instance_stream(instance_stream const&)=delete;
    instance_stream& operator=(instance_stream const&)=delete;
    bool supported() const {
        return !disabled_ && api.caps.buffer_storage && api.buffer_storage &&
            glMapBufferRange && glUnmapBuffer && glFenceSync &&
            glClientWaitSync && glDeleteSync;
    }
    static void clear_errors() {
        for(unsigned i=0;i<8 && glGetError()!=GL_NO_ERROR;++i){}
    }
    void destroy_slot(slot& s) {
        if(s.fence)glDeleteSync(s.fence);
        if(s.buffer) {
            if(s.mapping) {
                glBindBuffer(GL_TEXTURE_BUFFER,s.buffer);
                glUnmapBuffer(GL_TEXTURE_BUFFER);
            }
            glDeleteBuffers(1,&s.buffer);
        }
        s=slot{};
    }
    void release() {
        for(auto& s:slots_)destroy_slot(s);
        glBindBuffer(GL_TEXTURE_BUFFER,0);
    }
    int upload(void const* data,size_t bytes,size_t limit) {
        if(!supported()){++stats.unsupported;return -1;}
        if(!data || !bytes || bytes>limit)return -1;
        for(size_t n=0;n<slots_.size();++n) {
            size_t const i=(next_+n)%slots_.size();
            auto& s=slots_[i];
            if(s.retired)continue;
            if(s.fence) {
                GLenum const status=glClientWaitSync(s.fence,0,0);
                if(status==GL_WAIT_FAILED) {
                    s.retired=true; ++stats.failures; clear_errors(); continue;
                }
                if(status!=GL_ALREADY_SIGNALED && status!=GL_CONDITION_SATISFIED)continue;
                glDeleteSync(s.fence); s.fence=nullptr;
            }
            if(s.capacity<bytes || s.capacity>limit) {
                size_t const capacity=stream_capacity(s.capacity,bytes,limit);
                if(!capacity)return -1;
                destroy_slot(s);
                clear_errors();
                glGenBuffers(1,&s.buffer);
                if(s.buffer) {
                    glBindBuffer(GL_TEXTURE_BUFFER,s.buffer);
                    GLbitfield const flags=GL_MAP_WRITE_BIT|map_persistent_bit|map_coherent_bit;
                    api.buffer_storage(GL_TEXTURE_BUFFER,static_cast<GLsizeiptr>(capacity),nullptr,flags);
                    if(glGetError()==GL_NO_ERROR)
                        s.mapping=glMapBufferRange(GL_TEXTURE_BUFFER,0,static_cast<GLsizeiptr>(capacity),flags);
                }
                bool const valid=s.mapping && glGetError()==GL_NO_ERROR;
                if(!valid) {
                    destroy_slot(s); glBindBuffer(GL_TEXTURE_BUFFER,0);
                    clear_errors(); disabled_=true; ++stats.failures; return -1;
                }
                s.capacity=capacity; ++stats.allocations;
            }
            std::memcpy(s.mapping,data,bytes);
            glBindBuffer(GL_TEXTURE_BUFFER,0);
            next_=(i+1)%slots_.size();
            ++stats.uploads; stats.bytes+=bytes;
            return int(i);
        }
        ++stats.busy;return -1;
    }
    GLuint buffer(int slot_index) const {
        return slot_index>=0 && size_t(slot_index)<slots_.size()?slots_[slot_index].buffer:0;
    }
    void finish(int slot_index) {
        if(slot_index<0)return;
        auto& s=slots_[slot_index];
        s.fence=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
        if(!s.fence) {s.retired=true; ++stats.failures; clear_errors();}
    }
    struct lease {
        instance_stream& owner;
        int index=-1;
        ~lease(){owner.finish(index);}
        lease(instance_stream& stream):owner(stream){}
        lease(lease const&)=delete;
        lease& operator=(lease const&)=delete;
    };
};
} // namespace jkgm::modern_gl
