#include "renderer/native_visibility_clip_memo.hpp"
#include <cassert>
using namespace jkgm::native_visibility_clip_memo;
int main() {
    cache c;
    key k{}; k.indices=0x1234; k.count=4; k.control=0x37f;
    k.planes[1]=0x3f800000; k.vertices[0]=0x40000000;
    result r{}; r.count=3; r.status=0x41; r.vertices[0]=0x3f000000;
    assert(c.reset()); assert(!c.find(k));
    c.store(k,r); assert(c.find(k) && equal(*c.find(k),r));
    auto changed=k; changed.vertices[0]^=1; assert(!c.find(changed));
    changed=k; changed.planes[4]^=1; assert(!c.find(changed));
    changed=k; changed.control^=0x400; assert(!c.find(changed));
    changed=k; changed.indices+=4; assert(!c.find(changed));
    changed=k; changed.count=5; assert(!c.find(changed));
    changed=k; changed.count=max_input+1; c.store(changed,r); assert(!c.find(changed));
    auto invalid=r; invalid.count=max_output+1; c.store(k,invalid);
    assert(equal(*c.find(k),r));
    auto other=r; other.status^=1; assert(!equal(r,other));
    other=r; other.vertices[1]^=1; assert(!equal(r,other));
    result rejected{}; rejected.status=0x10; c.store(k,rejected);
    assert(c.find(k) && equal(*c.find(k),rejected));
    assert(c.reset()); assert(!c.find(k));
}
