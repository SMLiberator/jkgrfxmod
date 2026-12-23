#pragma once
// Fixed-axis perspective cameras for cubemap captures.
#include "planar_reflection_camera.hpp"
#include "fog.hpp"
#include <array>
#include <cmath>
#include <cstdint>

namespace jkgm {
// Dedicated Cube uses its configured probe radius. Shared keeps the
// ordinary-Thing limit separately from the COG world distance.
inline float reflection_probe_capture_distance_limit(
    int mode,bool global_capture,bool shared_capture,float configured)
{
    if(global_capture ||
       (mode!=6 && !(shared_capture && mode==7)) ||
       !std::isfinite(configured) || configured<=0.0f)
        return 0.0f;
    return configured;
}
// Invalid native identities fail open. LEVELGEO is a Thing flag (0x8),
// not a Thing type or hide flag.
inline float reflection_probe_thing_distance_limit(
    float configured_limit,bool shared_capture,
    bool flags_known,uint32_t flags)
{
    return (flags_known && (flags&0x20U)!=0U) ||
        (shared_capture && (!flags_known || (flags&0x8U)!=0U))
        ?0.0f:configured_limit;
}
// World bounds use the COG radius for Shared, the local radius for Cube.
// The Shared ordinary-Thing budget must not truncate distant architecture
// unless SetRenderDistance actually requests a world cutoff.
inline float reflection_capture_world_distance_limit(float probe_limit,float cog_limit,
    bool shared_capture,bool global_capture)
{
    float const radius=global_capture?0.0f:(shared_capture?cog_limit:probe_limit);
    return std::isfinite(radius) && radius>0.0f?radius:0.0f;
}
// The independent Shared probe range stays intact. The COG limit
// adds a cap, including to LEVELGEO models (not actual world surfaces).
// With the COG cap active, 0x20 Things and unknown owners fail open.
inline float shared_render_distance_limit(float probe_limit,float cog_limit,
    bool flags_known,uint32_t flags)
{
    float const local=reflection_probe_thing_distance_limit(
        probe_limit,true,flags_known,flags);
    if(!(std::isfinite(cog_limit)&&cog_limit>0.0f))return local;
    float const range=render_distance_for_thing(cog_limit,flags_known,flags);
    if(range<=0.0f)return 0.0f;
    return local>0.0f?(std::min)(local,range):range;
}
// Fixed world-axis cubemap orientation. Each square 90-degree perspective
// view captures one layer of a single GL_TEXTURE_2D_ARRAY. Orientation is
// independent of the viewer, avoiding rotation jitter.
inline engine_camera make_cube_reflection_camera(
    std::array<float,3> const &probe,unsigned face)
{
    engine_camera out{};
    if(!engine_camera_detail::finite(probe) || face>=6U)return out;
    static constexpr std::array<std::array<float,3>,6> forward{{
        {{ 1.0f, 0.0f, 0.0f}}, {{-1.0f, 0.0f, 0.0f}},
        {{ 0.0f, 1.0f, 0.0f}}, {{ 0.0f,-1.0f, 0.0f}},
        {{ 0.0f, 0.0f, 1.0f}}, {{ 0.0f, 0.0f,-1.0f}}
    }};
    static constexpr std::array<std::array<float,3>,6> right{{
        {{ 0.0f,-1.0f, 0.0f}}, {{ 0.0f, 1.0f, 0.0f}},
        {{ 1.0f, 0.0f, 0.0f}}, {{-1.0f, 0.0f, 0.0f}},
        {{ 0.0f, 1.0f, 0.0f}}, {{ 0.0f,-1.0f, 0.0f}}
    }};
    static constexpr std::array<std::array<float,3>,6> up{{
        {{ 0.0f, 0.0f, 1.0f}}, {{ 0.0f, 0.0f, 1.0f}},
        {{ 0.0f, 0.0f, 1.0f}}, {{ 0.0f, 0.0f, 1.0f}},
        {{ 1.0f, 0.0f, 0.0f}}, {{ 1.0f, 0.0f, 0.0f}}
    }};
    out.position=probe;
    out.forward=forward[face];out.right=right[face];out.up=up[face];
    out.fov=90.0f;out.valid=true;
    return out;
}

struct cube_reflection_sample {
    std::array<float,2> uv{};
    unsigned face=0U;
    bool covered=false;
};
inline cube_reflection_sample project_cube_reflection_direction(
    std::array<float,3> const &probe,std::array<float,3> const &direction)
{
    cube_reflection_sample out{};
    if(!engine_camera_detail::finite(direction))return out;
    float const ax=std::fabs(direction[0]),ay=std::fabs(direction[1]),
                az=std::fabs(direction[2]);
    float major=0.0f;
    if(ax>=ay && ax>=az) {
        out.face=direction[0]>=0.0f?0U:1U;major=ax;
    } else if(ay>=az) {
        out.face=direction[1]>=0.0f?2U:3U;major=ay;
    } else {
        out.face=direction[2]>=0.0f?4U:5U;major=az;
    }
    if(!(major>0.0f))return out;
    auto const camera=make_cube_reflection_camera(probe,out.face);
    if(!camera.valid)return out;
    float const u=engine_camera_detail::dot(direction,camera.right)/major;
    float const v=engine_camera_detail::dot(direction,camera.up)/major;
    out.uv={{0.5f+0.5f*u,0.5f+0.5f*v}};
    out.covered=std::fabs(u)<=1.0001f && std::fabs(v)<=1.0001f;
    return out;
}
}
