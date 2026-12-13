#pragma once
#include <array>
#include <cstdint>
#include <cstddef>
#include "gpu_3do_modelview.hpp"
namespace jkgm {
// Renderer-only guard. These are observed/validated identities, not a
// native animation stamp. A failed guard must resume the original accessor.
struct cached_draw_pose_stamp {
    uint64_t model_pose=0,layout=0,target=0,mesh=0,uncertainty=0;
    uint32_t rd=0,model=0,geoset=0,nodes=0;
    bool operator==(cached_draw_pose_stamp const &b) const {
        return model_pose==b.model_pose && layout==b.layout &&
            target==b.target && mesh==b.mesh && uncertainty==b.uncertainty &&
            rd==b.rd && model==b.model && geoset==b.geoset && nodes==b.nodes;
    }
};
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
