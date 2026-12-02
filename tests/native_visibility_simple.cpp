#include "renderer/native_visibility_simple.hpp"
#include <cassert>
#include <limits>
using namespace jkgm::native_visibility_simple;
int main() {
    queue q;
    constexpr uintptr_t base=0x100000;
    assert(!q.reset(base,capacity+1));
    assert(q.reset(base,3));
    assert(!q.contains(base) && !q.contains(base+1));
    assert(q.push(base,0)==enqueue_result::added);
    assert(q.push(base+sector_stride,1)==enqueue_result::added);
    assert(q.contains(base) && q.contains(base+sector_stride));
    assert(!q.contains(base+1) && !q.contains(base+3*sector_stride));
    assert(q.push(base+sector_stride,2)==enqueue_result::duplicate);
    assert(q.push(base+1,0)==enqueue_result::invalid);
    assert(q.push(base+3*sector_stride,0)==enqueue_result::invalid);
    work w{};
    assert(q.pop(w) && w.sector==base);
    assert(q.contains(base));
    assert(q.push(base,0)==enqueue_result::duplicate);
    assert(q.pop(w) && w.sector==base+sector_stride && w.distance==1);
    assert(!q.pop(w));
    assert(q.reset(base,3) && q.push(base,0)==enqueue_result::added);
    assert(!q.contains(base+sector_stride));
    jkgm::native_visibility_aperture::aperture a{1,0.01f,100.0f,1,-1,-1,1,1,-1,0,false};
    auto check=[&](point lo,point hi,test_result expected) {
        bounds b; assert(b.add(lo)&&b.add(hi)); assert(test(b,a)==expected);
        assert(test_prevalidated(b,a)==expected);
    };
    check({-1,2,-1},{1,3,1},test_result::accept);
    check({5,2,-1},{6,3,1},test_result::reject);
    check({-6,2,-1},{-5,3,1},test_result::reject);
    check({-1,2,5},{1,3,6},test_result::reject);
    check({-1,2,-6},{1,3,-5},test_result::reject);
    check({-1,101,-1},{1,102,1},test_result::reject);
    check({5,0,-1},{6,3,1},test_result::native);
    check({-1,2,-1},{4,3,1},test_result::accept);
    bounds b; assert(!b.add({std::numeric_limits<float>::infinity(),1,1}));
    assert(test_prevalidated(b,a)==test_result::native);
    assert(b.add({0,2,0}));
    auto poly=[&](std::array<point,3> const& p) {
        return polygon_outcodes(uint32_t(p.size()),[&](uint32_t i){return p[i];},a);
    };
    assert(poly({{{-1,2,0},{1,2,0},{0,2,1}}})==test_result::accept);
    assert(poly({{{3,2,0},{4,2,0},{3,2,1}}})==test_result::reject);
    assert(poly({{{-1,2,0},{3,2,0},{0,2,1}}})==test_result::native);
    assert(poly({{{-1,0,0},{1,2,0},{0,2,1}}})==test_result::native);
    assert(poly({{{-1,101,0},{1,101,0},{0,101,1}}})==test_result::native);
    assert(poly({{{2,2,0},{1,2,0},{0,2,1}}})==test_result::native);
    // Different outside planes are not a proof of rejection.
    assert(poly({{{-3,2,0},{3,2,0},{0,2,3}}})==test_result::native);
    world_bounds_cache cache;
    assert(cache.initialize());
    std::array<point,3> world{{{-1,2,0},{1,2,0},{0,2,1}}};
    bounds wb{}; bool hit=false;
    auto get=[&](){return cache.get(0x1000,3,[&](uint32_t i,point& p){p=world[i];return true;},wb,hit);};
    world_to_camera transform{{1,0,0,0,1,0,0,0,1,0,0,0}};
    assert(transform.valid() && get() && !hit);
    assert(transform.classify(wb,a)==test_result::accept);
    assert(get() && hit);
    transform.m[9]=5;
    assert(transform.classify(wb,a)==test_result::reject);
    transform.m[9]=1;
    assert(transform.classify(wb,a)==test_result::native);
    transform.m[9]=0; transform.m[10]=-2;
    assert(transform.classify(wb,a)==test_result::native);
    transform.m[10]=0;
    world[0].x=8;
    assert(get() && !hit && wb.hi.x==8);
    assert(transform.classify(wb,a)==test_result::native);
    world[0].x=std::numeric_limits<float>::infinity();
    assert(!get());
    auto invalid=a; invalid.near_plane=0;
    assert(test(b,invalid)==test_result::native);
}
