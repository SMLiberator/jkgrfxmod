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
    cog_sector_point lo{0,0,0},hi{1,1,1};
    assert(cog_sector_box_reject({-0.1f,0.2f,0.5f},lo,hi));
    assert(cog_sector_box_reject({0.2f,1.2f,0.5f},lo,hi));
    assert(!cog_sector_box_reject({0.2f,0.2f,0.5f},lo,hi));
    assert(!cog_sector_box_reject({-0.000001f,0.2f,0.5f},lo,hi));
    assert(!cog_sector_box_reject({1.000001f,0.2f,0.5f},lo,hi));
    // Inside box is not an acceptance: sloped face still rejects.
    assert(!cog_sector_box_reject({0.8f,0.8f,0.5f},lo,hi));
    assert(!test({0.8f,0.8f,0.5f}));
    assert(!cog_sector_box_reject({2,2,2},hi,lo));
    assert(!cog_sector_box_reject({2,2,2},lo,lo));
    auto nan=std::numeric_limits<float>::quiet_NaN();
    assert(!cog_sector_box_reject({2,2,2},lo,{1,1,nan}));
    assert(!cog_sector_box_reject({nan,2,2},lo,hi));
    cog_sector_box_audit audit;
    audit.reset(1,2,3);
    assert(audit.replay(true));
    for(int i=2;i<128;++i)assert(!audit.replay(true));
    assert(audit.replay(true) && audit.checks==2);
    audit.mismatch();
    audit.reset(1,2,3);
    assert(audit.disabled && audit.mismatches==1);
    audit.reset(4,2,3);
    assert(!audit.disabled && audit.rejects==0 && audit.checks==0);
    assert(!audit.replay(false));
    planes[0].normal={0,0,0};
    assert(!test({0.2f,0.2f,0.5f}));
}
