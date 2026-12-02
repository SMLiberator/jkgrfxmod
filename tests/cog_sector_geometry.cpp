#include "renderer/cog_sector_queries.hpp"
#include <cassert>
#include <limits>
using namespace jkgm;
int main() {
    // Unit cube truncated by x+y<=1. A point can be inside its outer
    // AABB yet beyond the sloped portal plane; test that plane regardless
    // of collision flags.
    std::array<cog_sector_plane,7> planes{{
        {{0,0,0},{1,0,0}}, {{1,0,0},{-1,0,0}},
        {{0,0,0},{0,1,0}}, {{0,1,0},{0,-1,0}},
        {{0,0,0},{0,0,1}}, {{0,0,1},{0,0,-1}},
        {{1,0,0},{-1,-1,0}}
    }};
    auto test=[&](cog_sector_point p) {
        return cog_sector_contains_point(p,int(planes.size()),
            [&](int i,cog_sector_plane& plane){plane=planes[i];return true;});
    };
    assert(test({0.2f,0.2f,0.5f}));
    assert(!test({0.8f,0.8f,0.5f}));
    assert(test({0.5f,0.5f,0.5f}));
    assert(test({0.500001f,0.5f,0.5f}));
    assert(!test({0.501f,0.5f,0.5f}));
    assert(!test({-0.1f,0.2f,0.5f}));
    assert(!test({std::numeric_limits<float>::quiet_NaN(),0,0}));
    auto bad=[](int,cog_sector_plane&){return false;};
    assert(!cog_sector_contains_point({0,0,0},1,bad));
    assert(!cog_sector_contains_point({0,0,0},0,bad));
    planes[0].normal={0,0,0};
    assert(!test({0.2f,0.2f,0.5f}));
}
