#pragma once

#include "base/filesystem.hpp"
#include "math/color.hpp"
#include "math/point.hpp"
#include <optional>
#include <string>

namespace jkgm {
    enum class material_alpha_mode { blend, mask, dithered };
    // Stable numeric identities shared with GLSL coordinate/blend helpers.
    enum class material_albedo_mapping { uv=0, world_planar=1, local_planar=2 };
    enum class material_albedo_blend { multiply=0, detail=1, add=2, mix=3 };
    // Distinct from alpha testing. Special modes always render in the
    // transparency pass, even when the original JK face was opaque.
    enum class material_blend_mode { normal, additive, multiply, fluid };
    // Numeric identities are passed directly to the renderer GLSL.
    // Numeric slots 3 and 5 are intentionally unused.
    // Keep numeric modes stable for existing materials.
    enum class material_reflection_mode {
        envmap=0, screen=1, fixed=2, planar=4, cube=6, shared=7
    };

    enum class material_pulse_wave { sine, square, flicker, random };

    struct material_emissive_pulse {
        material_pulse_wave wave = material_pulse_wave::sine;
        float rate = 1.0f;  // seconds per cycle / new random target
        float min = 0.0f;
        float max = 1.0f;
        float phase = 0.0f; // fraction of a cycle (also shifts random intervals)
    };

    class material {
    public:
        // The original compiled pack and material definition. These identities
        // are retained even when multiple JK textures share one replacement.
        fs::path pack_root;
        std::string source_name;

        std::optional<fs::path> albedo_map;
        color albedo_factor = color::fill(1.0f);
        material_albedo_mapping albedo_mapping = material_albedo_mapping::uv;
        point<2,float> albedo_scale = make_point(1.0f,1.0f);
        point<2,float> albedo_offset = point<2,float>::zero();

        // Authored color layer, distinct from runtime primary image transitions.
        std::optional<fs::path> albedo_map2;
        color albedo_factor2 = color::fill(1.0f);
        material_albedo_mapping albedo_mapping2 = material_albedo_mapping::uv;
        point<2,float> albedo_scale2 = make_point(1.0f,1.0f);
        point<2,float> albedo_offset2 = point<2,float>::zero();
        point<2,float> albedo_scroll2 = point<2,float>::zero();
        material_albedo_blend albedo_blend2 = material_albedo_blend::multiply;

        // Keep the game's own texture as the albedo instead of replacing it with an albedo map.
        // Lets a material add emissive, displacement or reflection maps, or change its alpha
        // mode, without shipping a copy of the original image.
        bool use_original_albedo = false;

        std::optional<fs::path> emissive_map;
        color_rgb emissive_factor = color_rgb::zero();

        // Animation is optional and uses the renderer's independent clock.
        // UV speeds are texture repetitions per second (U,V).
        point<2, float> albedo_scroll = point<2, float>::zero();
        point<2, float> emissive_scroll = point<2, float>::zero();
        std::optional<material_emissive_pulse> emissive_pulse;

        // Two optional linear (non-sRGB) tangent-space normal layers.
        // Normal strengths scale slope before layer combination.
        std::optional<fs::path> normal_map;
        std::optional<fs::path> normal_map2;
        float normal_strength = 1.0f;
        float normal_strength2 = 1.0f;
        point<2, float> normal_scroll = point<2, float>::zero();
        point<2, float> normal_scroll2 = point<2, float>::zero();

        std::optional<fs::path> displacement_map;
        float displacement_factor = 0.0f;

        // Reflections. The surface map holds three values per texel (linear colorspace):
        // R = reflectivity, G = roughness, B = metalness. The factors below scale the map
        // values, or stand on their own if there is no map.
        std::optional<fs::path> surface_map;
        float reflection_strength = 0.0f;
        float roughness = 0.0f;
        float metalness = 0.0f;
        // An explicitly authored 0 reflection strength is a deliberate
        // override, unlike the implicit matte default of native JK MATs.
        bool has_explicit_specular_settings = false;

        // Separate artistic matcap layer. This is not an additional specular
        // lobe: the matcap texture is addressed by the view-space normal.
        // Its optional linear surface map uses R=intensity, G=roughness;
        // B is reserved. No shader work is needed without a matcap_map or
        // when matcap_factor is zero.
        std::optional<fs::path> matcap_map;
        std::optional<fs::path> matcap_surface_map;
        float matcap_roughness = 0.0f;
        float matcap_lighting_influence = 1.0f; // scene-lit (0=unlit)
        color_rgb matcap_factor = color_rgb::fill(1.0f);

        // Dielectric clearcoat above the base material. Independent of base
        // reflection metalness and roughness; it reuses the base environment
        // source instead of triggering an additional scene capture.
        // Linear surface map: R=coat strength, G=roughness, B=transmission.
        // B=1 leaves the underlying layer at its authored brightness;
        // lower B attenuates it only where coat coverage is nonzero.
        std::optional<fs::path> clearcoat_surface_map;
        std::optional<fs::path> clearcoat_normal_map;
        float clearcoat_strength = 0.0f;
        float clearcoat_roughness = 0.1f;
        float clearcoat_transmission = 1.0f;

        // Equirectangular environment image this material reflects. A material that does not set
        // one gets its own pack's default environment image (if the pack has one).
        std::optional<fs::path> env_map;
        // Distinguishes an explicit material envmap from a pack default.
        bool has_explicit_env_map = false;
        material_reflection_mode reflection_mode = material_reflection_mode::envmap;
        // nullopt follows the global enable_texture_filtering setting.
        std::optional<bool> texture_filtering;

        material_alpha_mode alpha_mode = material_alpha_mode::blend;
        material_blend_mode blend_mode = material_blend_mode::normal;
        // Native raster depth preference in OpenGL polygon-offset units.
        // Positive pulls geometry toward the camera; 0 preserves vanilla depth.
        float depth_bias = 0.0f;
        // Beer-Lambert absorption in native JK depth units (32 per world
        // unit), preserving existing native-rendered Fluid pack densities.
        // World, model and native triangle shaders share the same law.
        // Higher values make the albedo opaque at shorter viewing distances.
        float fluid_thickness = 0.25f;
        float alpha_cutoff = 0.5f;
    };
}