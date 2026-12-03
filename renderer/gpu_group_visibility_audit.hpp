#pragma once
// Main-camera group visibility experiment. No output is consumed by a draw.
// Reuse the native per-mesh camera context; only the group loop is on GPU.
#include "hiz_depth_pyramid.hpp"
#include "gpu_3do_preview.hpp"
#include "gpu_3do_compat.hpp"
#include "gpu_3do_frustum.hpp"
#include <unordered_map>
#include <memory>
#include <limits>
#include <type_traits>

namespace jkgm::modern_gl {
struct group_audit_range {
    std::array<float,4> lo{},hi{};
    std::array<uint32_t,4> meta{}; // plane offset/count, face flags, index count
};
struct group_audit_plane {
    std::array<float,4> anchor{},normal{};
};
struct group_audit_instance {
    std::array<float,4> r{},f{},u{},o{},eye{};
    std::array<uint32_t,4> meta{}; // group offset/count, output offset, flags
};
static_assert(sizeof(group_audit_range)==48 && sizeof(group_audit_plane)==32 &&
    sizeof(group_audit_instance)==96,"group visibility std430 strides");

inline constexpr char group_audit_source[]=R"glsl(#version 430 core
layout(local_size_x=64) in;
struct Instance {vec4 r,f,u,o,eye;uvec4 meta;};
struct Range {vec4 lo,hi;uvec4 meta;};
struct Plane {vec4 anchor,normal;};
layout(std430,binding=2) readonly buffer Instances {Instance instances[];};
layout(std430,binding=3) readonly buffer Ranges {Range ranges[];};
layout(std430,binding=4) readonly buffer Planes {Plane planes[];};
// The lightweight program writes decisions only; no counter or reference SSBO.
#ifdef GROUP_VISIBILITY_WRITE_ONLY
layout(std430,binding=6) writeonly buffer Output {uint decisions[];};
#else
layout(std430,binding=5) readonly buffer Reference {uint reference[];};
layout(std430,binding=6) buffer Output {uint totals[8];uint decisions[];};
#endif
uniform vec4 slopes;
uniform vec3 near_far_clip;
#ifndef GROUP_VISIBILITY_WRITE_ONLY
uniform int compare_cpu;
shared uint sum[8];
#endif
bool finite3(vec3 v){return !any(isnan(v))&&!any(isinf(v));}
bool finite1(float v){return !isnan(v)&&!isinf(v);}
bool outside(Instance a,Range g) {
    if(!finite3(g.lo.xyz)||!finite3(g.hi.xyz)||
       any(greaterThan(g.lo.xyz,g.hi.xyz)))return false;
    precise vec3 c=(g.lo.xyz+g.hi.xyz)*0.5;
    precise vec3 e=(g.hi.xyz-g.lo.xyz)*0.5;
    precise vec3 v=(a.f.xyz*c.y+a.u.xyz*c.z+a.r.xyz*c.x)+a.o.xyz;
    precise vec3 b=abs(a.r.xyz)*e.x+abs(a.f.xyz)*e.y+abs(a.u.xyz)*e.z;
    if(!finite3(v)||!finite3(b))return false;
    vec3 ma=max(abs(g.lo.xyz),abs(g.hi.xyz));
    vec3 mag=abs(a.o.xyz)+abs(a.r.xyz)*ma.x+abs(a.f.xyz)*ma.y+abs(a.u.xyz)*ma.z;
    float scale=max(1.0,max(mag.x,max(mag.y,mag.z)));
    float slope=max(1.0,max(max(abs(slopes.x),abs(slopes.y)),
                           max(abs(slopes.z),abs(slopes.w))));
    float margin=1e-5*(scale*slope+abs(near_far_clip.x)+
        (near_far_clip.z>0.5?abs(near_far_clip.y):0.0));
    if(!finite1(margin))return false;
    return v.y+b.y<near_far_clip.x-margin ||
        (near_far_clip.z>0.5 && v.y-b.y>near_far_clip.y+margin) ||
        v.x-slopes.x*v.y+b.x+abs(slopes.x)*b.y < -margin ||
        v.x-slopes.y*v.y-b.x-abs(slopes.y)*b.y > margin ||
        v.z-slopes.z*v.y-b.z-abs(slopes.z)*b.y > margin ||
        v.z-slopes.w*v.y+b.z+abs(slopes.w)*b.y < -margin;
}
bool backface(Instance a,Range g) {
    if((a.meta.w&4u)==0u || (g.meta.z&1u)!=0u || g.meta.y==0u)return false;
    for(uint p=0u;p<g.meta.y;++p) {
        Plane plane=planes[g.meta.x+p];
        if(!finite3(plane.anchor.xyz)||!finite3(plane.normal.xyz))return false;
        precise vec3 d=a.eye.xyz-plane.anchor.xyz;
        precise float side=(d.x*plane.normal.x+d.y*plane.normal.y)+d.z*plane.normal.z;
        vec3 mag=(abs(a.eye.xyz)+abs(plane.anchor.xyz))*abs(plane.normal.xyz);
        float margin=1e-5*(mag.x+mag.y+mag.z)+1e-30;
        // Uncertain, edge-on and invalid planes retain the group.
        if(!finite1(side)||!finite1(margin)||side>=-margin)return false;
    }
    return true;
}
void main() {
    uint lane=gl_LocalInvocationID.x;
    Instance a=instances[gl_WorkGroupID.x];
#ifndef GROUP_VISIBILITY_WRITE_ONLY
    if(lane<8u)sum[lane]=0u;
    barrier();
    uint local_counts[8]=uint[8](0u,0u,0u,0u,0u,0u,0u,0u);
#endif
    for(uint j=lane;j<a.meta.y;j+=64u) {
        Range g=ranges[a.meta.x+j];
        uint result=0u;
        if((a.meta.w&1u)!=0u ||
           (((a.meta.w&2u)==0u || g.meta.w==0u) && outside(a,g)))result=1u;
        else if(backface(a,g))result=2u;
        uint index=a.meta.z+j;
        decisions[index]=result;
#ifndef GROUP_VISIBILITY_WRITE_ONLY
        local_counts[0]++;
        if(result==1u)local_counts[2]++;
        if(result==2u)local_counts[4]++;
        if(compare_cpu!=0) {
            uint cpu=reference[index];
            if(cpu==1u)local_counts[1]++;
            if(cpu==2u)local_counts[3]++;
            if(result!=0u && cpu==0u)local_counts[5]++;
            if(result==0u && cpu!=0u)local_counts[6]++;
            if(result!=0u && cpu!=0u && result!=cpu)local_counts[7]++;
        }
#endif
    }
#ifndef GROUP_VISIBILITY_WRITE_ONLY
    for(uint k=0u;k<8u;++k)if(local_counts[k]!=0u)atomicAdd(sum[k],local_counts[k]);
    barrier();
    if(lane<8u && sum[lane]!=0u)atomicAdd(totals[lane],sum[lane]);
#endif
}
)glsl";

class gpu_group_visibility_audit {
    using clock=std::chrono::steady_clock;
    using counts=std::array<uint32_t,8>;
    struct cached_mesh {
        std::weak_ptr<gpu_3do_geometry const> owner;
        uint32_t first=0,count=0;
    };
    struct slot {
        GLuint instance=0,reference=0,output=0,timers[2]{};
        GLsync fence=nullptr;
        uint32_t groups=0;
        size_t instance_capacity=0,output_capacity=0;
        void* instance_mapping=nullptr;
        bool disabled=false,timed=false;
    };
    compute_program program_;
    bool ready_=false,compare_=true,dirty_=true,write_only_=false;
    bool persistent_input_=false;
    size_t next_slot_=0;
    uint64_t input_allocations_=0,output_allocations_=0,persistent_uploads_=0,
        mutable_uploads_=0,persistent_failures_=0;
    GLint slopes_=-1,near_far_=-1,compare_uniform_=-1;
    size_t block_bytes_=0;
    std::array<GLuint,3> limits_{};
    GLuint ranges_buffer_=0,planes_buffer_=0;
    std::array<slot,3> slots_{};
    std::unordered_map<gpu_3do_geometry const*,cached_mesh> lookup_;
    std::vector<group_audit_range> ranges_;
    std::vector<group_audit_plane> planes_;
    std::vector<group_audit_instance> instances_;
    std::vector<uint32_t> reference_;
    std::vector<std::shared_ptr<gpu_3do_geometry const>> owners_;
    std::array<uint64_t,8> totals_{};
    uint64_t dispatches_=0,completed_=0,submitted_=0,failures_=0,busy_=0,
        invalid_=0,mesh_uploads_=0,mesh_hits_=0,mesh_misses_=0,resets_=0,
        prepare_us_=0,reference_us_=0,submit_us_=0,gpu_ns_=0,gpu_samples_=0;
    static uint64_t elapsed(clock::time_point t) {
        return uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(clock::now()-t).count());
    }
    void reset_cache() {
        lookup_.clear();ranges_.clear();planes_.clear();dirty_=true;++resets_;
    }
    bool cache_mesh(std::shared_ptr<gpu_3do_geometry const> const& geo,cached_mesh& result) {
        auto it=lookup_.find(geo.get());
        if(it!=lookup_.end() && !it->second.owner.expired() &&
           !it->second.owner.owner_before(geo) && !geo.owner_before(it->second.owner)) {
            result=it->second;++mesh_hits_;return true;
        }
        size_t const max_ranges=(std::min)(size_t(1048576),block_bytes_/sizeof(group_audit_range));
        size_t const max_planes=(std::min)(size_t(2097152),block_bytes_/sizeof(group_audit_plane));
        if(geo->groups.size()>max_ranges-ranges_.size() ||
           geo->face_planes.size()>max_planes-planes_.size())return false;
        uint32_t const plane_base=uint32_t(planes_.size());
        result={geo,uint32_t(ranges_.size()),uint32_t(geo->groups.size())};
        for(auto const& p:geo->face_planes) {
            group_audit_plane dst{};
            for(int k=0;k<3;++k){dst.anchor[k]=p.anchor[k];dst.normal[k]=p.normal[k];}
            planes_.push_back(dst);
        }
        for(auto const& g:geo->groups) {
            group_audit_range dst{};
            for(int k=0;k<3;++k){dst.lo[k]=g.bounds_min[k];dst.hi[k]=g.bounds_max[k];}
            bool const valid=g.plane_start<=geo->face_planes.size() &&
                g.plane_count<=geo->face_planes.size()-g.plane_start;
            dst.meta={valid?plane_base+g.plane_start:0U,valid?g.plane_count:0U,g.face_type,g.count};
            ranges_.push_back(dst);
        }
        lookup_[geo.get()]=result;dirty_=true;++mesh_misses_;return true;
    }
    bool poll(slot& s) {
        if(s.disabled)return false;
        if(!s.fence)return true;
        GLenum status=glClientWaitSync(s.fence,0,0);
        if(status==GL_TIMEOUT_EXPIRED)return false;
        if(status!=GL_ALREADY_SIGNALED && status!=GL_CONDITION_SATISFIED) {
            ++failures_;s.disabled=true;return false;
        }
        if(write_only_) {
            // The fence protects reuse; no result or timer query is retrieved.
            ++completed_;glDeleteSync(s.fence);s.fence=nullptr;return true;
        }
        GLint old=0;glGetIntegerv(0x90D3,&old);
        glBindBuffer(shader_storage_buffer,s.output);
        counts c{};glGetBufferSubData(shader_storage_buffer,0,sizeof(c),c.data());
        GLenum error=glGetError();
        glBindBuffer(shader_storage_buffer,GLuint(old));
        if(error!=GL_NO_ERROR)++failures_;
        else {
            ++completed_;
            if(c[0]!=s.groups || uint64_t(c[1])+c[3]>c[0] ||
               uint64_t(c[2])+c[4]>c[0] ||
               uint64_t(c[5])+c[6]+c[7]>c[0])++invalid_;
            for(size_t i=0;i<c.size();++i)totals_[i]+=c[i];
        }
        if(s.timed) {
            GLuint64 a=0,b=0;
            glGetQueryObjectui64v(s.timers[0],GL_QUERY_RESULT,&a);
            glGetQueryObjectui64v(s.timers[1],GL_QUERY_RESULT,&b);
            if(b>=a){gpu_ns_+=b-a;++gpu_samples_;}
        }
        glDeleteSync(s.fence);s.fence=nullptr;return true;
    }
    // Only called with a fence-complete slot and the SSBO generic binding saved.
    bool upload_write_only(slot& s,size_t input_bytes,size_t output_bytes) {
        if(s.instance_capacity<input_bytes) {
            size_t capacity=stream_capacity(s.instance_capacity,input_bytes,block_bytes_);
            if(!capacity)return false;
            if(s.instance_mapping) {
                glBindBuffer(shader_storage_buffer,s.instance);
                glUnmapBuffer(shader_storage_buffer);s.instance_mapping=nullptr;
            }
            if(s.instance)glDeleteBuffers(1,&s.instance);
            s.instance=0;s.instance_capacity=0;
            glGenBuffers(1,&s.instance);
            if(!s.instance)return false;
            glBindBuffer(shader_storage_buffer,s.instance);
            if(persistent_input_) {
                GLbitfield const flags=GL_MAP_WRITE_BIT|map_persistent_bit|map_coherent_bit;
                api.buffer_storage(shader_storage_buffer,GLsizeiptr(capacity),nullptr,flags);
                if(glGetError()==GL_NO_ERROR)
                    s.instance_mapping=glMapBufferRange(shader_storage_buffer,0,GLsizeiptr(capacity),flags);
                GLenum const map_error=glGetError();
                if(!s.instance_mapping || map_error!=GL_NO_ERROR) {
                    if(s.instance_mapping)glUnmapBuffer(shader_storage_buffer);
                    s.instance_mapping=nullptr;glDeleteBuffers(1,&s.instance);s.instance=0;
                    persistent_input_=false;++persistent_failures_;
                    instance_stream::clear_errors();
                    glGenBuffers(1,&s.instance);
                    if(!s.instance)return false;
                    glBindBuffer(shader_storage_buffer,s.instance);
                }
            }
            if(!s.instance_mapping)
                glBufferData(shader_storage_buffer,GLsizeiptr(capacity),nullptr,GL_STREAM_DRAW);
            if(glGetError()!=GL_NO_ERROR)return false;
            s.instance_capacity=capacity;++input_allocations_;
        }
        if(s.output_capacity<output_bytes) {
            size_t capacity=stream_capacity(s.output_capacity,output_bytes,block_bytes_);
            if(!capacity)return false;
            glBindBuffer(shader_storage_buffer,s.output);
            // GPU writes only; never allocate CPU-readback storage or zero it.
            glBufferData(shader_storage_buffer,GLsizeiptr(capacity),nullptr,GL_DYNAMIC_COPY);
            if(glGetError()!=GL_NO_ERROR)return false;
            s.output_capacity=capacity;++output_allocations_;
        }
        if(s.instance_mapping) {
            std::memcpy(s.instance_mapping,instances_.data(),input_bytes);
            ++persistent_uploads_;
        } else {
            glBindBuffer(shader_storage_buffer,s.instance);
            glBufferSubData(shader_storage_buffer,0,GLsizeiptr(input_bytes),instances_.data());
            ++mutable_uploads_;
        }
        return glGetError()==GL_NO_ERROR;
    }
public:
    bool ready() const{return ready_;}
    bool initialize(bool compare,bool write_only=false) {
        compare_=compare;write_only_=write_only;
        persistent_input_=write_only_ && api.caps.buffer_storage && api.buffer_storage &&
            glMapBufferRange && glUnmapBuffer;
        if(!api.caps.compute || !api.caps.ssbo || !glGetInteger64v ||
           !glGetIntegeri_v || !glBindBufferBase || (!write_only_ && !glGetBufferSubData) ||
           !glFenceSync || !glClientWaitSync || !glDeleteSync) {
            LOG_INFO("GL_GPU_GROUP_VISIBILITY unsupported");return false;
        }
        GLint bindings=0,blocks=0;GLint64 bytes=0;
        glGetIntegerv(max_shader_storage_buffer_bindings,&bindings);
        glGetIntegerv(0x90DB,&blocks);glGetInteger64v(0x90DE,&bytes);
        if(bindings<7 || blocks<(write_only_?4:5) || bytes<96) {
            LOG_WARNING("GL_GPU_GROUP_VISIBILITY insufficient SSBO limits");return false;
        }
        block_bytes_=size_t((std::min)(uint64_t(bytes),
            uint64_t(std::numeric_limits<GLsizeiptr>::max())));
        limits_=compute_group_limits();
        std::string error;
        std::string source=group_audit_source;
        if(write_only_)source.insert(source.find('\n')+1,"#define GROUP_VISIBILITY_WRITE_ONLY 1\n");
        if(!program_.build(source.c_str(),error)) {
            LOG_WARNING("GL_GPU_GROUP_VISIBILITY shader failed: ",error);return false;
        }
        slopes_=glGetUniformLocation(program_.id(),"slopes");
        near_far_=glGetUniformLocation(program_.id(),"near_far_clip");
        compare_uniform_=glGetUniformLocation(program_.id(),"compare_cpu");
        ready_=slopes_>=0 && near_far_>=0 && (write_only_ || compare_uniform_>=0);
        LOG_INFO("GL_GPU_GROUP_VISIBILITY ready=",ready_," compare_cpu=",compare_,
            " write_only=",write_only_," persistent_input=",persistent_input_,
            " range_bytes=",sizeof(group_audit_range)," plane_bytes=",sizeof(group_audit_plane),
            " instance_bytes=",sizeof(group_audit_instance)," NOTE=main_camera;diagnostic_only");
        return ready_;
    }
    void release(bool current) {
        ready_=false;
        if(current) {
            if(ranges_buffer_)glDeleteBuffers(1,&ranges_buffer_);
            if(planes_buffer_)glDeleteBuffers(1,&planes_buffer_);
        }
        ranges_buffer_=planes_buffer_=0;
        for(auto& s:slots_) {
            if(current) {
                if(s.fence)glDeleteSync(s.fence);
                if(s.instance_mapping) {
                    GLint previous=0;glGetIntegerv(0x90D3,&previous);
                    glBindBuffer(shader_storage_buffer,s.instance);glUnmapBuffer(shader_storage_buffer);
                    glBindBuffer(shader_storage_buffer,GLuint(previous));
                }
                if(s.instance)glDeleteBuffers(1,&s.instance);
                if(s.reference)glDeleteBuffers(1,&s.reference);
                if(s.output)glDeleteBuffers(1,&s.output);
                if(s.timers[0])glDeleteQueries(2,s.timers);
            }
            s={};
        }
        reset_cache();instances_.clear();reference_.clear();owners_.clear();
        program_.release(current);
    }
    template<class Range,class Deref,class Eligible>
    void run(Range const& source,Deref deref,Eligible eligible,
        gpu_3do_matrix34 const& view,gpu_3do_native_frustum const& frustum,bool profile) {
        if(!ready_ || !gpu_3do_matrix_finite(view) ||
           !std::isfinite(frustum.near_plane)||!std::isfinite(frustum.far_plane)||
           !std::isfinite(frustum.far_left)||!std::isfinite(frustum.right)||
           !std::isfinite(frustum.far_top)||!std::isfinite(frustum.bottom)||
           frustum.far_left>=frustum.right||frustum.bottom>=frustum.far_top)return;
        slot* selected=nullptr;
        if(write_only_) {
            for(size_t n=0;n<slots_.size();++n) {
                size_t const i=(next_slot_+n)%slots_.size();
                if(poll(slots_[i])) {
                    selected=&slots_[i];next_slot_=(i+1)%slots_.size();break;
                }
            }
        } else for(auto& s:slots_)if(poll(s)&&!selected)selected=&s;
        if(!selected){++busy_;return;}
        auto start=clock::now();
        instances_.clear();owners_.clear();reference_.clear();
        uint32_t total=0;
        size_t const max_groups=(std::min)(size_t(4194304),(block_bytes_-sizeof(counts))/sizeof(uint32_t));
        for(auto const& item:source) {
            auto const& inst=deref(item);
            if(!eligible(inst)||inst.geometry->groups.empty()||
               !gpu_3do_matrix_finite(inst.transform))continue;
            auto mv=gpu_3do_native_modelview(view,inst.transform);
            if(!gpu_3do_matrix_finite(mv))continue;
            if(instances_.size()>=block_bytes_/sizeof(group_audit_instance) ||
               instances_.size()>=limits_[0] ||
               inst.geometry->groups.size()>max_groups-total) {
                ++failures_;return;
            }
            cached_mesh mesh{};
            if(!cache_mesh(inst.geometry,mesh)){reset_cache();++failures_;return;}
            group_audit_instance rec{};
            std::array<float,3> lo{},hi{},eye{};
            bool inside=false;
            bool outside=inst.geometry->cached_group_bounds(lo,hi) &&
                gpu_3do_batch_outside_frustum(frustum,mv,lo,hi,&inside);
            bool has_eye=!outside && gpu_3do_local_eye(mv,eye);
            for(int k=0;k<3;++k) {
                rec.r[k]=mv[k];rec.f[k]=mv[k+3];rec.u[k]=mv[k+6];
                rec.o[k]=mv[k+9];rec.eye[k]=eye[k];
            }
            rec.meta={mesh.first,mesh.count,total,
                (outside?1U:0U)|(inside?2U:0U)|(has_eye?4U:0U)};
            total+=mesh.count;instances_.push_back(rec);
            if(compare_)owners_.push_back(inst.geometry);
        }
        if(!total)return;
        prepare_us_+=elapsed(start);
        if(compare_) {
            start=clock::now();
            reference_.resize(total);
            for(size_t i=0;i<instances_.size();++i) {
                auto const& a=instances_[i];auto const& geo=*owners_[i];
                gpu_3do_matrix34 mv{};std::array<float,3> eye{};
                for(int k=0;k<3;++k){mv[k]=a.r[k];mv[k+3]=a.f[k];mv[k+6]=a.u[k];mv[k+9]=a.o[k];eye[k]=a.eye[k];}
                for(size_t j=0;j<geo.groups.size();++j) {
                    auto const& g=geo.groups[j];uint32_t reason=0;
                    if((a.meta[3]&1U) || ((!(a.meta[3]&2U)||!g.count) &&
                        gpu_3do_batch_outside_frustum(frustum,mv,g.bounds_min,g.bounds_max)))reason=1;
                    else if((a.meta[3]&4U) && !(g.face_type&1U) && g.plane_count &&
                        g.plane_start<=geo.face_planes.size() &&
                        g.plane_count<=geo.face_planes.size()-g.plane_start &&
                        !gpu_3do_group_has_facing_plane(geo,g,eye,{}))reason=2;
                    reference_[a.meta[2]+j]=reason;
                }
            }
            reference_us_+=elapsed(start);
        }
        owners_.clear();
        start=clock::now();
        // Do not replace someone else's indexed range binding.
        for(GLuint i=2;i<=6;++i){GLint b=0;glGetIntegeri_v(0x90D3,i,&b);if(b){++failures_;return;}}
        GLint generic=0,old_program=0;
        glGetIntegerv(0x90D3,&generic);glGetIntegerv(GL_CURRENT_PROGRAM,&old_program);
        instance_stream::clear_errors();
        auto& s=*selected;
        if(!ranges_buffer_)glGenBuffers(1,&ranges_buffer_);
        if(!planes_buffer_)glGenBuffers(1,&planes_buffer_);
        if(!write_only_&&!s.instance)glGenBuffers(1,&s.instance);
        if(compare_&&!s.reference)glGenBuffers(1,&s.reference);
        if(!s.output)glGenBuffers(1,&s.output);
        bool ok=false;
        if(ranges_buffer_&&planes_buffer_&&(write_only_||s.instance)&&s.output&&(!compare_||s.reference)) {
            auto upload=[](GLuint b,size_t bytes,void const* data,GLenum usage) {
                glBindBuffer(shader_storage_buffer,b);
                glBufferData(shader_storage_buffer,GLsizeiptr(bytes),data,usage);
            };
            if(dirty_) {
                group_audit_plane dummy{};
                upload(ranges_buffer_,ranges_.size()*sizeof(ranges_[0]),ranges_.data(),GL_STATIC_DRAW);
                upload(planes_buffer_,planes_.empty()?sizeof(dummy):planes_.size()*sizeof(planes_[0]),
                    planes_.empty()?&dummy:planes_.data(),GL_STATIC_DRAW);
                if(glGetError()==GL_NO_ERROR){dirty_=false;++mesh_uploads_;}
            }
            bool inputs_ready=!dirty_;
            if(inputs_ready && write_only_)
                inputs_ready=upload_write_only(s,instances_.size()*sizeof(instances_[0]),size_t(total)*sizeof(uint32_t));
            if(inputs_ready) {
                if(!write_only_) {
                    upload(s.instance,instances_.size()*sizeof(instances_[0]),instances_.data(),GL_STREAM_DRAW);
                    if(compare_)upload(s.reference,reference_.size()*sizeof(uint32_t),reference_.data(),GL_STREAM_DRAW);
                    upload(s.output,sizeof(counts)+size_t(total)*sizeof(uint32_t),nullptr,GL_STREAM_READ);
                    counts zero{};glBufferSubData(shader_storage_buffer,0,sizeof(zero),zero.data());
                }
                glBindBufferBase(shader_storage_buffer,2,s.instance);
                glBindBufferBase(shader_storage_buffer,3,ranges_buffer_);
                glBindBufferBase(shader_storage_buffer,4,planes_buffer_);
                if(!write_only_)glBindBufferBase(shader_storage_buffer,5,compare_?s.reference:s.instance);
                glBindBufferBase(shader_storage_buffer,6,s.output);
                glUseProgram(program_.id());
                glUniform4f(slopes_,frustum.far_left,frustum.right,frustum.far_top,frustum.bottom);
                glUniform3f(near_far_,frustum.near_plane,frustum.far_plane,frustum.clip_far?1.f:0.f);
                if(!write_only_)glUniform1i(compare_uniform_,compare_?1:0);
                if(!write_only_&&profile&&!s.timers[0]&&glGenQueries&&glQueryCounter&&glGetQueryObjectui64v)
                    glGenQueries(2,s.timers);
                s.timed=!write_only_&&profile&&s.timers[0]&&s.timers[1];
                if(glGetError()==GL_NO_ERROR) {
                    if(s.timed)glQueryCounter(s.timers[0],GL_TIMESTAMP);
                    ok=dispatch_groups({GLuint(instances_.size()),1,1},limits_,
                        write_only_?0U:(shader_storage_barrier_bit|buffer_update_barrier_bit));
                    // No consumer of mode-6 decisions exists. Fenced slot reuse
                    // prevents overlap; add the consumer-specific barrier when used by draws.
                    if(s.timed)glQueryCounter(s.timers[1],GL_TIMESTAMP);
                    s.fence=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
                    if(!s.fence){s.disabled=true;ok=false;}
                    if(glGetError()!=GL_NO_ERROR)ok=false;
                }
            }
        }
        for(GLuint i=2;i<=6;++i)glBindBufferBase(shader_storage_buffer,i,0);
        glBindBuffer(shader_storage_buffer,GLuint(generic));glUseProgram(GLuint(old_program));
        s.groups=total;
        if(ok){++dispatches_;submitted_+=total;}
        else {++failures_;if(s.fence)s.disabled=true;}
        submit_us_+=elapsed(start);
    }
    void log_profile() const {
        if(write_only_) {
            LOG_INFO("PERF gpu_group_visibility view=main write_only=true dispatches=",dispatches_,
                " fence_completed=",completed_," submitted=",submitted_,
                " failures=",failures_," busy_skips=",busy_,
                " cached_ranges=",ranges_.size()," cached_planes=",planes_.size(),
                " mesh_uploads=",mesh_uploads_," mesh_hits=",mesh_hits_," mesh_misses=",mesh_misses_,
                " cache_resets=",resets_," input_allocations=",input_allocations_,
                " output_allocations=",output_allocations_," persistent_uploads=",persistent_uploads_,
                " mutable_uploads=",mutable_uploads_," persistent_failures=",persistent_failures_,
                " prepare_us_per_dispatch=",dispatches_?prepare_us_/dispatches_:0,
                " submit_us_per_dispatch=",dispatches_?submit_us_/dispatches_:0,
                " NOTE=cumulative;no_readback;no_aggregation;no_GPU_timers;no_draw_changes");
            return;
        }
        LOG_INFO("PERF gpu_group_visibility view=main compare_cpu=",compare_,
            " dispatches=",dispatches_," completed=",completed_," submitted=",submitted_,
            " processed=",totals_[0]," cpu_frustum=",totals_[1]," gpu_frustum=",totals_[2],
            " cpu_backface=",totals_[3]," gpu_backface=",totals_[4],
            " gpu_only_rejected=",totals_[5]," cpu_only_rejected=",totals_[6],
            " reason_mismatch=",totals_[7]," invalid_results=",invalid_," failures=",failures_,
            " busy_skips=",busy_," cached_ranges=",ranges_.size()," cached_planes=",planes_.size(),
            " mesh_uploads=",mesh_uploads_," mesh_hits=",mesh_hits_," mesh_misses=",mesh_misses_,
            " cache_resets=",resets_," prepare_us_per_dispatch=",dispatches_?prepare_us_/dispatches_:0,
            " reference_us_per_dispatch=",dispatches_?reference_us_/dispatches_:0,
            " submit_us_per_dispatch=",dispatches_?submit_us_/dispatches_:0,
            " gpu_us_per_sample=",gpu_samples_?gpu_ns_/gpu_samples_/1000U:0,
            " gpu_samples=",gpu_samples_," NOTE=cumulative;CPU_mesh_context;no_draw_changes");
    }
};
} // namespace jkgm::modern_gl
