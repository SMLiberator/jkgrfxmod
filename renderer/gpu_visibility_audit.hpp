#pragma once
// Generation-only GPU mesh visibility audit. No result is consumed by a draw.
// Inputs are immutable CPU snapshots; per-view compacted indices are unordered.
#include "hiz_depth_pyramid.hpp"
#include "gpu_3do_preview.hpp"
#include "gpu_3do_frustum.hpp"
#include <array>
#include <chrono>
#include <vector>
#include <cmath>
#include <type_traits>

namespace jkgm::modern_gl {
struct visibility_audit_record {
    std::array<float,4> r{},f{},u{},o{},lo{},hi{};
};
static_assert(sizeof(visibility_audit_record)==96 && std::is_standard_layout_v<visibility_audit_record>,
    "std430 six vec4 input");
inline bool visibility_audit_eligible(gpu_3do_instance const& inst) {
    return inst.geometry && !inst.shadow_only && !inst.camera_hud &&
        !inst.is_sprite_quad && !inst.is_projected_decal && !inst.skybox_vertex_lighting &&
        !inst.transient_procedural && !inst.saber_trail_active &&
        inst.thing_opacity>0.0f && std::isfinite(inst.thing_opacity);
}
inline constexpr char visibility_audit_source[]=R"glsl(#version 430 core
layout(local_size_x=64) in;
struct Candidate {vec4 r,f,u,o,lo,hi;};
layout(std430,binding=2) readonly buffer Candidates {Candidate candidates[];};
layout(std430,binding=3) buffer Results {
    uint processed,cpu_rejected,gpu_rejected,gpu_only_rejected,cpu_only_rejected;
    uint hiz_tested,hiz_hidden,visible_count;
    uint visible_indices[];
};
layout(binding=0) uniform sampler2D hiz_depth;
uniform uint candidate_count;
uniform vec4 slopes; // left,right,top,bottom
uniform vec3 near_far_clip;
uniform vec3 projection; // half horizontal, aspect, inverse far
uniform int hiz_levels;
bool finite3(vec3 v) {return !any(isnan(v)) && !any(isinf(v));}
bool test_depth(vec3 center,vec3 extent,float margin,out bool tested) {
    tested=false;
    if(hiz_levels<=0)return false;
    vec3 lo=center-extent-vec3(margin),hi=center+extent+vec3(margin);
    if(lo.y<=max(near_far_clip.x,projection.z))return false;
    float h=max(projection.x,0.0001);
    float v=h/max(projection.y,0.0001);
    vec4 x=vec4(lo.x/lo.y,lo.x/hi.y,hi.x/lo.y,hi.x/hi.y)/h;
    vec4 z=vec4(lo.z/lo.y,lo.z/hi.y,hi.z/lo.y,hi.z/hi.y)/v;
    vec2 a=vec2(min(min(x.x,x.y),min(x.z,x.w)),
                min(min(z.x,z.y),min(z.z,z.w)))*0.5+0.5;
    vec2 b=vec2(max(max(x.x,x.y),max(x.z,x.w)),
                max(max(z.x,z.y),max(z.z,z.w)))*0.5+0.5;
    if(any(isnan(a)) || any(isnan(b)) || any(isinf(a)) || any(isinf(b)))return false;
    // Do not test near-plane intersections or partially offscreen bounds.
    // One base pixel of padding protects rasterization/roundoff edges.
    vec2 pad=1.0/vec2(textureSize(hiz_depth,0));
    a-=pad;b+=pad;
    if(any(lessThan(a,vec2(0))) || any(greaterThanEqual(b,vec2(1))))return false;
    ivec2 first=ivec2(0),last=ivec2(0);
    int level=0;
    for(;level<hiz_levels;++level) {
        ivec2 size=textureSize(hiz_depth,level);
        first=clamp(ivec2(floor(a*vec2(size))),ivec2(0),size-1);
        last=clamp(ivec2(floor(b*vec2(size))),ivec2(0),size-1);
        if(all(lessThanEqual(last-first,ivec2(1))))break;
    }
    if(level>=hiz_levels)return false;
    float farthest=0.0;
    for(int y=first.y;y<=last.y;++y)
        for(int x=first.x;x<=last.x;++x)
            farthest=max(farthest,texelFetch(hiz_depth,ivec2(x,y),level).r);
    // Match actual 3DO clip coordinates (x/h,z/v,-inverse_far,y).
    // Standard window depth = 0.5 + 0.5 * clip.z / clip.w.
    float nearest=0.5-0.5*projection.z/lo.y;
    tested=true;
    return nearest>farthest+0.000002;
}
void main() {
    uint i=gl_GlobalInvocationID.x;
    if(i>=candidate_count)return;
    Candidate c=candidates[i];
    vec3 local=(c.lo.xyz+c.hi.xyz)*0.5;
    vec3 e=(c.hi.xyz-c.lo.xyz)*0.5;
    vec3 center=c.r.xyz*local.x+c.f.xyz*local.y+c.u.xyz*local.z+c.o.xyz;
    vec3 extent=abs(c.r.xyz)*e.x+abs(c.f.xyz)*e.y+abs(c.u.xyz)*e.z;
    bool valid=finite3(center)&&finite3(extent)&&all(greaterThanEqual(e,vec3(0)));
    vec3 magnitude=abs(c.o.xyz)+abs(c.r.xyz)*max(abs(c.lo.x),abs(c.hi.x))+
        abs(c.f.xyz)*max(abs(c.lo.y),abs(c.hi.y))+
        abs(c.u.xyz)*max(abs(c.lo.z),abs(c.hi.z));
    float scale=max(1.0,max(magnitude.x,max(magnitude.y,magnitude.z)));
    float slope=max(1.0,max(max(abs(slopes.x),abs(slopes.y)),
                           max(abs(slopes.z),abs(slopes.w))));
    float margin=1e-5*(scale*slope+abs(near_far_clip.x)+
        (near_far_clip.z>0.5?abs(near_far_clip.y):0.0));
    // Same enclosing camera-space AABB as the established CPU test, with
    // conservative slack for floating-point evaluation differences.
    bool rejected=valid && (
        center.y+extent.y<near_far_clip.x-margin ||
        (near_far_clip.z>0.5 && center.y-extent.y>near_far_clip.y+margin) ||
        center.x-slopes.x*center.y+extent.x+abs(slopes.x)*extent.y < -margin ||
        center.x-slopes.y*center.y-extent.x-abs(slopes.y)*extent.y > margin ||
        center.z-slopes.z*center.y-extent.z-abs(slopes.z)*extent.y > margin ||
        center.z-slopes.w*center.y+extent.z+abs(slopes.w)*extent.y < -margin);
    bool cpu=c.lo.w>0.5;
    atomicAdd(processed,1u);
    if(cpu)atomicAdd(cpu_rejected,1u);
    if(rejected)atomicAdd(gpu_rejected,1u);
    if(rejected && !cpu)atomicAdd(gpu_only_rejected,1u);
    if(cpu && !rejected)atomicAdd(cpu_only_rejected,1u);
    if(!rejected) {
        // First actual GPU-generated compact list, frustum only. Never
        // consumes Hi-Z guesses or changes rendering/alpha ordering.
        uint output_index=atomicAdd(visible_count,1u);
        visible_indices[output_index]=i;
        if(valid && !cpu) {
            bool tested=false;
            bool hidden=test_depth(center,extent,margin,tested);
            if(tested)atomicAdd(hiz_tested,1u);
            if(hidden)atomicAdd(hiz_hidden,1u);
        }
    }
}
)glsl";

class gpu_visibility_audit {
    compute_program program_;
    GLint count_=-1,slopes_=-1,near_far_=-1,projection_=-1,hiz_levels_=-1;
    std::array<GLuint,3> limits_{};
    size_t block_bytes_=0;
    bool ready_=false;
    std::vector<visibility_audit_record> records_;
    using clock=std::chrono::steady_clock;
    using result=std::array<uint32_t,8>;
    static constexpr GLuint input_binding=2,output_binding=3;
    struct slot {
        GLuint input=0,output=0;
        GLuint timers[2]{};
        GLsync fence=nullptr;
        uint32_t count=0;
        bool disabled=false;
    };
    struct view_state {
        std::array<slot,3> slots{};
        size_t cursor=0;
    };
    struct counters {
        uint64_t dispatches=0,submitted=0,completed=0,skipped=0,failures=0,
            invalid_results=0,cpu_us=0,gpu_ns=0,gpu_samples=0;
        std::array<uint64_t,8> totals{};
    };
    std::array<view_state,8> views_{};
    std::array<counters,3> stats_{};
    static constexpr size_t group(size_t view){return view<2?view:2U;}
    static bool frustum_valid(gpu_3do_native_frustum const& f) {
        return std::isfinite(f.near_plane)&&std::isfinite(f.far_plane)&&
            std::isfinite(f.far_left)&&std::isfinite(f.right)&&
            std::isfinite(f.far_top)&&std::isfinite(f.bottom)&&
            f.far_left<f.right && f.bottom<f.far_top;
    }
    static bool poll(slot& s,counters& stats) {
        if(s.disabled)return false;
        if(!s.fence)return true;
        GLenum const status=glClientWaitSync(s.fence,0,0);
        if(status==GL_TIMEOUT_EXPIRED)return false;
        if(status!=GL_ALREADY_SIGNALED && status!=GL_CONDITION_SATISFIED) {
            ++stats.failures;s.disabled=true;return false;
        }
        // The producer fence is complete. Read only the eight counters;
        // the compact list stays GPU resident until this slot is reused.
        GLint previous=0;
        glGetIntegerv(0x90D3,&previous);
        glBindBuffer(shader_storage_buffer,s.output);
        result values{};
        glGetBufferSubData(shader_storage_buffer,0,sizeof(values),values.data());
        GLenum const error=glGetError();
        glBindBuffer(shader_storage_buffer,GLuint(previous));
        if(error!=GL_NO_ERROR)++stats.failures;
        else {
            ++stats.completed;
            bool const valid=visibility_audit_counts_valid(values,s.count);
            if(!valid)++stats.invalid_results;
            for(size_t i=0;i<values.size();++i)stats.totals[i]+=values[i];
        }
        if(s.timers[0] && s.timers[1]) {
            GLuint64 start=0,end=0;
            glGetQueryObjectui64v(s.timers[0],GL_QUERY_RESULT,&start);
            glGetQueryObjectui64v(s.timers[1],GL_QUERY_RESULT,&end);
            if(end>=start){stats.gpu_ns+=end-start;++stats.gpu_samples;}
        }
        glDeleteSync(s.fence);s.fence=nullptr;
        return true;
    }
public:
    bool ready() const{return ready_;}
    bool initialize() {
        if(!api.caps.compute || !api.caps.ssbo || !glGetInteger64v ||
           !glGetIntegeri_v || !glBindBufferBase || !glBindSampler ||
           !glGetBufferSubData || !glFenceSync || !glClientWaitSync || !glDeleteSync) {
            LOG_INFO("GL_GPU_VISIBILITY_AUDIT unsupported");return false;
        }
        GLint bindings=0,blocks=0;
        GLint64 bytes=0;
        glGetIntegerv(max_shader_storage_buffer_bindings,&bindings);
        glGetIntegerv(0x90DB,&blocks); // GL_MAX_COMPUTE_SHADER_STORAGE_BLOCKS
        glGetInteger64v(0x90DE,&bytes);
        if(bindings<=int(output_binding) || blocks<2 || bytes<96)return false;
        block_bytes_=size_t((std::min)(uint64_t(bytes),
            uint64_t(std::numeric_limits<GLsizeiptr>::max())));
        limits_=compute_group_limits();
        std::string error;
        if(!program_.build(visibility_audit_source,error)) {
            LOG_WARNING("GL_GPU_VISIBILITY_AUDIT failed: ",error);return false;
        }
        count_=glGetUniformLocation(program_.id(),"candidate_count");
        slopes_=glGetUniformLocation(program_.id(),"slopes");
        near_far_=glGetUniformLocation(program_.id(),"near_far_clip");
        projection_=glGetUniformLocation(program_.id(),"projection");
        hiz_levels_=glGetUniformLocation(program_.id(),"hiz_levels");
        ready_=count_>=0 && slopes_>=0 && near_far_>=0 && projection_>=0 && hiz_levels_>=0;
        LOG_INFO("GL_GPU_VISIBILITY_AUDIT ready=",ready_,
            " max_block_bytes=",block_bytes_," NOTE=diagnostic_only");
        return ready_;
    }
    void release(bool current=true) {
        ready_=false;
        for(auto& v:views_)for(auto& s:v.slots) {
            if(current) {
                if(s.fence)glDeleteSync(s.fence);
                if(s.input)glDeleteBuffers(1,&s.input);
                if(s.output)glDeleteBuffers(1,&s.output);
                if(s.timers[0])glDeleteQueries(2,s.timers);
            }
            s={};
        }
        program_.release(current);
    }
    template<class Range,class Deref>
    void run(size_t view_index,Range const& instances,Deref deref,
        gpu_3do_matrix34 const& view,gpu_3do_native_frustum const& frustum,
        float half_h,float aspect,float inverse_far,hiz_image const* depth,
        uint64_t serial,bool profile) {
        if(!ready_ || view_index>=views_.size() || !frustum_valid(frustum) ||
           !gpu_3do_matrix_finite(view))return;
        auto started=clock::now();
        auto& stats=stats_[group(view_index)];
        auto& state=views_[view_index];
        // Poll all old slots, independent of cursor; never wait for a free one.
        slot* selected=nullptr;
        for(size_t i=0;i<state.slots.size();++i) {
            size_t n=(state.cursor+i)%state.slots.size();
            auto& s=state.slots[n];
            if(poll(s,stats) && !selected){selected=&s;state.cursor=n;}
        }
        if(!selected){++stats.skipped;return;}
        auto& s=*selected;
        records_.clear();
        size_t const max_records=(std::min)(block_bytes_/sizeof(visibility_audit_record),
            size_t(std::numeric_limits<uint32_t>::max()/64U));
        for(auto const& item:instances) {
            auto const& inst=deref(item);
            if(!visibility_audit_eligible(inst))continue;
            std::array<float,3> lo{},hi{};
            if(!inst.geometry->cached_group_bounds(lo,hi))continue;
            auto const mv=gpu_3do_native_modelview(view,inst.transform);
            if(!gpu_3do_matrix_finite(mv))continue;
            bool valid=true;
            for(int i=0;i<3;++i)if(!std::isfinite(lo[i]) ||
                !std::isfinite(hi[i]) || lo[i]>hi[i])valid=false;
            if(!valid)continue;
            if(records_.size()>=max_records){++stats.failures;return;}
            visibility_audit_record rec{};
            for(int i=0;i<3;++i) {
                rec.r[i]=mv[i];rec.f[i]=mv[i+3];
                rec.u[i]=mv[i+6];rec.o[i]=mv[i+9];
                rec.lo[i]=lo[i];rec.hi[i]=hi[i];
            }
            rec.lo[3]=gpu_3do_batch_outside_frustum(frustum,mv,lo,hi)?1.0f:0.0f;
            records_.push_back(rec);
        }
        if(records_.empty())return;
        auto const count=uint32_t(records_.size());
        std::array<GLuint,3> groups{{(count+63U)/64U,1,1}};
        size_t const output_bytes=sizeof(result)+size_t(count)*sizeof(uint32_t);
        if(output_bytes>block_bytes_ || !valid_dispatch(groups,limits_)) {
            ++stats.failures;return;
        }
        // These two indexed bindings are private to this experiment. Do
        // not overwrite a foreign range binding; fail open if occupied.
        GLint a=0,b=0,generic=0,program=0,active=0,texture=0,sampler=0;
        glGetIntegeri_v(0x90D3,input_binding,&a);
        glGetIntegeri_v(0x90D3,output_binding,&b);
        if(a || b){++stats.failures;return;}
        glGetIntegerv(0x90D3,&generic);
        glGetIntegerv(GL_CURRENT_PROGRAM,&program);
        glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D,&texture);
        glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
        glBindSampler(0,0);
        instance_stream::clear_errors();
        if(!s.input)glGenBuffers(1,&s.input);
        if(!s.output)glGenBuffers(1,&s.output);
        bool ok=false;
        if(s.input && s.output) {
            glBindBuffer(shader_storage_buffer,s.input);
            glBufferData(shader_storage_buffer,GLsizeiptr(records_.size()*sizeof(records_[0])),
                records_.data(),GL_STREAM_DRAW);
            glBindBufferBase(shader_storage_buffer,input_binding,s.input);
            glBindBuffer(shader_storage_buffer,s.output);
            glBufferData(shader_storage_buffer,GLsizeiptr(output_bytes),nullptr,GL_STREAM_READ);
            result zero{};
            glBufferSubData(shader_storage_buffer,0,sizeof(zero),zero.data());
            glBindBufferBase(shader_storage_buffer,output_binding,s.output);
            bool const have_hiz=depth && depth->valid && depth->serial==serial &&
                depth->texture && std::isfinite(half_h) && half_h>0 &&
                std::isfinite(aspect) && aspect>0 && std::isfinite(inverse_far) && inverse_far>0;
            glBindTexture(GL_TEXTURE_2D,have_hiz?depth->texture:0);
            glUseProgram(program_.id());
            glUniform1ui(count_,count);
            glUniform4f(slopes_,frustum.far_left,frustum.right,frustum.far_top,frustum.bottom);
            glUniform3f(near_far_,frustum.near_plane,frustum.far_plane,frustum.clip_far?1.f:0.f);
            glUniform3f(projection_,half_h,aspect,inverse_far);
            glUniform1i(hiz_levels_,have_hiz?depth->levels:0);
            if(profile && !s.timers[0] && glGenQueries && glQueryCounter &&
                glGetQueryObjectui64v)glGenQueries(2,s.timers);
            if(glGetError()==GL_NO_ERROR) {
                if(s.timers[0])glQueryCounter(s.timers[0],GL_TIMESTAMP);
                ok=dispatch_groups(groups,limits_,shader_storage_barrier_bit|buffer_update_barrier_bit);
                if(s.timers[1])glQueryCounter(s.timers[1],GL_TIMESTAMP);
                s.fence=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
                // If a fence cannot be created, never reuse this slot.
                if(!s.fence){s.disabled=true;ok=false;}
                if(glGetError()!=GL_NO_ERROR)ok=false;
            }
        }
        glBindBufferBase(shader_storage_buffer,input_binding,0);
        glBindBufferBase(shader_storage_buffer,output_binding,0);
        glBindBuffer(shader_storage_buffer,GLuint(generic));
        glUseProgram(GLuint(program));
        glBindTexture(GL_TEXTURE_2D,GLuint(texture));
        glBindSampler(0,GLuint(sampler));
        glActiveTexture(GLenum(active));
        s.count=count;
        if(ok){++stats.dispatches;stats.submitted+=count;}
        else {++stats.failures;if(s.fence)s.disabled=true;}
        state.cursor=(state.cursor+1U)%state.slots.size();
        stats.cpu_us+=uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
            clock::now()-started).count());
    }
    void log_profile() const {
        static constexpr char const* names[]={"main","planar","shared_face"};
        for(size_t i=0;i<stats_.size();++i) {
            auto const& s=stats_[i];auto const& t=s.totals;
            if(!s.dispatches && !s.failures && !s.skipped)continue;
            LOG_INFO("PERF gpu_visibility_audit view=",names[i],
                " dispatches=",s.dispatches," submitted=",s.submitted,
                " completed=",s.completed," processed=",t[0],
                " cpu_rejected=",t[1]," gpu_rejected=",t[2],
                " gpu_only_rejected=",t[3]," cpu_only_rejected=",t[4],
                " hiz_tested=",t[5]," hiz_hidden=",t[6]," compacted=",t[7],
                " invalid_results=",s.invalid_results," failures=",s.failures,
                " busy_skips=",s.skipped,
                " cpu_us_per_dispatch=",s.dispatches?s.cpu_us/s.dispatches:0U,
                " gpu_us_per_sample=",s.gpu_samples?s.gpu_ns/s.gpu_samples/1000U:0U,
                " gpu_samples=",s.gpu_samples,
                " NOTE=cumulative;mesh_bounds_only;current_view_depth;no_draw_changes");
        }
    }
};
} // namespace jkgm::modern_gl
