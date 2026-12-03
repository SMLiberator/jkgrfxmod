#pragma once
// Generation-only GPU mesh visibility audit. No result is consumed by a draw.
// Inputs are immutable CPU snapshots; per-view compacted indices are unordered.
#include "hiz_depth_pyramid.hpp"
#include "gpu_3do_preview.hpp"
#include "gpu_3do_frustum.hpp"
#include "gpu_group_visibility_audit.hpp"
#include <array>
#include <chrono>
#include <vector>
#include <cmath>
#include <type_traits>
#include <unordered_map>
#include <memory>

namespace jkgm::modern_gl {
// Mesh identity is an index into a retained immutable geometry table;
// instance matrices are WORLD space, never expanded per camera.
struct gpu_scene_mesh_record {
    std::array<float,4> lo{},hi{};
    std::array<uint32_t,4> counts{}; // vertices, indices, groups, reserved
};
struct gpu_scene_instance_record {
    std::array<float,4> r{},f{},u{},o{};
    std::array<uint32_t,4> meta{}; // mesh index, source index, geometry mode, reserved
};
static_assert(sizeof(gpu_scene_mesh_record)==48 &&
    std::is_standard_layout_v<gpu_scene_mesh_record>,"std430 mesh descriptor");
static_assert(sizeof(gpu_scene_instance_record)==80 &&
    std::is_standard_layout_v<gpu_scene_instance_record>,"std430 instance descriptor");
inline bool visibility_audit_eligible(gpu_3do_instance const& inst) {
    return inst.geometry && !inst.shadow_only && !inst.camera_hud &&
        !inst.is_sprite_quad && !inst.is_projected_decal && !inst.skybox_vertex_lighting &&
        !inst.transient_procedural && !inst.saber_trail_active &&
        inst.thing_opacity>0.0f && std::isfinite(inst.thing_opacity);
}
inline constexpr char visibility_audit_source[]=R"glsl(#version 430 core
layout(local_size_x=64) in;
struct Instance {vec4 r,f,u,o;uvec4 meta;};
struct Mesh {vec4 lo,hi;uvec4 counts;};
layout(std430,binding=2) readonly buffer Candidates {Instance candidates[];};
layout(std430,binding=4) readonly buffer Meshes {Mesh meshes[];};
layout(std430,binding=5) readonly buffer Reference {uint cpu_reference[];};
uniform vec3 view_r,view_f,view_u,view_o;
uniform int compare_cpu;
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
    Instance c=candidates[i];
    Mesh mesh=meshes[c.meta.x];
    // Compose camera and world transforms on GPU, in the same native
    // x=right,y=forward,z=up convention used by the graphics shaders.
    precise vec3 r=view_u*c.r.z+view_f*c.r.y+view_r*c.r.x;
    precise vec3 f=view_u*c.f.z+view_f*c.f.y+view_r*c.f.x;
    precise vec3 u=view_u*c.u.z+view_f*c.u.y+view_r*c.u.x;
    precise vec3 o=view_u*c.o.z+view_f*c.o.y+view_r*c.o.x+view_o;
    vec3 local=(mesh.lo.xyz+mesh.hi.xyz)*0.5;
    vec3 e=(mesh.hi.xyz-mesh.lo.xyz)*0.5;
    vec3 center=r*local.x+f*local.y+u*local.z+o;
    vec3 extent=abs(r)*e.x+abs(f)*e.y+abs(u)*e.z;
    bool valid=finite3(center)&&finite3(extent)&&all(greaterThanEqual(e,vec3(0)));
    vec3 magnitude=abs(o)+abs(r)*max(abs(mesh.lo.x),abs(mesh.hi.x))+
        abs(f)*max(abs(mesh.lo.y),abs(mesh.hi.y))+
        abs(u)*max(abs(mesh.lo.z),abs(mesh.hi.z));
    // Allow additional roundoff from GPU camera composition, especially
    // when large world/camera translations nearly cancel.
    magnitude+=abs(view_o)+abs(view_r)*abs(c.o.x)+
        abs(view_f)*abs(c.o.y)+abs(view_u)*abs(c.o.z);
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
    bool cpu=false;
    if(compare_cpu!=0)cpu=cpu_reference[i]!=0u;
    atomicAdd(processed,1u);
    if(cpu)atomicAdd(cpu_rejected,1u);
    if(rejected)atomicAdd(gpu_rejected,1u);
    if(compare_cpu!=0) {
        if(rejected && !cpu)atomicAdd(gpu_only_rejected,1u);
        if(cpu && !rejected)atomicAdd(cpu_only_rejected,1u);
    }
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
    gpu_group_visibility_audit group_audit_;
    bool group_mode_=false;
    // Main prepare/run are consecutive; borrowed references avoid copying full instances.
    std::vector<gpu_3do_instance const*> group_instances_;
    GLint count_=-1,slopes_=-1,near_far_=-1,projection_=-1,hiz_levels_=-1;
    std::array<GLuint,3> limits_{};
    size_t block_bytes_=0;
    bool ready_=false;
    GLint compare_cpu_=-1,view_r_=-1,view_f_=-1,view_u_=-1,view_o_=-1;
    bool compare_cpu_enabled_=true;
    GLuint scene_buffer_=0,mesh_buffer_=0;
    bool scene_valid_=false,mesh_dirty_=true;
    size_t scene_group_=0;
    uint64_t scene_serial_=0;
    std::vector<gpu_scene_instance_record> records_;
    std::vector<gpu_scene_mesh_record> meshes_;
    std::vector<uint32_t> reference_;
    struct mesh_lookup_entry {
        std::weak_ptr<gpu_3do_geometry const> owner;
        uint32_t index=0;
    };
    std::unordered_map<gpu_3do_geometry const*,mesh_lookup_entry> mesh_lookup_;
    static constexpr size_t mesh_cache_limit=65536;
    struct scene_stats {
        uint64_t uploads=0,instances=0,bytes=0,mesh_uploads=0,mesh_bytes=0,
            mesh_hits=0,mesh_misses=0,cache_resets=0,failures=0,cpu_us=0;
    };
    std::array<scene_stats,3> scene_stats_{};
    using clock=std::chrono::steady_clock;
    using result=std::array<uint32_t,8>;
    static constexpr GLuint input_binding=2,output_binding=3,mesh_binding=4,reference_binding=5;
    struct slot {
        GLuint input=0,output=0;
        GLuint timers[2]{};
        GLsync fence=nullptr;
        uint32_t count=0;
        bool disabled=false,compared=false;
    };
    struct view_state {
        std::array<slot,3> slots{};
        size_t cursor=0;
    };
    struct counters {
        uint64_t dispatches=0,submitted=0,completed=0,skipped=0,failures=0,
            invalid_results=0,cpu_us=0,gpu_ns=0,gpu_samples=0,reference_tests=0;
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
            bool const valid=visibility_audit_counts_valid(values,s.count,s.compared);
            if(s.compared)stats.reference_tests+=s.count;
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
    bool ready() const{return group_mode_?group_audit_.ready():ready_;}
    bool initialize(int mode=1) {
        group_mode_=mode>=4;
        if(group_mode_)return group_audit_.initialize(mode==4,mode==6);
        compare_cpu_enabled_=mode!=3;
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
        if(bindings<=int(reference_binding) || blocks<4 || bytes<80) {
            LOG_WARNING("GL_GPU_VISIBILITY_AUDIT insufficient scene SSBO limits");
            return false;
        }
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
        compare_cpu_=glGetUniformLocation(program_.id(),"compare_cpu");
        view_r_=glGetUniformLocation(program_.id(),"view_r");
        view_f_=glGetUniformLocation(program_.id(),"view_f");
        view_u_=glGetUniformLocation(program_.id(),"view_u");
        view_o_=glGetUniformLocation(program_.id(),"view_o");
        ready_=count_>=0 && slopes_>=0 && near_far_>=0 && projection_>=0 && hiz_levels_>=0 &&
            compare_cpu_>=0 && view_r_>=0 && view_f_>=0 && view_u_>=0 && view_o_>=0;
        LOG_INFO("GL_GPU_VISIBILITY_AUDIT ready=",ready_,
            " max_block_bytes=",block_bytes_," world_scene=true compare_cpu=",compare_cpu_enabled_,
            " instance_bytes=",sizeof(gpu_scene_instance_record),
            " mesh_bytes=",sizeof(gpu_scene_mesh_record)," NOTE=diagnostic_only");
        return ready_;
    }
    void release(bool current=true) {
        group_audit_.release(current);group_instances_.clear();
        ready_=false;scene_valid_=false;
        if(current) {
            if(scene_buffer_)glDeleteBuffers(1,&scene_buffer_);
            if(mesh_buffer_)glDeleteBuffers(1,&mesh_buffer_);
        }
        scene_buffer_=mesh_buffer_=0;
        records_.clear();meshes_.clear();mesh_lookup_.clear();reference_.clear();
        mesh_dirty_=true;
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
    // One upload per acquired scene. The shared cube uses one scene for
    // all six dispatches. Orphaned mutable storage keeps earlier commands
    // valid; no CPU wait or per-face transform upload is required.
    template<class Range,class Deref>
    bool prepare(size_t view_index,Range const& instances,Deref deref,uint64_t serial) {
        scene_valid_=false;
        if(group_mode_) {
            if(view_index!=hiz_depth_pyramid::main_view || !group_audit_.ready())return false;
            group_instances_.clear();
            for(auto const& item:instances) {
                auto const& inst=deref(item);
                if(visibility_audit_eligible(inst))group_instances_.push_back(&inst);
            }
            scene_serial_=serial;
            return !group_instances_.empty();
        }
        if(!ready_ || view_index>=views_.size())return false;
        auto const started=clock::now();
        scene_group_=group(view_index);scene_serial_=serial;
        auto& stats=scene_stats_[scene_group_];
        size_t const max_meshes=(std::min)(mesh_cache_limit,
            block_bytes_/sizeof(gpu_scene_mesh_record));
        if(meshes_.size()>=max_meshes) {
            meshes_.clear();mesh_lookup_.clear();mesh_dirty_=true;++stats.cache_resets;
        }
        records_.clear();
        size_t const max_records=(std::min)(block_bytes_/sizeof(gpu_scene_instance_record),
            size_t(std::numeric_limits<uint32_t>::max()/64U));
        size_t source_index=0;
        for(auto const& item:instances) {
            size_t const index=source_index++;
            auto const& inst=deref(item);
            if(!visibility_audit_eligible(inst) || !gpu_3do_matrix_finite(inst.transform))continue;
            auto const* key=inst.geometry.get();
            auto found=mesh_lookup_.find(key);
            uint32_t mesh_index=0;
            // Compare ownership, not just the address: geometry cache
            // eviction/reallocation must not alias an old descriptor.
            if(found!=mesh_lookup_.end() && !found->second.owner.expired() &&
               !found->second.owner.owner_before(inst.geometry) &&
               !inst.geometry.owner_before(found->second.owner)) {
                mesh_index=found->second.index;++stats.mesh_hits;
            } else {
                std::array<float,3> lo{},hi{};
                if(!inst.geometry->cached_group_bounds(lo,hi))continue;
                bool valid=true;
                for(int i=0;i<3;++i)if(!std::isfinite(lo[i]) ||
                    !std::isfinite(hi[i]) || lo[i]>hi[i])valid=false;
                if(!valid)continue;
                if(meshes_.size()>=max_meshes){++stats.failures;return false;}
                gpu_scene_mesh_record mesh{};
                for(int i=0;i<3;++i){mesh.lo[i]=lo[i];mesh.hi[i]=hi[i];}
                mesh.counts={uint32_t(inst.geometry->vertices.size()),
                    uint32_t(inst.geometry->indices.size()),
                    uint32_t(inst.geometry->groups.size()),0U};
                mesh_index=uint32_t(meshes_.size());
                meshes_.push_back(mesh);
                mesh_lookup_[key]={inst.geometry,mesh_index};
                mesh_dirty_=true;++stats.mesh_misses;
            }
            if(records_.size()>=max_records || index>std::numeric_limits<uint32_t>::max()) {
                ++stats.failures;return false;
            }
            gpu_scene_instance_record rec{};
            for(int i=0;i<3;++i) {
                rec.r[i]=inst.transform[i];rec.f[i]=inst.transform[i+3];
                rec.u[i]=inst.transform[i+6];rec.o[i]=inst.transform[i+9];
            }
            rec.meta={mesh_index,uint32_t(index),inst.effective_geometry_mode,0U};
            records_.push_back(rec);
        }
        if(records_.empty())return false;
        GLint previous=0;glGetIntegerv(0x90D3,&previous);
        instance_stream::clear_errors();
        if(!scene_buffer_)glGenBuffers(1,&scene_buffer_);
        if(!mesh_buffer_)glGenBuffers(1,&mesh_buffer_);
        if(scene_buffer_ && mesh_buffer_) {
            if(mesh_dirty_) {
                glBindBuffer(shader_storage_buffer,mesh_buffer_);
                glBufferData(shader_storage_buffer,GLsizeiptr(meshes_.size()*sizeof(meshes_[0])),
                    meshes_.data(),GL_STATIC_DRAW);
                if(glGetError()==GL_NO_ERROR) {
                    mesh_dirty_=false;++stats.mesh_uploads;
                    stats.mesh_bytes+=meshes_.size()*sizeof(meshes_[0]);
                }
            }
            if(!mesh_dirty_) {
                glBindBuffer(shader_storage_buffer,scene_buffer_);
                glBufferData(shader_storage_buffer,GLsizeiptr(records_.size()*sizeof(records_[0])),
                    records_.data(),GL_STREAM_DRAW);
                scene_valid_=glGetError()==GL_NO_ERROR;
            }
        }
        glBindBuffer(shader_storage_buffer,GLuint(previous));
        if(scene_valid_) {
            ++stats.uploads;stats.instances+=records_.size();
            stats.bytes+=records_.size()*sizeof(records_[0]);
        } else ++stats.failures;
        stats.cpu_us+=uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
            clock::now()-started).count());
        return scene_valid_;
    }
    void run(size_t view_index,
        gpu_3do_matrix34 const& view,gpu_3do_native_frustum const& frustum,
        float half_h,float aspect,float inverse_far,hiz_image const* depth,
        uint64_t serial,bool profile) {
        if(group_mode_) {
            if(view_index==hiz_depth_pyramid::main_view && scene_serial_==serial)
                group_audit_.run(group_instances_,[](gpu_3do_instance const* i)->gpu_3do_instance const&{return *i;},
                    visibility_audit_eligible,view,frustum,profile);
            group_instances_.clear();return;
        }
        if(!ready_ || view_index>=views_.size() || !frustum_valid(frustum) ||
           !gpu_3do_matrix_finite(view) || !scene_valid_ ||
           scene_group_!=group(view_index) || scene_serial_!=serial)return;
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
        // CPU parity remains opt-in. The production-style mode performs
        // no per-camera CPU modelview or bounds work at all.
        if(compare_cpu_enabled_) {
            reference_.resize(records_.size());
            for(size_t i=0;i<records_.size();++i) {
                auto const& rec=records_[i];
                auto const& mesh=meshes_[rec.meta[0]];
                gpu_3do_matrix34 world{};
                std::array<float,3> lo{},hi{};
                for(int k=0;k<3;++k) {
                    world[k]=rec.r[k];world[k+3]=rec.f[k];
                    world[k+6]=rec.u[k];world[k+9]=rec.o[k];
                    lo[k]=mesh.lo[k];hi[k]=mesh.hi[k];
                }
                auto const mv=gpu_3do_native_modelview(view,world);
                reference_[i]=gpu_3do_batch_outside_frustum(frustum,mv,lo,hi)?1U:0U;
            }
        }
        auto const count=uint32_t(records_.size());
        std::array<GLuint,3> groups{{(count+63U)/64U,1,1}};
        size_t const output_bytes=sizeof(result)+size_t(count)*sizeof(uint32_t);
        if(output_bytes>block_bytes_ || !valid_dispatch(groups,limits_)) {
            ++stats.failures;return;
        }
        // These two indexed bindings are private to this experiment. Do
        // not overwrite a foreign range binding; fail open if occupied.
        GLint a=0,b=0,c=0,d=0,generic=0,program=0,active=0,texture=0,sampler=0;
        glGetIntegeri_v(0x90D3,input_binding,&a);
        glGetIntegeri_v(0x90D3,output_binding,&b);
        glGetIntegeri_v(0x90D3,mesh_binding,&c);
        glGetIntegeri_v(0x90D3,reference_binding,&d);
        if(a || b || c || d){++stats.failures;return;}
        glGetIntegerv(0x90D3,&generic);
        glGetIntegerv(GL_CURRENT_PROGRAM,&program);
        glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D,&texture);
        glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
        glBindSampler(0,0);
        instance_stream::clear_errors();
        if(compare_cpu_enabled_ && !s.input)glGenBuffers(1,&s.input);
        if(!s.output)glGenBuffers(1,&s.output);
        bool ok=false;
        if((!compare_cpu_enabled_ || s.input) && s.output) {
            glBindBufferBase(shader_storage_buffer,input_binding,scene_buffer_);
            glBindBufferBase(shader_storage_buffer,mesh_binding,mesh_buffer_);
            if(compare_cpu_enabled_) {
                glBindBuffer(shader_storage_buffer,s.input);
                glBufferData(shader_storage_buffer,GLsizeiptr(reference_.size()*sizeof(reference_[0])),
                    reference_.data(),GL_STREAM_DRAW);
            }
            // When reference comparisons are off the shader never reads
            // binding 5; bind an existing valid buffer rather than zero.
            glBindBufferBase(shader_storage_buffer,reference_binding,
                compare_cpu_enabled_?s.input:scene_buffer_);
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
            glUniform1i(compare_cpu_,compare_cpu_enabled_?1:0);
            glUniform3fv(view_r_,1,view.data());
            glUniform3fv(view_f_,1,view.data()+3);
            glUniform3fv(view_u_,1,view.data()+6);
            glUniform3fv(view_o_,1,view.data()+9);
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
        glBindBufferBase(shader_storage_buffer,mesh_binding,0);
        glBindBufferBase(shader_storage_buffer,reference_binding,0);
        glBindBuffer(shader_storage_buffer,GLuint(generic));
        glUseProgram(GLuint(program));
        glBindTexture(GL_TEXTURE_2D,GLuint(texture));
        glBindSampler(0,GLuint(sampler));
        glActiveTexture(GLenum(active));
        s.count=count;s.compared=compare_cpu_enabled_;
        if(ok){++stats.dispatches;stats.submitted+=count;}
        else {++stats.failures;if(s.fence)s.disabled=true;}
        state.cursor=(state.cursor+1U)%state.slots.size();
        stats.cpu_us+=uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
            clock::now()-started).count());
    }
    void log_profile() const {
        if(group_mode_){group_audit_.log_profile();return;}
        static constexpr char const* names[]={"main","planar","shared_face"};
        for(size_t i=0;i<stats_.size();++i) {
            auto const& scene=scene_stats_[i];
            if(scene.uploads || scene.failures)
                LOG_INFO("PERF gpu_scene_buffers view=",i==2?"shared":names[i],
                    " uploads=",scene.uploads," instances=",scene.instances,
                    " instance_bytes=",scene.bytes," mesh_uploads=",scene.mesh_uploads,
                    " mesh_bytes=",scene.mesh_bytes," mesh_hits=",scene.mesh_hits,
                    " mesh_misses=",scene.mesh_misses," cached_meshes=",meshes_.size(),
                    " cache_resets=",scene.cache_resets," failures=",scene.failures,
                    " cpu_us_per_upload=",scene.uploads?scene.cpu_us/scene.uploads:0U,
                    " NOTE=cumulative;one_upload_per_acquired_scene");
            auto const& s=stats_[i];auto const& t=s.totals;
            if(!s.dispatches && !s.failures && !s.skipped)continue;
            LOG_INFO("PERF gpu_visibility_audit view=",names[i],
                " dispatches=",s.dispatches," submitted=",s.submitted,
                " completed=",s.completed," processed=",t[0],
                " reference_tests=",s.reference_tests,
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
