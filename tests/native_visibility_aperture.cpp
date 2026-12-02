#include "renderer/native_visibility_aperture.hpp"
#include <cassert>
#include <limits>
using namespace jkgm::native_visibility_aperture;
int main() {
    aperture wide{1,0.01f,100.0f,1.0f,-1.0f,-1.0f,1.0f,1.1f,-1.1f,2.0f,true};
    auto narrow=wide;
    narrow.left=-0.5f; narrow.right=0.5f;
    narrow.near_left=-0.6f; narrow.distance=3;
    assert(valid(wide) && valid(narrow));
    assert(contains(wide,narrow) && !contains(narrow,wide));
    auto near=wide; near.near_plane=0.02f;
    assert(!contains(wide,near));
    auto short_path=narrow; short_path.distance=1;
    assert(!contains(wide,short_path));
    auto different=wide; different.distance_limited=false;
    assert(!contains(wide,different));
    auto different_distance=different; different_distance.distance=100;
    assert(exact(different,different_distance));
    auto invalid=wide; invalid.top=std::numeric_limits<float>::quiet_NaN();
    assert(!valid(invalid));
    completed_cache cache;
    assert(cache.reset());
    auto *s=cache.lookup(1234);
    assert(s && cache.find(s,wide)==match::none);
    assert(!cache.complete(s,wide));
    assert(cache.find(s,wide)==match::exact);
    assert(cache.find(s,narrow)==match::contained);
    assert(!cache.complete(s,narrow));
    assert(cache.find(s,narrow)==match::exact);
    assert(cache.find(cache.lookup(1235),wide)==match::none);
    assert(cache.find(s,invalid)==match::unavailable);
    assert(!cache.complete(s,invalid));
    for(int i=0;i<6;++i) {
        auto a=wide; a.right=2.0f+i;
        assert(!cache.complete(s,a));
    }
    auto a=wide; a.right=10;
    assert(cache.complete(s,a));
    assert(cache.find(s,a)==match::exact);
    assert(cache.reset());
    assert(cache.find(cache.lookup(1234),wide)==match::none);
}
