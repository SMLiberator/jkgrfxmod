#pragma once
#include <array>
#include <cstdint>
#include <cstddef>
#include <vector>
#include <cstring>
#include "native_3do_direct_model.hpp"
#include "gpu_3do_modelview.hpp"
namespace jkgm {
// Renderer-only guard. These are observed/validated identities, not a
// native animation stamp. A failed guard must resume the original accessor.
struct cached_draw_pose_stamp {
    // mesh/geoset are diagnostic context only, never pose validity.
    uint64_t model_pose=0,layout=0,target=0,mesh=0,uncertainty=0;
    uint32_t rd=0,model=0,geoset=0,nodes=0;
    bool operator==(cached_draw_pose_stamp const &b) const {
        return model_pose==b.model_pose && layout==b.layout &&
            target==b.target && uncertainty==b.uncertainty &&
            rd==b.rd && model==b.model && nodes==b.nodes;
    }
};
// The *rendered* animation is deliberately sampled at the configured FPS.
// A model-level COG pose edit, just like a KEY cursor/procedural rotation,
// may wait until the next sample. The *global* mesh mutation counter is not
// a Thing's pose revision: an unrelated model's mesh edit must not reset
// every actor's FPS limit. The caller separately checks the tracked targeted
// topology epoch, source identity, and per-Thing structural allocation.
inline bool fps_limited_structure_epochs_match(cached_draw_pose_stamp const &saved,
    uint32_t rd,uint32_t model,uint32_t geoset,uint32_t nodes,
    uint64_t uncertainty) {
    return saved.rd==rd && saved.model==model &&
        saved.geoset==geoset && saved.nodes==nodes &&
        saved.uncertainty==uncertainty;
}
// A fixed clock bucket can permit two adjacent samples milliseconds apart
// on opposite sides of its boundary. Enforce a minimum elapsed interval per
// Thing instead. A setting change or clock regression refreshes immediately.
// No native pose evaluation is used to enforce this cadence.
inline bool fps_limited_sample_due(uint64_t now_us,uint64_t sample_us,
    unsigned fps,unsigned sample_fps) {
    if(!fps || !sample_fps || fps!=sample_fps || now_us<sample_us)return true;
    const uint64_t period_us=(1000000ULL+fps-1U)/fps;
    return now_us-sample_us>=period_us;
}
// JKGM(5) builder 0x43f160, procedural array load 0x43f8c5,
// rotation call 0x43f909, native allocation-growth helper 0x449010.
// No active/paused tracks, no frozen builder flag. The exact current
// procedural rotations, not actor headPYR or a hash, guard cached reuse.
struct idle_draw_inputs {
    uint32_t puppet=0,owner_puppet=0,rotations=0,matrices=0,cuts=0;
    bool operator==(idle_draw_inputs const &b) const {
        return puppet==b.puppet && owner_puppet==b.owner_puppet &&
            rotations==b.rotations && matrices==b.matrices && cuts==b.cuts;
    }
};
using procedural_rotation=std::array<uint32_t,3>;
using procedural_read_buffer=std::array<procedural_rotation,1024>;
enum class idle_draw_result { ok, busy, paused, frozen, unreadable, resize };
template<class Read>
idle_draw_result read_idle_draw_inputs(Read const &read,uint32_t rd,
    uint32_t owner_puppet,uint32_t count,idle_draw_inputs &out,
    procedural_read_buffer &rotations) {
    out={};
    uint32_t header[6]{};
    if(!count || count>rotations.size() ||
       !read(uintptr_t(rd)+0x14U,header,sizeof(header)))return idle_draw_result::unreadable;
    if(header[1])return idle_draw_result::frozen;
    if(!header[0])return idle_draw_result::unreadable;
    uint32_t paused=0;
    if(!read(header[0],&paused,4))return idle_draw_result::unreadable;
    if(paused)return idle_draw_result::paused;
    for(unsigned i=0;i<4;++i) {
        uint32_t status=0;
        if(!read(uintptr_t(header[0])+8U+i*0x134U,&status,4))return idle_draw_result::unreadable;
        if(status)return idle_draw_result::busy;
    }
    // Native helper checks allocation size from the cuts block header
    // before rebuilding; if growth might be required, keep native call.
    uint32_t allocation=0;
    if(header[5]<0x10008U || !read(header[5]-8U,&allocation,4))
        return idle_draw_result::unreadable;
    allocation&=0x7fffU;
    if(allocation<8U || (allocation-8U)/4U<count)return idle_draw_result::resize;
    if(!direct_model_span(header[3],uint64_t(count)*48U) ||
       !direct_model_span(header[4],uint64_t(count)*12U) ||
       !direct_model_span(header[5],uint64_t(count)*4U) ||
       !read(header[4],rotations.data(),size_t(count)*12U))
        return idle_draw_result::unreadable;
    out={header[0],owner_puppet,header[4],header[3],header[5]};
    return idle_draw_result::ok;
}
// A dormant puppet can share the authored model's baked geometry only
// if all reachable procedural rotation components are zero, including
// non-drawable ancestors. Accept either representation of float zero.
inline bool idle_draw_authored_rotations(direct_model_plan const &plan,
    procedural_read_buffer const &rotations) {
    for(auto const &node:plan.nodes) {
        if(node.node>=plan.node_count || node.node>=rotations.size())return false;
        for(auto word:rotations[node.node])if(word&0x7fffffffU)return false;
    }
    return true;
}
// All root-reachable entries, including non-drawable ancestors and
// currently amputated subtrees, but not disconnected dummy nodes.
// Contiguous read above avoids a memory query per joint. Comparison
// is exact, with no hash collision or drift tolerance at reuse time.
inline bool procedural_inputs_match(direct_model_plan const &plan,
    procedural_read_buffer const &now,std::vector<procedural_rotation> const &saved) {
    if(saved.size()!=plan.nodes.size())return false;
    for(size_t i=0;i<plan.nodes.size();++i)
        if(plan.nodes[i].node>=plan.node_count || now[plan.nodes[i].node]!=saved[i])return false;
    return true;
}
inline uint64_t cached_pose_cut_word(uint32_t const *cuts,size_t count,size_t word) {
    uint64_t bits=0;
    for(size_t i=0;i<64U && word*64U+i<count;++i)
        if(cuts[word*64U+i])bits|=uint64_t(1)<<i;
    return bits;
}
inline bool cached_pose_world_matches(gpu_3do_matrix34 const &a,
                                      gpu_3do_matrix34 const &b,double &max_error) {
    if(!gpu_3do_matrix_finite(a) || !gpu_3do_matrix_finite(b))return false;
    bool ok=true;
    for(unsigned i=0;i<12;++i) {
        double const error=std::abs(double(a[i])-double(b[i]));
        if(error>max_error)max_error=error;
        // The stable anchor allows 1e-4 local drift; allow modest
        // float rounding when composing world placement in the audit.
        double const limit=2e-4+4.0*1.1920928955078125e-7*std::abs(double(b[i]));
        if(error>limit)ok=false;
    }
    return ok;
}
}
