#pragma once
// Shared-reflection captures use an independent compute program, but retain
// the tested 32/32/48-byte candidate/plane/job ABI and 20-byte indirect
// command. Unlike the main camera, every membership is produced by compute;
// there are no CPU seeds or rank merges. Keep compaction order and the
// conservative face-plane predicate identical to the established path.
namespace jkgm::modern_gl {
inline constexpr char gpu_reflection_group_source[]=R"glsl(#version 430 core
layout(local_size_x=64) in;
struct Candidate {vec4 eye;uvec4 meta;};
struct Plane {vec4 anchor,normal;};
struct Job {uvec4 input_data,output_data,merge_data;};
struct Command {uint count,instance_count,first_index;int base_vertex;uint base_instance;};
layout(std430,binding=2) readonly buffer Candidates {Candidate candidates[];};
layout(std430,binding=3) readonly buffer Planes {Plane planes[];};
layout(std430,binding=4) readonly buffer Jobs {Job jobs[];};
// Identical bytes to the graphics shader's vec4[] instance buffer.
layout(std430,binding=5) buffer Membership {float data[];};
layout(std430,binding=6) writeonly buffer Commands {Command commands[];};
#ifdef REFLECTION_TILED_COMPACTION
shared uint lane_counts[64];
shared uint lane_offsets[64];
shared uint block_totals[8];
#else
shared uint prefix[64];
shared uint written;
#endif
bool finite3(vec3 v){return !any(isnan(v))&&!any(isinf(v));}
bool visible(Candidate c,Job j) {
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
#ifdef REFLECTION_TILED_COMPACTION
void main() {
    uint lane=gl_LocalInvocationID.x;
    uint id=gl_WorkGroupID.x;
    Job j=jobs[id];
    uint total=j.input_data.y;
    // No planes means every candidate is visible, including double-sided
    // ranges. No workgroup scan or synchronization is needed.
    if(j.input_data.w==0u) {
        for(uint i=lane;i<total;i+=64u) {
            Candidate c=candidates[j.input_data.x+i];
            data[j.output_data.x+i]=float(c.meta.x);
        }
        if(lane==0u)commands[id]=Command(j.output_data.z,total,j.output_data.w,0,j.merge_data.z);
        return;
    }
    // Each lane owns four consecutive ranks, preserving source order.
    // A tile contains 256 candidates, with eight independent 8-lane
    // scans. The first eight lanes produce block-local exclusive
    // offsets and totals; all lanes then add preceding block totals.
    // Keep the running output offset private and identical in each lane.
    uint written_local=0u;
    uint block=lane/8u;
    for(uint base=0u;base<total;base+=256u) {
        uint first=base+lane*4u;
        uint mask=0u;
        uvec4 ids=uvec4(0u);
        for(uint k=0u;k<4u;++k) {
            uint i=first+k;
            if(i<total) {
                Candidate c=candidates[j.input_data.x+i];
                if(visible(c,j)) {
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
    uint total=j.input_data.y;
    if(lane==0u)written=0u;
    barrier();
    for(uint base=0u;base<total;base+=64u) {
        uint i=base+lane;
        bool keep=false;
        Candidate c;
        if(i<total) {
            c=candidates[j.input_data.x+i];keep=visible(c,j);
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
} // namespace jkgm::modern_gl
