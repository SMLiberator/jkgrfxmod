#pragma once
// Pure, testable routing for GPU-resident 3DO surface fragments.
// A texture containing both opaque and translucent texels participates
// in *both* render passes; the fragment shader selects disjoint pixels.
#include <cmath>
#include <algorithm>
#include <cstddef>
#include <utility>
#include <unordered_map>
#include <vector>
namespace jkgm {
    enum class gpu_3do_alpha_mode : int {
        solid=0, mixed=1, masked=2, blend_only=3, dithered=4
    };
    inline gpu_3do_alpha_mode choose_gpu_3do_alpha_mode(
        bool face_translucent,bool texture_has_alpha,bool alpha_mask,
        bool special_blend,float opacity,bool alpha_dither=false)
    {
        // The material's screen-door override can turn even native JK
        // translucent faces into opaque depth-writing coverage. Never do
        // that for additive/multiply/fluid/depth-clip/emission-only effects.
        if(special_blend || !std::isfinite(opacity))
            return gpu_3do_alpha_mode::blend_only;
        if(alpha_dither) return gpu_3do_alpha_mode::dithered;
        if(face_translucent || opacity<0.999f)
            return gpu_3do_alpha_mode::blend_only;
        if(alpha_mask) return gpu_3do_alpha_mode::masked;
        if(texture_has_alpha) return gpu_3do_alpha_mode::mixed;
        return gpu_3do_alpha_mode::solid;
    }
    // A procedural saber trail is one overlapping translucent effect:
    // delayed blade, live blade, tip caps, bridge, and the final 3D fan.
    // Mixed-alpha MATs would otherwise write the blade's opaque core to
    // depth BEFORE the fan is drawn; that makes painter ordering ineffective
    // and leaves a bright blade stripe cutting through the final triangle.
    // Route every component of an ACTIVE trail through alpha blending only.
    // The scene's opaque world still owns depth and occludes the saber.
    // Ordinary (non-trailing) saber blades and cached 3DOs are unaffected.
    inline gpu_3do_alpha_mode gpu_3do_trail_alpha_mode(
        gpu_3do_alpha_mode original,bool active_saber_trail)
    {
        return active_saber_trail
            ? gpu_3do_alpha_mode::blend_only : original;
    }
    // Diagnostic mode 3 changes only ordinary scene mixed-alpha routing.
    // Preserve other modes, isolated HUD/decal passes, and capture policy.
    inline constexpr gpu_3do_alpha_mode gpu_3do_debug_alpha_mode(
        gpu_3do_alpha_mode original,int debug_mode,bool ordinary_scene)
    {
        return ordinary_scene && debug_mode==3 &&
               original==gpu_3do_alpha_mode::mixed
            ? gpu_3do_alpha_mode::blend_only : original;
    }
    // Nonzero modes name independently commutative blend operations.
    // A zero or a change of mode is a hard ordering barrier. The caller
    // must exclude effects that read/write changing destination/depth state.
    template<class Draw,class Mode>
    inline bool gpu_3do_alpha_single_commutative_run(
        std::vector<Draw> const &draws,Mode mode)
    {
        if(draws.empty())return false;
        auto const first=mode(draws.front());
        return first!=0 && std::all_of(draws.begin()+1,draws.end(),
            [&](Draw const &d){return mode(d)==first;});
    }
    // A compact anchor represents every CPU seed and every potentially
    // visible deferred instance of ONE commutative operation. Its inclusive
    // depth envelope must not intersect any incompatible envelope. The
    // caller assigns safe unanchored draws their operation and point depth,
    // independently of whether they can share instanced draw state.
    struct gpu_3do_alpha_depth_span {
        float lo,hi;
        int mode; // 0 = barrier, 1 = additive, 2 = multiply
    };
    inline bool gpu_3do_alpha_incompatible_overlap(
        gpu_3do_alpha_depth_span const &anchor,gpu_3do_alpha_depth_span const &other)
    {
        return anchor.mode!=0 && anchor.mode!=other.mode &&
            anchor.lo<=other.hi && other.lo<=anchor.hi;
    }
    inline std::vector<unsigned char> gpu_3do_alpha_safe_spans(
        std::vector<gpu_3do_alpha_depth_span> const &spans)
    {
        using interval=std::pair<float,float>;
        std::vector<interval> blockers[2];
        std::vector<unsigned char> keep(spans.size(),0U);
        for(auto const &s:spans) {
            if(!std::isfinite(s.lo) || !std::isfinite(s.hi) ||
               s.lo>s.hi || s.mode<0 || s.mode>2)return keep;
            for(int mode=1;mode<=2;++mode)
                if(s.mode!=mode)blockers[mode-1].emplace_back(s.lo,s.hi);
        }
        for(auto &list:blockers) {
            std::sort(list.begin(),list.end());
            size_t used=0U;
            for(auto const &v:list) {
                if(used && v.first<=list[used-1U].second)
                    list[used-1U].second=std::max(list[used-1U].second,v.second);
                else list[used++]=v;
            }
            list.resize(used);
        }
        for(size_t i=0;i<spans.size();++i) {
            auto const &s=spans[i];
            if(!s.mode)continue;
            auto const &list=blockers[s.mode-1];
            auto const first=std::lower_bound(list.begin(),list.end(),s.lo,
                [](interval const &v,float depth){return v.second<depth;});
            // Equal-depth ties remain barriers, regardless of source order.
            keep[i]=first==list.end() || first->first>s.hi;
        }
        return keep;
    }
    // Same comparator as the renderer's original painter sort. Partition
    // at complete (depth, source order) keys, not merely depth: equal-depth
    // members on opposite sides of an ordinary draw must not be interchanged.
    struct gpu_3do_alpha_order_key {
        float depth;
        size_t order;
        bool operator<(gpu_3do_alpha_order_key const &b) const {
            return depth==b.depth?order<b.order:depth>b.depth;
        }
    };
    // Barriers must be sorted with the comparator above. An identical key
    // is ambiguous in the old unstable sort, so retain the old fallback.
    inline bool gpu_3do_alpha_partition_index(
        std::vector<gpu_3do_alpha_order_key> const &barriers,
        gpu_3do_alpha_order_key key,size_t &index)
    {
        if(!std::isfinite(key.depth))return false;
        auto const it=std::lower_bound(barriers.begin(),barriers.end(),key);
        if(it!=barriers.end() && !(key<*it))return false;
        index=size_t(it-barriers.begin());
        return true;
    }
    // Frame-local exact depth values, in the proof's traversal order:
    // CPU seeds followed by the deferred suffix, one span per original
    // draw record. No transform approximation or cross-frame validity.
    // An incomplete proof must never expose its partially filled cache.
    struct gpu_3do_alpha_depth_cache {
        std::vector<float> values;
        std::vector<size_t> offsets;
        bool complete=false;
        void reset() {
            values.clear();offsets.clear();complete=false;
        }
        void start_span() { offsets.push_back(values.size()); }
        void append(float depth) { values.push_back(depth); }
        void finish() {
            offsets.push_back(values.size());complete=true;
        }
        float const *span(size_t index,size_t count) const {
            if(!complete || !count || offsets.empty() ||
               index>=offsets.size()-1U ||
               offsets[index+1U]-offsets[index]!=count)return nullptr;
            return values.data()+offsets[index];
        }
    };
    inline gpu_3do_alpha_depth_cache &gpu_3do_alpha_depth_cache_scratch() {
        static thread_local gpu_3do_alpha_depth_cache cache;
        return cache;
    }
    template<class Member> struct gpu_3do_alpha_partition_bucket {
        std::vector<Member> seeds,deferred;
        float first_seed_depth=0.0f,first_deferred_depth=0.0f;
    };
    // Reuse workspace outside the MSVC-limited renderer function. No
    // frame-local pointers are consumed after the ordinary alpha pass.
    template<class Member> inline auto &gpu_3do_alpha_partition_scratch() {
        static thread_local std::vector<gpu_3do_alpha_partition_bucket<Member>> buckets;
        return buckets;
    }
    template<class Member> inline auto &gpu_3do_alpha_partition_lists() {
        static thread_local std::vector<std::vector<Member>> lists;
        return lists;
    }
    struct gpu_3do_alpha_run_stats {
        size_t runs=0,ranges=0,buckets=0;
    };
    // Group consecutive same-mode runs in the established painter order.
    // Decorate once per range: avoid state extraction per comparison.
    template<class Draw,class Mode,class Key>
    inline gpu_3do_alpha_run_stats gpu_3do_alpha_reorder_runs(
        std::vector<Draw> &draws,Mode mode,Key key,
        std::vector<std::pair<decltype(key(std::declval<Draw const &>())),Draw>> &scratch)
    {
        gpu_3do_alpha_run_stats stats;
        for(size_t start=0;start<draws.size();) {
            auto const operation=mode(draws[start]);
            if(operation==0){++start;continue;}
            size_t end=start+1;
            while(end<draws.size() && mode(draws[end])==operation)++end;
            if(end-start>1) {
                scratch.clear();
                scratch.reserve(end-start);
                for(size_t i=start;i<end;++i)
                    scratch.emplace_back(key(draws[i]),draws[i]);
                std::sort(scratch.begin(),scratch.end(),
                    [](auto const &a,auto const &b){return a.first<b.first;});
                for(size_t i=start;i<end;++i)
                    draws[i]=std::move(scratch[i-start].second);
                ++stats.runs;
                stats.ranges+=end-start;
            }
            start=end;
        }
        scratch.clear();
        return stats;
    }
    // Keep persistent scratch outside the very large renderer function:
    // MSVC limits block-scope static objects with nontrivial lifetimes.
    template<class Draw,class Mode,class Key>
    inline gpu_3do_alpha_run_stats gpu_3do_alpha_reorder_runs(
        std::vector<Draw> &draws,Mode mode,Key key)
    {
        using key_type=decltype(key(std::declval<Draw const &>()));
        static thread_local std::vector<std::pair<key_type,Draw>> scratch;
        return gpu_3do_alpha_reorder_runs(draws,mode,key,scratch);
    }
    // Direct collection, with first-seen bucket order and original member
    // order. No comparison sort; exact key equality handles hash collisions.
    // Reuse all vector storage. The hash table allocates only per distinct
    // state bucket, not per draw range. Never cross a blend-mode barrier.
    template<class Draw,class Mode,class Key,class Hash>
    inline gpu_3do_alpha_run_stats gpu_3do_alpha_bucket_runs(
        std::vector<Draw> &draws,Mode mode,Key key,Hash hash)
    {
        using key_type=decltype(key(std::declval<Draw const &>()));
        struct bucket { size_t first,last; };
        struct workspace {
            std::unordered_map<key_type,size_t,Hash> lookup;
            std::vector<bucket> buckets;
            std::vector<size_t> next;
            std::vector<Draw> ordered;
            explicit workspace(Hash h):lookup(0,h){}
        };
        // Keep nontrivial static storage outside the MSVC-limited renderer.
        static thread_local workspace scratch(hash);
        gpu_3do_alpha_run_stats stats;
        for(size_t start=0;start<draws.size();) {
            auto const operation=mode(draws[start]);
            if(operation==0){++start;continue;}
            size_t end=start+1;
            while(end<draws.size() && mode(draws[end])==operation)++end;
            size_t const count=end-start;
            if(count>1) {
                scratch.lookup.clear();
                scratch.buckets.clear();
                scratch.next.assign(count,count);
                for(size_t i=0;i<count;++i) {
                    auto const found=scratch.lookup.try_emplace(
                        key(draws[start+i]),scratch.buckets.size());
                    if(found.second) {
                        scratch.buckets.push_back({i,i});
                    } else {
                        auto &b=scratch.buckets[found.first->second];
                        scratch.next[b.last]=i;
                        b.last=i;
                    }
                }
                if(scratch.buckets.size()>1) {
                    scratch.ordered.clear();
                    scratch.ordered.reserve(count);
                    for(auto const &b:scratch.buckets)
                        for(size_t i=b.first;i!=count;i=scratch.next[i])
                            scratch.ordered.push_back(std::move(draws[start+i]));
                    for(size_t i=0;i<count;++i)
                        draws[start+i]=std::move(scratch.ordered[i]);
                    scratch.ordered.clear();
                }
                ++stats.runs;
                stats.ranges+=count;
                stats.buckets+=scratch.buckets.size();
            }
            start=end;
        }
        // No borrowed frame-local geometry/material key survives the pass.
        scratch.lookup.clear();
        return stats;
    }
    // Plan contiguous compatible instance runs without removing/reordering draws.
    template<class Draw,class Eligible,class Compatible,class Emit>
    inline size_t gpu_3do_alpha_plan_buffered_runs(
        std::vector<Draw> const &draws,Eligible eligible,Compatible compatible,
        Emit emit,size_t max_count)
    {
        size_t texels=0;
        if(max_count<2)return 0;
        for(size_t start=0;start<draws.size();) {
            size_t end=start+1;
            if(eligible(draws[start]))
                while(end<draws.size() && end-start<max_count &&
                      compatible(draws[start],draws[end]))++end;
            size_t const count=end-start;
            if(count>1) {
                emit(start,count);
                texels+=(count+3U)/4U;
            }
            start=end;
        }
        return texels;
    }
    // Emissive-only material coverage is independent of albedo alpha:
    // emission must blend additively even when the base is fully invisible.
    // This works with or without a texture image.
    inline bool gpu_3do_emissive_only(float alpha,float r,float g,float b)
    {
        return std::isfinite(alpha) && alpha<=0.001f &&
               (r>0.0f || g>0.0f || b>0.0f);
    }
    inline bool gpu_3do_draws_in_pass(gpu_3do_alpha_mode mode, bool transparent)
    {
        return transparent
            ? mode==gpu_3do_alpha_mode::mixed ||
              mode==gpu_3do_alpha_mode::blend_only
            : mode!=gpu_3do_alpha_mode::blend_only;
    }
    // 4x4 screen-door order, shared with all three fragment shaders. Use
    // a spatially stable threshold; no temporal noise or depth-independent
    // transparent blending. Opaque SSAO/depth are preserved on kept pixels.
    inline float gpu_3do_dither_threshold(unsigned x,unsigned y)
    {
        x&=3U; y&=3U;
        // Equivalent to the 4x4 Bayer matrix, but avoids a lookup
        // table and dynamic indexing in every fragment shader.
        unsigned const lo=(((x^y)&1U)<<1U)|(y&1U);
        unsigned const hi=((((x>>1U)^(y>>1U))&1U)<<1U)|((y>>1U)&1U);
        return (float(lo*4U+hi)+0.5f)/16.0f;
    }
    // Mirrors the discard branches in gpu_3do_preview.frag.
    // Source alpha already includes the material and face alpha multipliers.
    inline bool gpu_3do_fragment_visible(gpu_3do_alpha_mode mode,
                                         bool transparent,float alpha,float cutoff,
                                         unsigned pixel_x=0,unsigned pixel_y=0)
    {
        if(!gpu_3do_draws_in_pass(mode,transparent)) return false;
        if(transparent)
            return alpha>0.001f &&
                   (mode!=gpu_3do_alpha_mode::mixed || alpha<0.999f);
        if(mode==gpu_3do_alpha_mode::dithered)
            return alpha>gpu_3do_dither_threshold(pixel_x,pixel_y);
        return mode==gpu_3do_alpha_mode::masked
            ? alpha>=cutoff
            : mode!=gpu_3do_alpha_mode::mixed || alpha>=0.999f;
    }
}
