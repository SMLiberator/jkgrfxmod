#include "../common/material.hpp"
#include "../common/albedo_layer_metadata.hpp"
#include "../common/json_incl.hpp"
#include <cassert>
#include <cmath>

int main()
{
    using namespace jkgm;
    material legacy;
    assert(!legacy.albedo_map2);
    assert(legacy.albedo_mapping==material_albedo_mapping::uv);
    assert(legacy.albedo_mapping2==material_albedo_mapping::uv);
    assert(get<0>(legacy.albedo_scale)==1.f && get<1>(legacy.albedo_scale2)==1.f);
    assert(get<0>(legacy.albedo_offset)==0.f && get<1>(legacy.albedo_scroll2)==0.f);
    assert(get<3>(legacy.albedo_factor2)==1.f);
    assert(legacy.albedo_blend2==material_albedo_blend::multiply);
    material layered;
    auto props=json::json::parse(R"({
        "albedo_mapping":"world_planar","albedo_scale":4,
        "albedo_offset":[0.5,-0.5],
        "albedo_map2":"clouds.png","albedo_mapping2":"local_planar",
        "albedo_scale2":[0.05,0.1],"albedo_scroll2":[0.005,-0.002],
        "albedo_factor2":[1,0.8,0.6,0.35],"albedo_blend2":"detail"
    })");
    read_albedo_layer_metadata(props,layered);
    assert(layered.albedo_mapping==material_albedo_mapping::world_planar);
    assert(layered.albedo_mapping2==material_albedo_mapping::local_planar);
    assert(get<0>(layered.albedo_scale)==4.f && get<1>(layered.albedo_scale)==4.f);
    assert(get<0>(layered.albedo_scale2)==0.05f && get<1>(layered.albedo_scale2)==0.1f);
    assert(get<1>(layered.albedo_offset)==-0.5f);
    assert(get<1>(layered.albedo_scroll2)==-0.002f);
    assert(get<3>(layered.albedo_factor2)==0.35f);
    assert(layered.albedo_blend2==material_albedo_blend::detail);
    for(auto bad:{R"({"albedo_scale":[1]})",R"({"albedo_mapping":"bad"})",
                  R"({"albedo_blend2":"bad"})",R"({"albedo_factor2":[1,1,1,2]})",
                  R"({"albedo_map2":3})",R"({"albedo_scroll2":5})"}) {
        bool rejected=false;
        try {read_albedo_layer_metadata(json::json::parse(bad),layered);}
        catch(std::runtime_error const &) {rejected=true;}
        assert(rejected);
    }
    assert(!legacy.matcap_map && !legacy.matcap_surface_map);
    assert(legacy.matcap_roughness==0.0f);
    assert(get<0>(legacy.matcap_factor)==1.0f);
    assert(get<1>(legacy.matcap_factor)==1.0f);
    assert(get<2>(legacy.matcap_factor)==1.0f);
    assert(!legacy.clearcoat_surface_map && !legacy.clearcoat_normal_map);
    assert(legacy.clearcoat_strength==0.0f);
    assert(legacy.clearcoat_roughness==0.1f);
    assert(legacy.clearcoat_transmission==1.0f);
    assert(legacy.reflection_mode==material_reflection_mode::envmap);
    assert(legacy.reflection_strength==0.0f);

    // New layers do not silently change the base reflection mode, strength,
    // metallicity, roughness or existing default-specular eligibility.
    legacy.clearcoat_surface_map=fs::path("coat.png");
    legacy.clearcoat_strength=1.0f;
    legacy.clearcoat_transmission=0.45f;
    legacy.matcap_map=fs::path("pearlescent.png");
    legacy.matcap_factor=color_rgb(0.7f,0.5f,1.2f);
    assert(legacy.reflection_strength==0.0f);
    assert(legacy.reflection_mode==material_reflection_mode::envmap);
    assert(!legacy.has_explicit_specular_settings);
    assert(get<2>(legacy.matcap_factor)==1.2f);
    return 0;
}
