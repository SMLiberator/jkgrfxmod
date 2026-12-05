#pragma once

#include "animated.hpp"
#include <array>
#include <algorithm>
#include <cmath>
#include <atomic>

namespace jkgm {
    // Distance fog state.
    //
    // Written by the fog COG verbs (see main.cpp) and read by the game render passes
    // (see renderer.cpp), which hand it to the game pass shaders as the uniforms
    // `fog_params` and `fog_color`.
    //
    // The defaults below are what a level gets if its COG scripts never touch fog.
    // Fog has zero opacity unless explicitly set by a level script.
    //
    // Color and info can be faded; call .value() to read what should be showing right now.
    struct fog_settings {
        // r, g, b: 0.0 - 1.0, handed to the shader unchanged
        animated_floats<3> color{std::array<float, 3>{0.1f, 0.1f, 0.1f}};

        // start distance, end distance (~90% attenuation when start=0), opacity (0.0 - 1.0 ceiling for the fog amount)
        animated_floats<3> info{std::array<float, 3>{40.0f, 1000.0f, 0.0f}};
    };

    // exp(-ln(10)*distance/reach) == exp2(-log2(10)*distance/reach).
    // Evaluate animated reach on the CPU, once per fog uniform upload.
    inline float fog_density(std::array<float,3> const &info)
    {
        float const reach=std::max(info[1]+0.5f*std::max(info[0],0.0f),1.0f);
        return 3.321928094887362f/reach;
    }

    // COG-controlled radial Thing range, in JKU. Zero is unlimited.
    inline std::atomic<float>& render_distance_state()
    {
        static std::atomic<float> distance{0.0f};
        return distance;
    }
    inline float get_render_distance()
    {
        return render_distance_state().load(std::memory_order_relaxed);
    }
    inline bool set_render_distance(float distance)
    {
        if(!std::isfinite(distance))return false;
        render_distance_state().store(distance>0.0f?distance:0.0f,
            std::memory_order_relaxed);
        return true;
    }
    inline float render_distance_for_thing(float distance,bool flags_known,
                                           unsigned flags)
    {
        return flags_known && !(flags&0x20U) &&
            std::isfinite(distance) && distance>0.0f ?distance:0.0f;
    }
    inline std::array<float,3> fog_void_color(std::array<float,3> const& rgb,
        std::array<float,3> const& info,bool enabled)
    {
        float const opacity=enabled && std::isfinite(info[2])
            ?std::clamp(info[2],0.0f,1.0f):0.0f;
        return {{rgb[0]*opacity,rgb[1]*opacity,rgb[2]*opacity}};
    }

    inline fog_settings &get_fog_settings()
    {
        static fog_settings settings;
        return settings;
    }
}
