#pragma once
#include "modern_gl.hpp"
#include "gpu_3do_preview.hpp"
#include <memory>
#include <unordered_map>
#include "base/log.hpp"
#include <vector>
#include <algorithm>

namespace jkgm::modern_gl {
// Real main-camera opaque draw consumer. CPU supplies material anchors and
// already accepted whole meshes; GPU culls the remaining group occurrences
// and writes packed membership IDs plus one indirect command per anchor.
class gpu_opaque_group_compute {
public:
    struct candidate {
        std::array<float,4> eye{};
        std::array<uint32_t,4> meta{}; // context ID, valid eye, seed merge rank, capture frustum test
    };
    struct plane {std::array<float,4> anchor{},normal{};};
    // Offsets/counts are RGBA32F texels, not bytes. Source is a compact
    // CPU staging array; destination retains the existing graphics ABI.
    struct texel_span {size_t source,destination,count;};
    struct job {
        std::array<uint32_t,4> input{}; // candidate first/count, plane first/count
        std::array<uint32_t,4> output{}; // scalar membership offset, seed count, index count, first index
        std::array<uint32_t,4> merge{}; // seed record first, interleaved, baseInstance texel offset, capture bounds enabled
        // Used only for partially contained cube capture classes.
        std::array<float,4> bounds_min{},bounds_max{},capture_frustum{}; // near, far (0=off), horizontal, vertical
    };
    static_assert(sizeof(candidate)==32 && sizeof(plane)==32 && sizeof(job)==96,"opaque compute std430 ABI");
private:
    static constexpr char source[]=R"glsl(#version 430 core
layout(local_size_x=64) in;
struct Candidate {vec4 eye;uvec4 meta;};
struct Plane {vec4 anchor,normal;};
struct Job {uvec4 input_data,output_data,merge_data;vec4 bounds_min,bounds_max,capture_frustum;};
struct Command {uint count,instance_count,first_index;int base_vertex;uint base_instance;};
layout(std430,binding=2) readonly buffer Candidates {Candidate candidates[];};
layout(std430,binding=3) readonly buffer Planes {Plane planes[];};
layout(std430,binding=4) readonly buffer Jobs {Job jobs[];};
// Identical bytes to the graphics shader's vec4[] instance buffer.
layout(std430,binding=5) buffer Membership {float data[];};
layout(std430,binding=6) writeonly buffer Commands {Command commands[];};
#ifdef OPAQUE_TILED_COMPACTION
shared uint lane_counts[64];
shared uint lane_offsets[64];
shared uint block_totals[8];
#else
shared uint prefix[64];
shared uint written;
#endif
bool finite3(vec3 v){return !any(isnan(v))&&!any(isinf(v));}
// Capture candidates address six-vec4 affine records in the immutable
// prefix of Membership. Compute writes only disjoint membership suffixes.
// Match the CPU camera-space AABB enclosure, rejecting conservatively.
bool capture_outside(Candidate c,Job j) {
    vec3 lo=j.bounds_min.xyz,hi=j.bounds_max.xyz;
    vec4 f=j.capture_frustum;
    if(!finite3(lo)||!finite3(hi)||any(greaterThan(lo,hi))||
       any(isnan(f))||any(isinf(f))||f.z<=0.0||f.w<=0.0)return false;
    uint b=c.meta.x*24u;
    vec3 x=vec3(data[b],data[b+1u],data[b+2u]);
    vec3 y=vec3(data[b+4u],data[b+5u],data[b+6u]);
    vec3 z=vec3(data[b+8u],data[b+9u],data[b+10u]);
    vec3 t=vec3(data[b+12u],data[b+13u],data[b+14u]);
    vec3 center=0.5*lo+0.5*hi;
    vec3 halfsize=0.5*hi-0.5*lo;
    vec3 p=x*center.x+y*center.y+z*center.z+t;
    vec3 e=abs(x)*halfsize.x+abs(y)*halfsize.y+abs(z)*halfsize.z;
    vec3 magnitude=max(abs(lo),abs(hi));
    vec3 bound=abs(x)*magnitude.x+abs(y)*magnitude.y+abs(z)*magnitude.z+abs(t);
    float margin=1e-5*(1.0+(bound.x+bound.y+bound.z)*max(1.0,max(f.z,f.w))+abs(f.x)+abs(f.y));
    if(!finite3(p)||!finite3(e)||!finite3(bound)||isnan(margin)||isinf(margin))return false;
    if(p.y+e.y<f.x-margin)return true;
    if(f.y>0.0&&p.y-e.y>f.y+margin)return true;
    if(abs(p.x)-f.z*p.y>e.x+f.z*e.y+margin)return true;
    if(abs(p.z)-f.w*p.y>e.z+f.w*e.y+margin)return true;
    return false;
}
bool visible(Candidate c,Job j) {
    if(j.merge_data.w!=0u&&c.meta.w!=0u&&capture_outside(c,j))return false;
    if(c.meta.y==0u||j.input_data.w==0u||!finite3(c.eye.xyz))return true;
    for(uint p=0u;p<j.input_data.w;++p) {
        Plane v=planes[j.input_data.z+p];
        if(!finite3(v.anchor.xyz)||!finite3(v.normal.xyz))return true;
        precise vec3 d=c.eye.xyz-v.anchor.xyz;
        precise float side=(d.x*v.normal.x+d.y*v.normal.y)+d.z*v.normal.z;
        vec3 m=(abs(c.eye.xyz)+abs(v.anchor.xyz))*abs(v.normal.xyz);
        float margin=1e-5*(m.x+m.y+m.z)+1e-30;
        if(isnan(side)||isinf(side)||isnan(margin)||isinf(margin)||side>=-margin)return true;
    }
    return false;
}
#ifdef OPAQUE_TILED_COMPACTION
// Merge CPU-visible seeds with the deferred class list by source rank.
// Exactly the same rank lookup as the original scan.
Candidate source_candidate(Job j,uint i,out bool seed) {
    seed=false;
    if(j.merge_data.y!=0u) {
        uint lo=0u,hi=j.output_data.y;
        while(lo<hi) {
            uint mid=lo+(hi-lo)/2u;
            if(candidates[j.merge_data.x+mid].meta.z<i)lo=mid+1u;
            else hi=mid;
        }
        if(lo<j.output_data.y && candidates[j.merge_data.x+lo].meta.z==i) {
            seed=true;
            return candidates[j.merge_data.x+lo];
        }
        return candidates[j.input_data.x+i-lo];
    }
    return candidates[j.input_data.x+i];
}
void main() {
    uint lane=gl_LocalInvocationID.x;
    uint id=gl_WorkGroupID.x;
    Job j=jobs[id];
    bool interleaved=j.merge_data.y!=0u;
    uint total=j.input_data.y+(interleaved?j.output_data.y:0u);
    uint initial=interleaved?0u:j.output_data.y;
    // No planes means every candidate is visible, including double-sided
    // ranges. No workgroup scan or synchronization is needed.
    if(j.input_data.w==0u&&j.merge_data.w==0u) {
        for(uint i=lane;i<total;i+=64u) {
            bool seed;
            Candidate c=source_candidate(j,i,seed);
            data[j.output_data.x+initial+i]=float(c.meta.x);
        }
        if(lane==0u)commands[id]=Command(j.output_data.z,initial+total,j.output_data.w,0,j.merge_data.z);
        return;
    }
    // Each lane owns four consecutive ranks, preserving source order.
    // A tile contains 256 candidates, with eight independent 8-lane
    // scans. The first eight lanes produce block-local exclusive
    // offsets and totals; all lanes then add preceding block totals.
    // Keep the running output offset private and identical in each lane.
    uint written_local=initial;
    uint block=lane/8u;
    for(uint base=0u;base<total;base+=256u) {
        uint first=base+lane*4u;
        uint mask=0u;
        uvec4 ids=uvec4(0u);
        for(uint k=0u;k<4u;++k) {
            uint i=first+k;
            if(i<total) {
                bool seed;
                Candidate c=source_candidate(j,i,seed);
                if(seed||visible(c,j)) {
                    mask|=1u<<k;
                    ids[k]=c.meta.x;
                }
            }
        }
        lane_counts[lane]=uint(bitCount(mask));
        barrier();
        if(lane<8u) {
            uint sum=0u;
            for(uint k=0u;k<8u;++k) {
                uint index=lane*8u+k;
                lane_offsets[index]=sum;
                sum+=lane_counts[index];
            }
            block_totals[lane]=sum;
        }
        barrier();
        uint before=lane_offsets[lane];
        uint tile_total=0u;
        for(uint k=0u;k<8u;++k) {
            uint count=block_totals[k];
            tile_total+=count;
            if(k<block)before+=count;
        }
        uint offset=j.output_data.x+written_local+before;
        for(uint k=0u;k<4u;++k) {
            if((mask&(1u<<k))!=0u)data[offset++]=float(ids[k]);
        }
        written_local+=tile_total;
        // Next tile writes only lane_counts before its first barrier.
        // That barrier protects all previous reads of lane_offsets and
        // block_totals before the block leaders overwrite them. No third
        // barrier or shared running counter is required.
    }
    if(lane==0u)commands[id]=Command(j.output_data.z,written_local,j.output_data.w,0,j.merge_data.z);
}
#else
void main() {
    uint lane=gl_LocalInvocationID.x;
    uint id=gl_WorkGroupID.x;
    Job j=jobs[id];
    bool interleaved=j.merge_data.y!=0u;
    uint total=j.input_data.y+(interleaved?j.output_data.y:0u);
    if(lane==0u)written=interleaved?0u:j.output_data.y;
    barrier();
    // CPU seeds are already known visible. The common prefix path needs no
    // merge. For interleaving, seed ranks encode their positions in the
    // unculled input; binary search removes the need to expand class lists.
    for(uint base=0u;base<total;base+=64u) {
        uint i=base+lane;
        bool keep=false;
        Candidate c;
        if(i<total) {
            if(interleaved) {
                uint lo=0u,hi=j.output_data.y;
                while(lo<hi) {
                    uint mid=lo+(hi-lo)/2u;
                    if(candidates[j.merge_data.x+mid].meta.z<i)lo=mid+1u;
                    else hi=mid;
                }
                if(lo<j.output_data.y && candidates[j.merge_data.x+lo].meta.z==i) {
                    c=candidates[j.merge_data.x+lo];keep=true;
                } else {
                    c=candidates[j.input_data.x+i-lo];keep=visible(c,j);
                }
            } else {c=candidates[j.input_data.x+i];keep=visible(c,j);}
        }
        prefix[lane]=keep?1u:0u;
        barrier();
        for(uint step=1u;step<64u;step*=2u) {
            uint add=lane>=step?prefix[lane-step]:0u;
            barrier();
            prefix[lane]+=add;
            barrier();
        }
        uint offset=written;
        if(keep)data[j.output_data.x+offset+prefix[lane]-1u]=float(c.meta.x);
        barrier();
        if(lane==0u)written+=prefix[63];
        barrier();
    }
    if(lane==0u)commands[id]=Command(j.output_data.z,written,j.output_data.w,0,j.merge_data.z);
}
#endif
)glsl";
    struct storage {GLuint id=0;size_t capacity=0;void* mapping=nullptr;};
    struct slot {
        std::array<storage,5> buffers{};
        GLsync fence=nullptr;
        uint64_t plane_generation=0;
        bool retired=false;
    };
    // Immutable geometry only. Never retain a native material, draw anchor,
    // GL mesh address, or frame-specific instance index in this cache.
    struct cached_planes {
        std::weak_ptr<gpu_3do_geometry const> owner;
        uint32_t first=0;
    };
    std::unordered_map<gpu_3do_geometry const*,cached_planes> plane_lookup_;
    std::vector<plane> cached_planes_;
    uint64_t plane_generation_=1;
    bool plane_reset_pending_=false;
    void reset_plane_cache() {
        plane_lookup_.clear();cached_planes_.clear();
        ++plane_generation_;++plane_cache_resets;
        plane_reset_pending_=false;
    }
    std::vector<slot> slots_=std::vector<slot>(3U);
    size_t next_=0,limit_=0;
    std::array<GLuint,3> limits_{};
    compute_program program_;
    bool ready_=false,tiled_=false;
    void destroy(storage& b) {
        if(b.mapping) {glBindBuffer(shader_storage_buffer,b.id);glUnmapBuffer(shader_storage_buffer);}
        if(b.id)glDeleteBuffers(1,&b.id);
        b={};
    }
    bool upload(storage& b,void const* data,size_t bytes,bool copy=true) {
        if(!bytes||bytes>limit_)return false;
        if(b.capacity<bytes) {
            size_t const capacity=stream_capacity(b.capacity,bytes,limit_);
            if(!capacity)return false;
            destroy(b);glGenBuffers(1,&b.id);
            if(!b.id)return false;
            glBindBuffer(shader_storage_buffer,b.id);
            if(data) {
                GLbitfield const flags=GL_MAP_WRITE_BIT|map_persistent_bit|map_coherent_bit;
                api.buffer_storage(shader_storage_buffer,GLsizeiptr(capacity),nullptr,flags);
                if(glGetError()==GL_NO_ERROR)
                    b.mapping=glMapBufferRange(shader_storage_buffer,0,GLsizeiptr(capacity),flags);
                if(!b.mapping || glGetError()!=GL_NO_ERROR) {destroy(b);return false;}
            } else {
                glBufferData(shader_storage_buffer,GLsizeiptr(capacity),nullptr,GL_DYNAMIC_COPY);
                if(glGetError()!=GL_NO_ERROR){destroy(b);return false;}
            }
            b.capacity=capacity;++allocations;
        }
        if(data) {
            if(!b.mapping)return false;
            if(copy)std::memcpy(b.mapping,data,bytes);
        }
        return true;
    }
public:
    uint64_t dispatches=0,failures=0,busy=0,allocations=0,jobs_submitted=0,candidates_submitted=0,draws=0;
    uint64_t membership_upload_bytes=0,membership_reserved_bytes=0,membership_copy_spans=0;
    uint64_t mdi_calls=0,mdi_commands=0;
    uint64_t plane_cache_hits=0,plane_cache_misses=0,plane_cache_resets=0,
        plane_cache_capacity_fallbacks=0,plane_uploads=0,plane_upload_bytes=0,plane_upload_skips=0;
    bool ready() const{return ready_;}
    size_t cached_plane_count() const{return cached_planes_.size();}
    void begin_plane_cache_frame() {
        // Never reset while jobs from this CPU frame hold offsets. In-flight
        // draws use their own fenced plane buffer, not the CPU vector.
        if(plane_reset_pending_)reset_plane_cache();
    }
    bool cached_plane_range(std::shared_ptr<gpu_3do_geometry const> const& geo,
                            uint32_t first,uint32_t count,uint32_t& offset) {
        offset=0;
        if(!count)return true;
        if(!geo || first>geo->face_planes.size() || count>geo->face_planes.size()-first)return false;
        auto it=plane_lookup_.find(geo.get());
        if(it!=plane_lookup_.end() && !it->second.owner.expired() &&
           !it->second.owner.owner_before(geo) && !geo.owner_before(it->second.owner)) {
            offset=it->second.first+first;++plane_cache_hits;return true;
        }
        size_t const cap=(std::min)(size_t(1048576),limit_/sizeof(plane));
        size_t const n=geo->face_planes.size();
        if(n>cap) {++plane_cache_capacity_fallbacks;return false;}
        if(n>cap-cached_planes_.size() || plane_lookup_.size()>=16384U) {
            plane_reset_pending_=true;++plane_cache_capacity_fallbacks;return false;
        }
        uint32_t const base=uint32_t(cached_planes_.size());
        for(auto const& v:geo->face_planes) {
            plane q{};
            for(size_t k=0;k<3;++k){q.anchor[k]=v.anchor[k];q.normal[k]=v.normal[k];}
            cached_planes_.push_back(q);
        }
        plane_lookup_.insert_or_assign(geo.get(),cached_planes{geo,base});
        ++plane_generation_;++plane_cache_misses;
        offset=base+first;return true;
    }
    bool tiled() const{return tiled_;}
    bool initialize(bool tiled,size_t slot_count=3U) {
        slots_.resize(slot_count);
        if(!api.caps.compute||!api.caps.ssbo||!api.caps.indirect||!api.caps.buffer_storage||
           !api.buffer_storage||!glMapBufferRange||!glUnmapBuffer||!glGetIntegeri_v||
           !glBindBufferBase||!glFenceSync||!glClientWaitSync||!glDeleteSync||!instance_ssbo_bytes)return false;
        GLint bindings=0,blocks=0;glGetIntegerv(max_shader_storage_buffer_bindings,&bindings);
        glGetIntegerv(0x90DB,&blocks);
        if(bindings<7||blocks<5)return false;
        limit_=(std::min)(instance_ssbo_bytes,size_t(64U*1024U*1024U));
        limits_=compute_group_limits();
        std::string error;
        tiled_=tiled;
        std::string shader=source;
        if(tiled_)shader.insert(shader.find('\n')+1,"#define OPAQUE_TILED_COMPACTION 1\n");
        ready_=program_.build(shader.c_str(),error);
        if(!ready_&&tiled_) {
            LOG_WARNING("GL_GPU_OPAQUE_GROUPS tiled shader failed; retrying original scan: ",error);
            program_.release(true);error.clear();tiled_=false;
            ready_=program_.build(source,error);
        }
        if(!ready_)LOG_WARNING("GL_GPU_OPAQUE_GROUPS shader failed: ",error);
        LOG_INFO("GL_GPU_OPAQUE_GROUPS ready=",ready_," compaction=",tiled_?"tiled256":"scan64");
        return ready_;
    }
    void release(bool current) {
        ready_=false;
        if(current) {
            GLint generic=0;glGetIntegerv(0x90D3,&generic);
            for(auto& s:slots_) {
                if(s.fence)glDeleteSync(s.fence);
                for(auto& b:s.buffers)destroy(b);
            }
            glBindBuffer(shader_storage_buffer,GLuint(generic));
        }
        slots_={};reset_plane_cache();program_.release(current);
    }
    // Fence after the final graphics consumer, not after dispatch.
    struct lease {
        gpu_opaque_group_compute& owner;
        int index=-1;
        GLint previous_indirect=0;
        bool indirect_bound=false;
        explicit lease(gpu_opaque_group_compute& v):owner(v){}
        lease(lease const&)=delete;
        lease& operator=(lease const&)=delete;
        void bind_commands() {
            if(index<0)return;
            glGetIntegerv(0x8F43,&previous_indirect);
            glBindBuffer(draw_indirect_buffer,owner.slots_[size_t(index)].buffers[4].id);
            indirect_bound=true;
        }
        GLuint membership_buffer() const {
            return index<0?0U:owner.slots_[size_t(index)].buffers[3].id;
        }
        void unbind_commands() {
            if(indirect_bound)glBindBuffer(draw_indirect_buffer,GLuint(previous_indirect));
            indirect_bound=false;
        }
        ~lease() {
            unbind_commands();
            if(index<0)return;
            auto& s=owner.slots_[size_t(index)];
            s.fence=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
            if(!s.fence){s.retired=true;++owner.failures;}
        }
    };
    bool run(lease& use,std::vector<candidate> const& candidates,
             std::vector<plane> const& planes,std::vector<job> const& jobs,
             std::vector<std::array<float,4>> const& texels,
             size_t reserved_texels=0,
             std::vector<texel_span> const* spans=nullptr,
             bool use_cached_planes=false,bool bind_output=true) {
        auto const& plane_data=use_cached_planes?cached_planes_:planes;
        bool const sparse=spans!=nullptr;
        size_t const capacity_texels=sparse?reserved_texels:texels.size();
        if(!ready_||jobs.empty()||candidates.empty()||texels.empty()||
           jobs.size()>limits_[0]||jobs.size()>limit_/sizeof(indexed_indirect_command)||
           jobs.size()>limit_/sizeof(job)||candidates.size()>limit_/sizeof(candidate)||
           plane_data.size()>limit_/sizeof(plane)||capacity_texels>limit_/16U||
           texels.size()>capacity_texels)return false;
        if(sparse) {
            // Validate an exact, ordered partition of the compact source.
            // Destination gaps belong only to compute-written membership.
            size_t source_end=0,destination_end=0;
            for(auto const& span:*spans) {
                if(!span.count || span.source!=source_end || span.destination<destination_end ||
                   span.source>texels.size() || span.count>texels.size()-span.source ||
                   span.destination>capacity_texels || span.count>capacity_texels-span.destination) {
                    ++failures;return false;
                }
                source_end=span.source+span.count;destination_end=span.destination+span.count;
            }
            if(source_end!=texels.size()){++failures;return false;}
        }
        for(GLuint i=2;i<=6;++i){GLint b=0;glGetIntegeri_v(0x90D3,i,&b);if(b){++failures;return false;}}
        int selected=-1;
        for(size_t n=0;n<slots_.size();++n) {
            size_t const i=(next_+n)%slots_.size();auto& s=slots_[i];
            if(s.retired)continue;
            if(s.fence) {
                GLenum const status=glClientWaitSync(s.fence,0,0);
                if(status==GL_TIMEOUT_EXPIRED)continue;
                if(status!=GL_ALREADY_SIGNALED&&status!=GL_CONDITION_SATISFIED){s.retired=true;++failures;continue;}
                glDeleteSync(s.fence);s.fence=nullptr;
            }
            selected=int(i);next_=(i+1)%slots_.size();break;
        }
        if(selected<0){++busy;return false;}
        auto& s=slots_[size_t(selected)];
        GLint generic=0,previous_program=0,previous_model=0;
        glGetIntegerv(0x90D3,&generic);glGetIntegerv(GL_CURRENT_PROGRAM,&previous_program);
        glGetIntegeri_v(0x90D3,model_instance_binding,&previous_model);
        instance_stream::clear_errors();
        plane dummy{};
        // The selected slot is fence-complete. An unchanged generation
        // needs no allocation or copy. Invalidate before a potential upload
        // failure so a partial update can never masquerade as a cache hit.
        bool const reuse_planes=use_cached_planes && s.plane_generation==plane_generation_ && s.buffers[1].id;
        if(!reuse_planes)s.plane_generation=0;
        size_t const plane_bytes=plane_data.empty()?sizeof(dummy):plane_data.size()*sizeof(plane);
        bool ok=upload(s.buffers[0],candidates.data(),candidates.size()*sizeof(candidate)) &&
            (reuse_planes || upload(s.buffers[1],plane_data.empty()?&dummy:plane_data.data(),plane_bytes)) &&
            upload(s.buffers[2],jobs.data(),jobs.size()*sizeof(job)) &&
            upload(s.buffers[3],texels.data(),capacity_texels*sizeof(texels[0]),!sparse) &&
            upload(s.buffers[4],nullptr,jobs.size()*sizeof(indexed_indirect_command));
        if(ok) {
            if(reuse_planes)++plane_upload_skips;
            else {
                ++plane_uploads;plane_upload_bytes+=plane_bytes;
                if(use_cached_planes)s.plane_generation=plane_generation_;
            }
        }
        if(ok && sparse) {
            auto* destination=static_cast<unsigned char*>(s.buffers[3].mapping);
            for(auto const& span:*spans)
                std::memcpy(destination+span.destination*sizeof(texels[0]),
                    texels.data()+span.source,span.count*sizeof(texels[0]));
        }
        if(ok) {
            for(GLuint i=0;i<5;++i)glBindBufferBase(shader_storage_buffer,i+2,s.buffers[i].id);
            glUseProgram(program_.id());
            if(glGetError()==GL_NO_ERROR) {
                use.index=selected; // even an errored dispatch may be in flight
                ok=dispatch_groups({GLuint(jobs.size()),1,1},limits_,
                    shader_storage_barrier_bit|command_barrier_bit);
                ok=ok&&glGetError()==GL_NO_ERROR;
            } else ok=false;
            for(GLuint i=2;i<=6;++i)glBindBufferBase(shader_storage_buffer,i,0);
            glUseProgram(GLuint(previous_program));
        }
        if(ok && bind_output) {
            glBindBufferBase(shader_storage_buffer,model_instance_binding,s.buffers[3].id);
            ok=glGetError()==GL_NO_ERROR;
        }
        if(!ok)glBindBufferBase(shader_storage_buffer,model_instance_binding,GLuint(previous_model));
        glBindBuffer(shader_storage_buffer,GLuint(generic));
        if(!ok){++failures;return false;}
        ++dispatches;jobs_submitted+=jobs.size();
        membership_upload_bytes+=uint64_t(texels.size())*sizeof(texels[0]);
        membership_reserved_bytes+=uint64_t(capacity_texels)*sizeof(texels[0]);
        membership_copy_spans+=sparse?spans->size():1U;
        for(auto const& j:jobs)candidates_submitted+=j.input[1];
        return true;
    }
};
} // namespace jkgm::modern_gl
