#pragma once
// Batched conservative depth tests. CPU projects the existing authored
// sphere proxies; compute samples at most four covering max-depth texels.
// No GL query objects per Thing, no readback before a fence signals.
#include "hiz_depth_pyramid.hpp"
#include "gpu_thing_occlusion.hpp"

namespace jkgm::modern_gl {
inline constexpr char hiz_thing_source[]=R"glsl(#version 430 core
layout(local_size_x=64) in;
struct Candidate { vec4 rect; vec4 depth; };
layout(std430,binding=0) readonly buffer Input { Candidate candidates[]; };
layout(std430,binding=1) writeonly buffer Output { uint visible[]; };
layout(binding=0) uniform sampler2D hierarchy;
uniform uint count;
uniform int levels;
void main() {
    uint i=gl_GlobalInvocationID.x;
    if(i>=count)return;
    visible[i]=1u;
    Candidate c=candidates[i];
    vec2 pad=1.0/vec2(textureSize(hierarchy,0));
    vec2 a=c.rect.xz*0.5+0.5-pad;
    vec2 b=c.rect.yw*0.5+0.5+pad;
    if(any(lessThan(a,vec2(0))) || any(greaterThanEqual(b,vec2(1))))return;
    ivec2 first=ivec2(0),last=ivec2(0);
    int level=0;
    for(;level<levels;++level) {
        ivec2 s=textureSize(hierarchy,level);
        first=clamp(ivec2(floor(a*vec2(s))),ivec2(0),s-1);
        last=clamp(ivec2(floor(b*vec2(s))),ivec2(0),s-1);
        if(all(lessThanEqual(last-first,ivec2(1))))break;
    }
    if(level>=levels)return;
    float farthest=0.0;
    for(int y=first.y;y<=last.y;++y)
        for(int x=first.x;x<=last.x;++x)
            farthest=max(farthest,texelFetch(hierarchy,ivec2(x,y),level).r);
    if(c.depth.x>farthest+0.000002)visible[i]=0u;
}
)glsl";
class hiz_thing_occlusion {
public:
    struct test {
        uint64_t owner=0;
        std::array<float,8> data{};
    };
private:
    struct slot {
        GLuint input=0,output=0;
        GLsync fence=nullptr;
        GLuint timers[2]{};
        bool disabled=false;
        uint64_t frame=0,epoch=0;
        std::vector<uint64_t> owners;
    };
    std::array<slot,3> slots_{};
    compute_program program_;
    std::array<GLuint,3> limits_{};
    GLint count_=-1,levels_=-1;
    uint64_t batches_=0,submitted_=0,completed_=0,hidden_=0,busy_=0,failed_=0,gpu_ns_=0,gpu_samples_=0;
    std::vector<std::array<float,8>> upload_;
    std::vector<uint32_t> results_;
    bool ready_=false;
public:
    bool initialize() {
        if(!api.caps.compute || !api.caps.image_load_store || !glFenceSync ||
           !glClientWaitSync || !glDeleteSync || !glGetBufferSubData ||
           !glGetIntegeri_v || !glGetInteger64i_v || !glBindBufferRange)return false;
        GLint blocks=0;glGetIntegerv(0x90DB,&blocks);
        if(blocks<2)return false;
        std::string error;
        if(!program_.build(hiz_thing_source,error)) {
            LOG_WARNING("GL_HIZ_THING failed: ",error);return false;
        }
        limits_=compute_group_limits();
        count_=glGetUniformLocation(program_.id(),"count");
        levels_=glGetUniformLocation(program_.id(),"levels");
        ready_=count_>=0 && levels_>=0;
        LOG_INFO("GL_HIZ_THING ready=",ready_);
        return ready_;
    }
    bool ready()const{return ready_;}
    bool available()const {
        for(auto const &s:slots_)if(!s.disabled && !s.fence)return ready_;
        return false;
    }
    void poll(gpu_thing_occlusion_queries &history) {
        for(auto &s:slots_) {
            if(s.disabled || !s.fence)continue;
            GLenum const status=glClientWaitSync(s.fence,0,0);
            if(status==GL_TIMEOUT_EXPIRED)continue;
            bool ok=status==GL_ALREADY_SIGNALED || status==GL_CONDITION_SATISFIED;
            if(ok) {
                GLint prior=0;glGetIntegerv(0x90D3,&prior);
                glBindBuffer(shader_storage_buffer,s.output);
                results_.resize(s.owners.size());
                instance_stream::clear_errors();
                glGetBufferSubData(shader_storage_buffer,0,
                    GLsizeiptr(results_.size()*sizeof(uint32_t)),results_.data());
                ok=glGetError()==GL_NO_ERROR;
                glBindBuffer(shader_storage_buffer,GLuint(prior));
                if(s.timers[0] && s.timers[1]) {
                    GLuint64 a=0,b=0;
                    glGetQueryObjectui64v(s.timers[0],GL_QUERY_RESULT,&a);
                    glGetQueryObjectui64v(s.timers[1],GL_QUERY_RESULT,&b);
                    if(b>=a){gpu_ns_+=b-a;++gpu_samples_;}
                }
            } else s.disabled=true;
            for(size_t i=0;i<s.owners.size();++i) {
                bool const visible=!ok || results_[i]!=0U;
                history.complete_external(s.owners[i],s.frame,s.epoch,visible);
                if(ok){++completed_;if(!visible)++hidden_;}
            }
            if(!ok)++failed_;
            glDeleteSync(s.fence);s.fence=nullptr;s.owners.clear();
        }
    }
    bool submit(std::vector<test> const &tests,hiz_image const &depth,
                uint64_t frame,gpu_thing_occlusion_queries &history,bool profile) {
        if(tests.empty())return true;
        auto fail=[&] {
            for(auto const &t:tests)history.complete_external(t.owner,frame,history.epoch(),true);
            return false;
        };
        slot *s=nullptr;
        for(auto &candidate:slots_)if(!candidate.disabled && !candidate.fence){s=&candidate;break;}
        if(!ready_ || !depth.valid || depth.serial!=frame || !depth.texture ||
           tests.size()>65536U) {++failed_;return fail();}
        if(!s){++busy_;return fail();}
        upload_.clear();upload_.reserve(tests.size());
        s->owners.clear();s->owners.reserve(tests.size());
        for(auto const &t:tests){upload_.push_back(t.data);s->owners.push_back(t.owner);}
        s->frame=frame;s->epoch=history.epoch();
        GLint program=0,active=0,texture=0,sampler=0,generic=0;
        GLint indexed[2]{};GLint64 starts[2]{},sizes[2]{};
        glGetIntegerv(GL_CURRENT_PROGRAM,&program);
        glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D,&texture);
        glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
        glGetIntegerv(0x90D3,&generic);
        for(GLuint i=0;i<2;++i) {
            glGetIntegeri_v(0x90D3,i,&indexed[i]);
            if(indexed[i]) {
                glGetInteger64i_v(0x90D4,i,&starts[i]);
                glGetInteger64i_v(0x90D5,i,&sizes[i]);
            }
        }
        instance_stream::clear_errors();
        if(!s->input)glGenBuffers(1,&s->input);
        if(!s->output)glGenBuffers(1,&s->output);
        bool ok=false;
        if(s->input && s->output) {
            glBindBuffer(shader_storage_buffer,s->input);
            glBufferData(shader_storage_buffer,GLsizeiptr(upload_.size()*sizeof(upload_[0])),
                         upload_.data(),GL_STREAM_DRAW);
            glBindBufferBase(shader_storage_buffer,0,s->input);
            glBindBuffer(shader_storage_buffer,s->output);
            glBufferData(shader_storage_buffer,GLsizeiptr(tests.size()*sizeof(uint32_t)),nullptr,GL_STREAM_READ);
            glBindBufferBase(shader_storage_buffer,1,s->output);
            glBindSampler(0,0);glBindTexture(GL_TEXTURE_2D,depth.texture);
            glUseProgram(program_.id());
            glUniform1ui(count_,GLuint(tests.size()));glUniform1i(levels_,depth.levels);
            if(profile && !s->timers[0] && glQueryCounter && glGetQueryObjectui64v)
                glGenQueries(2,s->timers);
            if(glGetError()==GL_NO_ERROR) {
                if(s->timers[0])glQueryCounter(s->timers[0],GL_TIMESTAMP);
                ok=dispatch_groups({GLuint((tests.size()+63)/64),1,1},limits_,
                                   shader_storage_barrier_bit|buffer_update_barrier_bit);
                if(s->timers[1])glQueryCounter(s->timers[1],GL_TIMESTAMP);
                s->fence=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
                if(!s->fence){s->disabled=true;ok=false;}
                if(glGetError()!=GL_NO_ERROR)ok=false;
            }
        }
        for(GLuint i=0;i<2;++i) {
            if(indexed[i] && sizes[i]>0)
                glBindBufferRange(shader_storage_buffer,i,GLuint(indexed[i]),GLintptr(starts[i]),GLsizeiptr(sizes[i]));
            else glBindBufferBase(shader_storage_buffer,i,GLuint(indexed[i]));
        }
        glBindBuffer(shader_storage_buffer,GLuint(generic));
        glUseProgram(GLuint(program));glBindTexture(GL_TEXTURE_2D,GLuint(texture));
        glBindSampler(0,GLuint(sampler));glActiveTexture(GLenum(active));
        if(!ok) {
            ++failed_;
            // Never reuse buffers if a failed dispatch might still be in flight.
            if(s->fence)s->disabled=true;
            s->owners.clear();return fail();
        }
        ++batches_;submitted_+=tests.size();return true;
    }
    void log_profile()const {
        LOG_INFO("PERF hiz_thing_occlusion batches=",batches_," submitted=",submitted_,
                 " completed=",completed_," hidden=",hidden_," busy=",busy_," failures=",failed_,
                 " gpu_us_avg=",gpu_samples_?gpu_ns_/gpu_samples_/1000U:0U,
                 " gpu_samples=",gpu_samples_," NOTE=cumulative;dispatch_only");
    }
    void release(bool current) {
        for(auto &s:slots_) {
            if(current) {
                if(s.fence)glDeleteSync(s.fence);
                if(s.input)glDeleteBuffers(1,&s.input);
                if(s.output)glDeleteBuffers(1,&s.output);
                if(s.timers[0])glDeleteQueries(2,s.timers);
            }
            s=slot{};
        }
        program_.release(current);ready_=false;
    }
};
} // namespace jkgm::modern_gl
