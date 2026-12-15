#include "renderer/gpu_3do_alpha.hpp"
#include <cassert>
#include <initializer_list>
#include <limits>
using namespace jkgm;
int main() {
    // Test the same grouping helpers used by the renderer.
    {
        struct item { int mode,key,id; };
        auto mode=[](item const &d){return d.mode;};
        auto key=[](item const &d){return std::make_pair(d.key,d.id);};
        std::vector<std::pair<std::pair<int,int>,item>> scratch;
        std::vector<item> mixed{
            {2,2,0},{2,1,1},{0,0,2},{2,2,3},{2,1,4},
            {1,2,5},{1,1,6},{0,0,7},{2,1,8}};
        assert(!gpu_3do_alpha_single_commutative_run(mixed,mode));
        auto stats=gpu_3do_alpha_reorder_runs(mixed,mode,key,scratch);
        assert(stats.runs==3 && stats.ranges==6);
        int expected[]={1,0,2,4,3,6,5,7,8};
        for(size_t i=0;i<mixed.size();++i)assert(mixed[i].id==expected[i]);
        std::vector<item> homogeneous{{2,2,0},{2,1,1},{2,2,2}};
        assert(gpu_3do_alpha_single_commutative_run(homogeneous,mode));
        stats=gpu_3do_alpha_reorder_runs(homogeneous,mode,key);
        assert(stats.runs==1 && stats.ranges==3);
        assert(homogeneous[0].id==1 && homogeneous[1].id==0 && homogeneous[2].id==2);
        std::vector<item> normal{{0,2,0},{0,1,1}};
        assert(!gpu_3do_alpha_single_commutative_run(normal,mode));
        stats=gpu_3do_alpha_reorder_runs(normal,mode,key,scratch);
        assert(stats.runs==0 && normal[0].id==0 && normal[1].id==1);
        std::vector<item> empty;
        assert(!gpu_3do_alpha_single_commutative_run(empty,mode));
        assert(gpu_3do_alpha_reorder_runs(empty,mode,key).runs==0);
        // Force hash collisions: only exact equal keys may share a bucket.
        auto bucket_key=[](item const &d){return d.key;};
        auto collide=[](int){return size_t(0);};
        std::vector<item> buckets{
            {2,2,0},{2,1,1},{2,2,2},{0,0,3},
            {2,1,4},{2,2,5},{2,1,6},{1,2,7},{1,1,8},{1,2,9}};
        stats=gpu_3do_alpha_bucket_runs(buckets,mode,bucket_key,collide);
        assert(stats.runs==3 && stats.ranges==9 && stats.buckets==6);
        int bucket_expected[]={0,2,1,3,4,6,5,7,9,8};
        for(size_t i=0;i<buckets.size();++i)assert(buckets[i].id==bucket_expected[i]);
        // Repeat using the same retained workspace, including empty runs.
        stats=gpu_3do_alpha_bucket_runs(buckets,mode,bucket_key,collide);
        for(size_t i=0;i<buckets.size();++i)assert(buckets[i].id==bucket_expected[i]);
        std::vector<item> one_bucket{{2,1,0},{2,1,1},{2,1,2}};
        stats=gpu_3do_alpha_bucket_runs(one_bucket,mode,bucket_key,collide);
        assert(stats.buckets==1 && stats.ranges==3 && one_bucket[2].id==2);
        assert(gpu_3do_alpha_bucket_runs(empty,mode,bucket_key,collide).runs==0);
        assert(gpu_3do_alpha_bucket_runs(normal,mode,bucket_key,collide).runs==0);
        std::vector<item> buffer_input{{2,1,0},{2,1,1},{2,1,2},{0,1,3},
            {2,1,4},{2,1,5},{1,1,6},{1,1,7},{1,2,8}};
        auto eligible=[](item const &d){return d.mode!=0;};
        auto compatible=[](item const &a,item const &b){
            return a.mode==b.mode && a.key==b.key;
        };
        std::vector<std::pair<size_t,size_t>> plan;
        auto emit=[&](size_t start,size_t count){plan.emplace_back(start,count);};
        auto texels=gpu_3do_alpha_plan_buffered_runs(buffer_input,eligible,compatible,emit,100);
        assert(texels==3 && plan.size()==3);
        assert(plan[0]==std::make_pair(size_t(0),size_t(3)));
        assert(plan[1]==std::make_pair(size_t(4),size_t(2)));
        assert(plan[2]==std::make_pair(size_t(6),size_t(2)));
        plan.clear();
        texels=gpu_3do_alpha_plan_buffered_runs(buffer_input,eligible,compatible,emit,2);
        assert(texels==3 && plan[0].second==2);
        assert(gpu_3do_alpha_plan_buffered_runs(empty,eligible,compatible,emit,100)==0);
        std::vector<item> large(1600,{2,1,0});
        plan.clear();
        texels=gpu_3do_alpha_plan_buffered_runs(large,eligible,compatible,emit,2000);
        assert(texels==400 && plan.size()==1 && plan[0].second==1600);
        auto compact_mode=[](item const &d){return d.key!=0?d.mode:0;};
        std::vector<item> compact{{2,1,0},{2,2,1}};
        assert(gpu_3do_alpha_single_commutative_run(compact,compact_mode));
        compact.push_back({2,0,2});
        assert(!gpu_3do_alpha_single_commutative_run(compact,compact_mode));
        // A lit multiply draw is still in the same blend-order run; its
        // non-instanceable state remains rejected by the buffered planner.
        assert(gpu_3do_alpha_single_commutative_run(compact,mode));
        plan.clear();
        gpu_3do_alpha_plan_buffered_runs(compact,
            [](item const &v){return v.key!=0 && v.mode!=0;},
            [](item const &a,item const &b){return a.mode==b.mode && b.key!=0;},
            emit,100);
        assert(plan.size()==1 && plan[0]==std::make_pair(size_t(0),size_t(2)));
        compact.back()={1,1,2};
        assert(!gpu_3do_alpha_single_commutative_run(compact,compact_mode));
        compact.back()={0,1,2};
        assert(!gpu_3do_alpha_single_commutative_run(compact,compact_mode));
    }
    {
        // A distant barrier must not expand an otherwise safe compact list.
        // Equal depths, crossing intervals, and mixed operations do not commute.
        using span=gpu_3do_alpha_depth_span;
        auto check=[](std::initializer_list<span> input,
                      std::initializer_list<unsigned char> expected) {
            assert(gpu_3do_alpha_safe_spans(std::vector<span>(input))==
                   std::vector<unsigned char>(expected));
        };
        check({{2,5,2},{3,6,2},{10,10,0}},{1,1,0});
        // Lit/unanchored multiply ranges have point spans of mode 2.
        // A normal sprite closer than every shadow cannot break the batches.
        check({{2,5,2},{3,6,2},{4,4,2},{1,1,0}},{1,1,1,0});
        check({{2,5,2},{3,6,2},{4,4,2},{4,4,0}},{0,0,0,0});
        check({{2,5,2},{3,6,2},{4,4,1},{1,1,0}},{0,0,0,0});
        assert(!gpu_3do_alpha_incompatible_overlap({2,5,2},{4,4,2}));
        assert(!gpu_3do_alpha_incompatible_overlap({2,5,2},{1,1,0}));
        assert(gpu_3do_alpha_incompatible_overlap({2,5,2},{5,5,0}));
        assert(gpu_3do_alpha_incompatible_overlap({2,5,2},{4,4,1}));
        check({{2,5,2},{3,6,2},{5,5,0}},{0,0,0});
        check({{2,4,2},{6,8,2},{5,5,0}},{1,1,0});
        check({{2,4,2},{3,5,1},{7,8,2}},{0,0,1});
        check({{2,4,2},{4,5,1}},{0,0});
        check({{2,4,2},{5,6,1},{8,9,2}},{1,1,1});
        check({{2,4,2},{5,6,1},{8,9,1},{7,7,2}},{1,1,1,1});
        check({{2,4,2},{3,5,2},{4,4,0},{9,10,1}},{0,0,0,1});
        check({{2,4,2},{5,6,0},{std::numeric_limits<float>::infinity(),9,1}},{0,0,0});
        check({{2,4,2},{5,6,3}},{0,0});
        check({{2,4,2},{7,6,1}},{0,0});
        check({},{});
    }
    {
        // Full painter-order keys, including equal depth ties. Members on
        // either side of an incompatible draw must land in separate runs.
        using key=gpu_3do_alpha_order_key;
        std::vector<key> barriers{{2.f,5U},{7.f,8U},{2.f,2U}};
        std::sort(barriers.begin(),barriers.end());
        size_t n=99U;
        auto check=[&](key k,size_t expected) {
            assert(gpu_3do_alpha_partition_index(barriers,k,n) && n==expected);
        };
        check({9.f,0U},0U);check({7.f,7U},0U);
        check({7.f,9U},1U);check({2.f,1U},1U);
        check({2.f,3U},2U);check({2.f,6U},3U);
        check({1.f,0U},3U);
        assert(!gpu_3do_alpha_partition_index(barriers,{2.f,5U},n));
        assert(!gpu_3do_alpha_partition_index(barriers,
            {std::numeric_limits<float>::quiet_NaN(),0U},n));
        barriers.clear();
        check({2.f,5U},0U);
        // Compare partitioned order to exact painter sort at all boundaries
        // (order inside a commutative partition is intentionally arbitrary).
        barriers={{8.f,1U},{5.f,3U},{5.f,9U},{1.f,5U}};
        std::vector<key> members{{5.f,10U},{10.f,0U},{5.f,4U},{3.f,0U},
            {5.f,2U},{1.f,1U},{0.f,0U},{8.f,2U}};
        std::vector<size_t> labels;
        std::sort(members.begin(),members.end());
        for(auto k:members) {
            assert(gpu_3do_alpha_partition_index(barriers,k,n));
            labels.push_back(n);
        }
        assert(std::is_sorted(labels.begin(),labels.end()));
        assert(labels==std::vector<size_t>({0,1,1,2,3,3,3,4}));
    }
    {
        // Proof visits seeds, then deferred members; ordinary point draws
        // occupy an empty span. Reuse is exact and frame-local.
        gpu_3do_alpha_depth_cache cache;
        cache.reset();
        cache.start_span();cache.append(7.0f);cache.append(-0.0f);
        cache.append(2.0f); // deferred suffix
        cache.start_span(); // ordinary barrier
        cache.start_span();cache.append(-4.0f);cache.append(2.0f);
        assert(!cache.span(0,3)); // incomplete/aborted proof
        cache.finish();
        auto a=cache.span(0,3);
        assert(a && a[0]==7.0f && std::signbit(a[1]) && a[2]==2.0f);
        assert(!cache.span(0,2) && !cache.span(1,0) && !cache.span(1,1));
        auto b=cache.span(2,2);
        assert(b && b[0]==-4.0f && b[1]==2.0f);
        assert(!cache.span(3,1) && !cache.span(size_t(-1),1));
        std::vector<gpu_3do_alpha_order_key> barriers{{2.f,5U}};
        size_t before=99U,after=99U;
        assert(gpu_3do_alpha_partition_index(barriers,{a[2],4U},before));
        assert(gpu_3do_alpha_partition_index(barriers,{b[1],6U},after));
        assert(before==0U && after==1U);
        cache.reset();
        assert(!cache.span(0,3));
        cache.start_span();cache.append(9.f);cache.finish();
        assert(cache.span(0,1) && cache.span(0,1)[0]==9.f);
        assert(!cache.span(0,3) && !cache.span(2,2));
    }
    auto solid=choose_gpu_3do_alpha_mode(false,false,false,false,1.f);
    auto mixed=choose_gpu_3do_alpha_mode(false,true,false,false,1.f);
    auto masked=choose_gpu_3do_alpha_mode(false,true,true,false,1.f);
    auto forced=choose_gpu_3do_alpha_mode(true,true,false,false,1.f);
    auto special=choose_gpu_3do_alpha_mode(false,true,false,true,1.f);
    auto faded=choose_gpu_3do_alpha_mode(false,false,false,false,0.5f);
    assert(solid==gpu_3do_alpha_mode::solid);
    assert(mixed==gpu_3do_alpha_mode::mixed);
    assert(masked==gpu_3do_alpha_mode::masked);
    assert(forced==gpu_3do_alpha_mode::blend_only);
    assert(special==gpu_3do_alpha_mode::blend_only);
    assert(faded==gpu_3do_alpha_mode::blend_only);
    // The blade's bright opaque core and the translucent joining fan
    // MUST share a single alpha-only pass during a swing. Otherwise core
    // pixels write opaque depth before the triangle can be composited.
    for(auto original : {solid,mixed,masked,forced,special,faded}) {
        auto const during_swing=gpu_3do_trail_alpha_mode(original,true);
        assert(during_swing==gpu_3do_alpha_mode::blend_only);
        assert(!gpu_3do_draws_in_pass(during_swing,false));
        assert(gpu_3do_draws_in_pass(during_swing,true));
        assert(gpu_3do_fragment_visible(during_swing,true,1.f,0.5f));
        assert(gpu_3do_trail_alpha_mode(original,false)==original);
    }
    assert(gpu_3do_trail_alpha_mode(mixed,true)==
           gpu_3do_alpha_mode::blend_only);
    assert(gpu_3do_trail_alpha_mode(mixed,false)==
           gpu_3do_alpha_mode::mixed);
    auto dither=choose_gpu_3do_alpha_mode(false,true,false,false,0.45f,true);
    auto native_face_dither=choose_gpu_3do_alpha_mode(true,false,false,false,1.f,true);
    auto special_dither=choose_gpu_3do_alpha_mode(true,true,false,true,1.f,true);
    assert(dither==gpu_3do_alpha_mode::dithered);
    assert(native_face_dither==gpu_3do_alpha_mode::dithered);
    assert(special_dither==gpu_3do_alpha_mode::blend_only);
    for(auto original : {solid,mixed,masked,forced,special,faded,dither}) {
        for(int mode=0;mode<=2;++mode)
            assert(gpu_3do_debug_alpha_mode(original,mode,true)==original);
        assert(gpu_3do_debug_alpha_mode(original,3,false)==original);
        assert(gpu_3do_debug_alpha_mode(original,3,true)==
            (original==mixed?gpu_3do_alpha_mode::blend_only:original));
    }
    auto const debug_blend=gpu_3do_debug_alpha_mode(mixed,3,true);
    assert(!gpu_3do_draws_in_pass(debug_blend,false));
    assert(gpu_3do_draws_in_pass(debug_blend,true));
    for(float alpha : {0.3f,0.998f,0.999f,1.f}) {
        assert(!gpu_3do_fragment_visible(debug_blend,false,alpha,0.5f));
        assert(gpu_3do_fragment_visible(debug_blend,true,alpha,0.5f));
    }
    assert(!gpu_3do_fragment_visible(debug_blend,true,0.f,0.5f));
    assert(gpu_3do_draws_in_pass(dither,false));
    assert(!gpu_3do_draws_in_pass(dither,true));
    for(unsigned y=0;y<4;y++) for(unsigned x=0;x<4;x++) {
        assert(!gpu_3do_fragment_visible(dither,true,1.f,0.5f,x,y));
        assert(!gpu_3do_fragment_visible(dither,false,0.f,0.5f,x,y));
        assert(gpu_3do_fragment_visible(dither,false,1.f,0.5f,x,y));
    }
    const int bayer[16]={0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5};
    for(unsigned y=0;y<4;y++) for(unsigned x=0;x<4;x++)
        assert(gpu_3do_dither_threshold(x,y)==
               (float(bayer[x+4*y])+0.5f)/16.0f);
    int half_covered=0;
    for(unsigned y=0;y<4;y++) for(unsigned x=0;x<4;x++)
        half_covered+=gpu_3do_fragment_visible(dither,false,0.5f,0.5f,x,y)?1:0;
    assert(half_covered==8);
    for(float alpha : {0.f,0.3f,0.998f,0.999f,1.f}) {
        bool o=gpu_3do_fragment_visible(mixed,false,alpha,0.5f);
        bool t=gpu_3do_fragment_visible(mixed,true,alpha,0.5f);
        assert(!(o && t)); // no double blending/SSAO
        if(alpha>0.001f) assert(o || t);
        else assert(!o && !t);
    }
    assert(gpu_3do_fragment_visible(masked,false,0.6f,0.5f));
    assert(!gpu_3do_fragment_visible(masked,false,0.4f,0.5f));
    assert(!gpu_3do_fragment_visible(masked,true,0.6f,0.5f));
    // Transparent base must not suppress independent emission, even when
    // the material still has a texture image.
    assert(gpu_3do_emissive_only(0.f,1.f,0.f,0.f));
    assert(gpu_3do_emissive_only(0.f,0.f,0.f,1.f));
    assert(!gpu_3do_emissive_only(0.f,0.f,0.f,0.f));
    assert(!gpu_3do_emissive_only(0.5f,1.f,0.f,0.f));
    assert(!gpu_3do_emissive_only(1.f,1.f,0.f,0.f));
    assert(!gpu_3do_fragment_visible(forced,false,1.f,0.5f));
    assert(gpu_3do_fragment_visible(forced,true,1.f,0.5f));
    return 0;
}
