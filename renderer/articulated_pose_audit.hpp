#pragma once
// Diagnostic policy only. No native evaluator is skipped by this state.
#include <cstdint>
namespace jkgm {
enum class pose_audit_outcome { waiting, armed, matched, mismatch };
struct pose_audit_state {
    bool initialized=false,anchored=false;
    uint64_t pose_revision=0,layout_revision=0,activity_signature=0,last_change_ms=0;
    pose_audit_outcome observe(uint64_t now,uint64_t pose_rev,uint64_t layout_rev,
        uint64_t activity,bool known,bool busy,bool contiguous,bool same_mask,
        double previous_delta,double anchor_delta,bool model_settled,
        uint64_t timeout=3000,double tolerance=1e-4) {
        bool const activity_changed=!initialized || activity!=activity_signature;
        bool const model_changed=!initialized || pose_rev!=pose_revision ||
            layout_rev!=layout_revision;
        bool const eligible=known && !busy && contiguous && same_mask &&
            !activity_changed && !model_changed && model_settled;
        bool const predict=anchored && eligible;
        pose_revision=pose_rev;layout_revision=layout_rev;activity_signature=activity;
        initialized=true;
        if(predict && anchor_delta>tolerance) {
            anchored=false;last_change_ms=now;
            return pose_audit_outcome::mismatch;
        }
        if(!known || busy || !contiguous || !same_mask ||
            activity_changed || previous_delta>tolerance || now<last_change_ms) {
            last_change_ms=now;anchored=false;
        }
        if(!eligible)anchored=false;
        if(predict && anchored)return pose_audit_outcome::matched;
        if(eligible && now-last_change_ms>=timeout) {
            anchored=true;return pose_audit_outcome::armed;
        }
        return pose_audit_outcome::waiting;
    }
};
// FNV-1a over native 32-bit words. Diagnostic fingerprint; collisions
// and unverified native writers are reasons not to enable reuse yet.
inline uint64_t pose_audit_hash_word(uint64_t h,uint32_t word) {
    for(unsigned i=0;i<4;++i) {
        h^=(word>>(i*8U))&0xffU;h*=1099511628211ULL;
    }
    return h;
}
}
