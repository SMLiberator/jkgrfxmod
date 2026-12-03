// CPU-only reflected-sector portal tests. No OpenGL context or JK process.
#include "renderer/planar_reflection_portals.hpp"
#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <unordered_map>

int main() {
    using namespace jkgm;
    std::unordered_map<uintptr_t,uint8_t> memory;
    auto put=[&](uintptr_t address,uint32_t value) {
        uint8_t src[4]{};
        std::memcpy(src,&value,4);
        for(unsigned i=0;i<4;++i)memory[address+i]=src[i];
    };
    decal_native_read read=[&](uintptr_t address,void *dst,size_t n) {
        auto *out=static_cast<uint8_t*>(dst);
        for(size_t i=0;i<n;++i) {
            auto const it=memory.find(address+i);
            if(it==memory.end())return false;
            out[i]=it->second;
        }
        return true;
    };
    constexpr uintptr_t world=0x20000U;
    constexpr uintptr_t sectors=0x30000U;
    constexpr uintptr_t surfaces=0x40000U;
    constexpr uintptr_t vertices=0x50000U;
    constexpr uintptr_t link0=0x70000U;
    constexpr uintptr_t link1=0x70040U;
    put(world+0x4cU,3U);
    put(world+0x50U,uint32_t(sectors));
    // Three sectors with one owned surface each; two portal links.
    for(uint32_t i=0;i<3;++i) {
        uintptr_t const sector=sectors+uintptr_t(i)*0x98U;
        put(sector+0x24U,1U);
        put(sector+0x28U,uint32_t(surfaces+i*0x5cU));
        put(sector+0x2cU,uint32_t(i==0?link0:i==1?link1:0U));
    }
    auto link=[&](uintptr_t at,uintptr_t dest,uintptr_t surf) {
        put(at,1U);                            // visibility flag
        put(at+4U,uint32_t(dest));              // neighboring sector
        put(at+8U,uint32_t(surf));              // portal surface in owner
        put(at+12U,uint32_t(at));             // mock linked mirror
        put(at+16U,0U);                        // next
        float const adjoin_dist=0.1f;
        uint32_t distance_bits=0U;
        std::memcpy(&distance_bits,&adjoin_dist,4);
        put(at+24U,distance_bits);             // SithSurfaceAdjoin.dist
    };
    link(link0,sectors+0x98U,surfaces);
    link(link1,sectors+2U*0x98U,surfaces+0x5cU);

    decal_world_geometry geometry{};
    geometry.valid_world=true;
    geometry.world=world;
    geometry.vertex_count=24U;
    geometry.vertices_addr=vertices;
    geometry.surface_count=3U;
    geometry.surfaces_addr=surfaces;
    auto surface=[&](uint32_t index,float y,float x) {
        decal_world_surface_geometry s{};
        s.surface_index=index;
        s.material=0x10000U;
        s.normal={{0.0f,-1.0f,0.0f}};
        s.polygon={{{x-1.0f,y,-1.0f}},{{x+1.0f,y,-1.0f}},
                   {{x+1.0f,y,1.0f}},{{x-1.0f,y,1.0f}}};
        s.bounds_min={{x-1.0f,y,-1.0f}};
        s.bounds_max={{x+1.0f,y,1.0f}};
        return s;
    };
    geometry.receivers.push_back(surface(0U,5.0f,0.0f));
    geometry.receivers.push_back(surface(1U,10.0f,0.0f));
    geometry.receivers.push_back(surface(2U,15.0f,0.0f));
    world_cache_mesh mesh{};
    assert(build_world_cache_mesh(geometry,mesh));
    std::vector<uint32_t> lookup;
    assert(build_world_cache_surface_lookup(mesh,3U,lookup));
    gpu_3do_matrix34 view{};
    view[0]=1.0f;view[4]=1.0f;view[8]=1.0f;
    planar_reflection_portal_graph graph{};
    assert(graph.ensure(read,world,1U,geometry,mesh,lookup));
    std::vector<world_cache_sector_span> spans;
    std::vector<planar_reflection_portal_rect> windows;
    std::vector<uint8_t> thing_mask;
    auto result=graph.traverse(read,{0U},mesh,lookup,view,
        {{0.0f,0.0f,0.0f}},1.0f,1.0f,spans,&windows,&thing_mask);
    assert(result.valid);
    assert(!result.thing_mask_fail_open);
    assert(windows.size()==3U && thing_mask.size()==3U);
    assert(graph.thing_sector_visible(sectors,thing_mask));
    assert(graph.thing_sector_visible(sectors+0x98U,thing_mask));
    assert(graph.thing_sector_visible(0x12345U,thing_mask)); // fail open
    // Receiver 0 is an adjoin: both sides are conservatively seeded.
    assert(result.seed_sectors==2U);
    assert(result.visible_sectors==3U);
    assert(result.surfaces_reachable==3U);
    assert(spans.size()==3U);
    for(int mode=1;mode<=2;++mode) {
        auto fast=graph.traverse(read,{0U},mesh,lookup,view,{{0.0f,0.0f,0.0f}},1.0f,1.0f,spans,&windows,&thing_mask,mode);
        assert(fast.valid && fast.fast_mode==mode && fast.visible_sectors==3U);
        assert(fast.sectors_processed==3U && fast.duplicate_portals_skipped==1U);
        assert(fast.fast_accepts==1U && fast.polygon_clips==0U);
        for(auto const& window:windows)assert(window.left==-1.0f && window.right==1.0f);
    }
    // Disconnected or unprojectable portals must not invent reachability.
    // Unlike the former AABB implementation, actual authored portal vertices
    // determine visibility. Moving only the GPU bounds must not affect it.
    auto distant_geometry=geometry;
    for(auto &point:distant_geometry.receivers[1].polygon)
        point[0]+=100.0f;
    distant_geometry.receivers[1].bounds_min[0]+=100.0f;
    distant_geometry.receivers[1].bounds_max[0]+=100.0f;
    world_cache_mesh distant_mesh{};
    assert(build_world_cache_mesh(distant_geometry,distant_mesh));
    graph.clear();
    assert(graph.ensure(read,world,2U,distant_geometry,distant_mesh,lookup));
    result=graph.traverse(read,{0U},distant_mesh,lookup,view,{{0.0f,0.0f,0.0f}},1.0f,1.0f,spans);
    assert(result.valid && result.visible_sectors==2U);
    for(int mode=1;mode<=2;++mode) {
        auto fast=graph.traverse(read,{0U},distant_mesh,lookup,view,{{0.0f,0.0f,0.0f}},1.0f,1.0f,spans,&windows,&thing_mask,mode);
        assert(fast.valid && fast.visible_sectors==2U && fast.fast_rejects==1U);
    }
    // A near-plane crossing AABB fails OPEN to full viewport.
    auto near_rect=planar_reflection_portal_project_aabb(
        {{-1.0f,-1.0f,-1.0f}},{{1.0f,1.0f,1.0f}},
        view,1.0f,1.0f);
    assert(!near_rect.empty && near_rect.left== -1.0f &&
           near_rect.right==1.0f);
    auto first=planar_reflection_portal_project_aabb(
        {{-1.0f,5.0f,-1.0f}},{{1.0f,5.0f,1.0f}},
        view,1.0f,1.0f);
    auto second=planar_reflection_portal_project_aabb(
        {{10.0f,5.0f,-1.0f}},{{11.0f,5.0f,1.0f}},
        view,1.0f,1.0f);
    assert(!first.empty && second.empty);
    // An untextured portal can be ABSENT from the render mesh. Native face
    // indices and world vertices still allow a safe screen-space window.
    auto untextured_geometry=geometry;
    untextured_geometry.receivers.erase(
        untextured_geometry.receivers.begin()+1);
    world_cache_mesh untextured_mesh{};
    assert(build_world_cache_mesh(untextured_geometry,untextured_mesh));
    std::vector<uint32_t> untextured_lookup;
    assert(build_world_cache_surface_lookup(
        untextured_mesh,3U,untextured_lookup));
    assert(untextured_lookup[1]==std::numeric_limits<uint32_t>::max());
    constexpr uintptr_t indices=0x60000U;
    put(surfaces+0x5cU+0x28U,4U);
    put(surfaces+0x5cU+0x2cU,uint32_t(indices));
    // Native rdFace.normal lives at SithSurface +0x48. Poison
    // the preceding field: reading from +0x44 instead rotates the
    // normal and can erroneously reject a visible portal.
    put(surfaces+0x5cU+0x44U,0xbf800000U);
    put(surfaces+0x5cU+0x48U,0U);
    put(surfaces+0x5cU+0x4cU,0xbf800000U); // -1.0f
    put(surfaces+0x5cU+0x50U,0U);
    auto put_float=[&](uintptr_t at,float value) {
        uint32_t bits=0;std::memcpy(&bits,&value,sizeof(bits));
        put(at,bits);
    };
    std::array<std::array<float,3>,4> portal_vertices{{
        {{-1.0f,10.0f,-1.0f}},{{1.0f,10.0f,-1.0f}},
        {{1.0f,10.0f,1.0f}},{{-1.0f,10.0f,1.0f}}
    }};
    for(uint32_t i=0;i<4;++i) {
        put(indices+uintptr_t(i)*4U,i);
        for(unsigned axis=0;axis<3;++axis)
            put_float(vertices+uintptr_t(i)*12U+uintptr_t(axis)*4U,
                      portal_vertices[i][axis]);
    }
    graph.clear();
    assert(graph.ensure(read,world,4U,untextured_geometry,
                        untextured_mesh,untextured_lookup));
    result=graph.traverse(read,{0U},untextured_mesh,untextured_lookup,
                          view,{{0.0f,0.0f,0.0f}},1.0f,1.0f,spans);
    assert(result.valid && result.visible_sectors==3U);
    // When the receiver is NOT an adjoin, disconnected sectors remain
    // inaccessible through portal-space traversal.
    put(sectors+0x2cU,0U);
    graph.clear();
    assert(graph.ensure(read,world,5U,geometry,mesh,lookup));
    result=graph.traverse(read,{0U},mesh,lookup,view,{{0.0f,0.0f,0.0f}},1.0f,1.0f,spans);
    assert(result.valid && result.visible_sectors==1U);
    put(sectors+0x2cU,uint32_t(link0));
    // A portal clipped against the inherited rectangle should not pass to
    // a neighbor on the other side of the screen.
    bool valid_clip=false;
    std::vector<std::array<float,3>> polygon{{
        {{-1.0f,5.0f,-1.0f}},{{1.0f,5.0f,-1.0f}},
        {{1.0f,5.0f,1.0f}},{{-1.0f,5.0f,1.0f}}
    }};
    planar_reflection_portal_rect right_window{};
    right_window.left=0.6f;
    auto projected=planar_reflection_portal_clip_polygon(
        polygon,view,1.0f,1.0f,right_window,valid_clip);
    assert(valid_clip && projected.empty);
    // Native near-plane handling: a surviving side-clipped aperture
    // inherits exactly the parent window, even if every vertex is nearer
    // than the clipping plane. This is not an unconditional full viewport.
    planar_reflection_portal_rect parent{};
    parent.left=-0.4f;parent.right=0.6f;
    parent.bottom=-0.3f;parent.top=0.7f;
    bool inherited=false;
    std::vector<std::array<float,3>> close_portal{
        {{-0.1f,0.02f,-0.1f}},{{0.1f,0.02f,-0.1f}},
        {{0.1f,0.02f,0.1f}},{{-0.1f,0.02f,0.1f}}};
    auto check_parent=[&] {
        assert(valid_clip && inherited && !projected.empty);
        assert(projected.left==parent.left && projected.right==parent.right &&
               projected.bottom==parent.bottom && projected.top==parent.top);
    };
    projected=planar_reflection_portal_clip_polygon(
        close_portal,view,1.0f,1.0f,parent,valid_clip,0.05f,&inherited);
    check_parent();
    // Tilt the portal across near without moving its near edge outside
    // the inherited side planes.
    close_portal={{{-0.004f,0.02f,-0.004f}},{{0.04f,0.2f,-0.04f}},
                  {{0.04f,0.2f,0.04f}},{{-0.004f,0.02f,0.004f}}};
    projected=planar_reflection_portal_clip_polygon(
        close_portal,view,1.0f,1.0f,parent,valid_clip,0.05f,&inherited);
    check_parent();
    // A close portal outside the parent frustum must still be rejected.
    for(auto &v:close_portal)v[0]+=1.0f;
    projected=planar_reflection_portal_clip_polygon(
        close_portal,view,1.0f,1.0f,parent,valid_clip,0.05f,&inherited);
    assert(valid_clip && projected.empty && !inherited);
    // Entirely behind the eye: ordinary side-plane rejection.
    for(auto &v:close_portal){v[0]=0.1f*v[0];v[1]=-0.02f;}
    projected=planar_reflection_portal_clip_polygon(
        close_portal,view,1.0f,1.0f,parent,valid_clip,0.05f,&inherited);
    assert(valid_clip && projected.empty && !inherited);
    // Distant portals retain their narrow projected aperture.
    projected=planar_reflection_portal_clip_polygon(
        polygon,view,1.0f,1.0f,parent,valid_clip,0.05f,&inherited);
    assert(valid_clip && !projected.empty && !inherited &&
           projected.left>parent.left && projected.right<parent.right);
    // The traversal reads current COG-modified adjoin flags, not a stale
    // snapshot. Closing the first portal must isolate its destination.
    put(link0,0U);
    graph.clear();
    assert(graph.ensure(read,world,6U,geometry,mesh,lookup));
    result=graph.traverse(read,{0U},mesh,lookup,view,
        {{0.0f,0.0f,0.0f}},1.0f,1.0f,spans,&windows,&thing_mask);
    assert(result.valid && result.visible_sectors==1U);
    assert(thing_mask.size()==3U && thing_mask[0]==1U &&
           thing_mask[1]==0U && thing_mask[2]==0U);
    assert(!graph.thing_sector_visible(sectors+0x98U,thing_mask));
    for(int mode=1;mode<=2;++mode) {
        auto fast=graph.traverse(read,{0U},mesh,lookup,view,{{0.0f,0.0f,0.0f}},1.0f,1.0f,spans,&windows,&thing_mask,mode);
        assert(fast.valid && fast.visible_sectors==1U && thing_mask[1]==0U);
    }
    put(link0,1U);
    // A probe-eye seed requires a truly closed 3D sector, not just a
    // bounding box. Build six inward-facing collision planes in one sector.
    auto closed=geometry;
    closed.surface_count=6U;
    closed.receivers.clear();
    for(uint32_t i=0;i<6U;++i) {
        uint32_t const axis=i/2U;
        float const sign=(i&1U)?-1.0f:1.0f;
        decal_world_surface_geometry face{};
        face.surface_index=i;
        face.surface_flags=0x4U; // native collision boundary
        face.material=0x10000U;
        face.normal[axis]=sign;
        std::array<float,3> anchor{};
        anchor[axis]=sign>0.0f?-2.0f:2.0f;
        auto b=anchor,c=anchor;
        b[(axis+1U)%3U]=1.0f;
        c[(axis+2U)%3U]=1.0f;
        face.polygon={anchor,b,c};
        face.bounds_min=anchor;
        face.bounds_max=anchor;
        for(auto const &v:face.polygon)for(unsigned k=0;k<3;++k) {
            face.bounds_min[k]=std::min(face.bounds_min[k],v[k]);
            face.bounds_max[k]=std::max(face.bounds_max[k],v[k]);
        }
        closed.receivers.push_back(face);
    }
    world_cache_mesh closed_mesh{};
    assert(build_world_cache_mesh(closed,closed_mesh));
    std::vector<uint32_t> closed_lookup;
    assert(build_world_cache_surface_lookup(closed_mesh,6U,closed_lookup));
    put(world+0x4cU,1U); // independent one-sector closed test level
    put(sectors+0x24U,6U);
    put(sectors+0x2cU,0U);
    for(unsigned axis=0;axis<3U;++axis) {
        put_float(sectors+0x70U+uintptr_t(axis)*4U,-3.0f);
        put_float(sectors+0x70U+uintptr_t(axis+3U)*4U,3.0f);
    }
    graph.clear();
    assert(graph.ensure(read,world,7U,closed,closed_mesh,closed_lookup));
    auto probe=graph.traverse(read,{},closed_mesh,closed_lookup,view,
        {{0.0f,0.0f,0.0f}},1.0f,1.0f,spans,&windows,&thing_mask);
    assert(probe.valid && probe.eye_sector_seed && probe.seed_sectors==1U);
    assert(spans.size()==1U && thing_mask.size()==1U);
    // An out-of-world virtual eye has no reliable seed: fail open.
    probe=graph.traverse(read,{},closed_mesh,closed_lookup,view,
        {{300.0f,300.0f,300.0f}},1.0f,1.0f,spans,&windows,&thing_mask);
    assert(!probe.valid && spans.empty());
    // Restore the original 3-sector fixture for invalid-link verification.
    put(world+0x4cU,3U);
    put(sectors+0x24U,1U);
    put(sectors+0x2cU,uint32_t(link0));
    // Invalid next-sector pointers fail OPEN to the whole-world path.
    put(link1+4U,0x12345U);
    graph.clear();
    assert(!graph.ensure(read,world,3U,geometry,mesh,lookup));
    result=graph.traverse(read,{0U},mesh,lookup,view,{{0.0f,0.0f,0.0f}},1.0f,1.0f,spans);
    assert(!result.valid && spans.empty());
    // Multiple independent routes into sector 3 must update both its
    // screen window AND the downstream traversal. The original recursive
    // implementation widened sector 3 but never visited its outgoing
    // portal again, incorrectly omitting sector 4.
    {
        auto fork=geometry;
        fork.surface_count=6U;
        fork.receivers.clear();
        fork.receivers.push_back(surface(0U,0.05f,0.0f));
        fork.receivers.push_back(surface(1U,5.0f,-2.0f));
        fork.receivers.push_back(surface(2U,5.0f,2.0f));
        fork.receivers.push_back(surface(3U,10.0f,-2.0f));
        fork.receivers.push_back(surface(4U,10.0f,2.0f));
        fork.receivers.push_back(surface(5U,15.0f,2.0f));
        world_cache_mesh fork_mesh{};
        assert(build_world_cache_mesh(fork,fork_mesh));
        std::vector<uint32_t> fork_lookup;
        assert(build_world_cache_surface_lookup(
            fork_mesh,6U,fork_lookup));
        put(world+0x4cU,5U);
        std::array<uint32_t,5> const counts{{3U,1U,1U,1U,0U}};
        std::array<uint32_t,5> const starts{{0U,3U,4U,5U,0U}};
        constexpr uintptr_t fork_left=0x71000U;
        constexpr uintptr_t fork_right=0x71040U;
        constexpr uintptr_t fork_left_join=0x71080U;
        constexpr uintptr_t fork_right_join=0x710c0U;
        constexpr uintptr_t fork_exit=0x71100U;
        for(uint32_t i=0;i<5U;++i) {
            uintptr_t const at=sectors+uintptr_t(i)*0x98U;
            put(at+0x24U,counts[i]);
            put(at+0x28U,uint32_t(surfaces+starts[i]*0x5cU));
            put(at+0x2cU,uint32_t(i==0U?fork_left:
                                  i==1U?fork_left_join:
                                  i==2U?fork_right_join:
                                  i==3U?fork_exit:0U));
        }
        link(fork_left,sectors+0x98U,surfaces+0x5cU);
        link(fork_right,sectors+2U*0x98U,surfaces+2U*0x5cU);
        link(fork_left_join,sectors+3U*0x98U,surfaces+3U*0x5cU);
        link(fork_right_join,sectors+3U*0x98U,surfaces+4U*0x5cU);
        link(fork_exit,sectors+4U*0x98U,surfaces+5U*0x5cU);
        put(fork_left+0x10U,uint32_t(fork_right));
        graph.clear();
        assert(graph.ensure(read,world,8U,fork,fork_mesh,fork_lookup));
        auto const fork_result=graph.traverse(
            read,{0U},fork_mesh,fork_lookup,view,
            {{0.0f,0.0f,0.0f}},1.0f,1.0f,
            spans,&windows,&thing_mask);
        assert(fork_result.valid);
        assert(fork_result.visible_sectors==5U);
        assert(spans.size()==4U); // final sector has no surfaces
        assert(windows.size()==5U);
        assert(windows[3].left==-1.0f && windows[3].right==1.0f);
        assert(thing_mask.size()==5U && thing_mask[4]==1U);
        for(int mode=1;mode<=2;++mode) {
            auto fast=graph.traverse(read,{0U},fork_mesh,fork_lookup,view,{{0.0f,0.0f,0.0f}},1.0f,1.0f,spans,&windows,&thing_mask,mode);
            assert(fast.valid && fast.visible_sectors==5U && fast.sectors_processed==5U);
            assert(fast.duplicate_portals_skipped==1U);
            assert(thing_mask.size()==5U && thing_mask[4]==1U);
        }
    }
    return 0;
}
