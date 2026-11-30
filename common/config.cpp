#include "config.hpp"
#include "base/file_stream.hpp"
#include "base/log.hpp"
#include "base/memory_block.hpp"
#include "error_reporter.hpp"
#include "json_incl.hpp"
#include <cmath>
#include <stdexcept>

std::unique_ptr<jkgm::config> jkgm::load_config_file()
{
    diagnostic_context dc("jkgm.json");
    auto rv = std::make_unique<config>();

    try {
        auto fs = jkgm::make_file_input_stream("jkgm.json");

        memory_block mb;
        memory_output_block mob(&mb);
        fs->copy_to(&mob);

        auto j = json::json::parse(mb.str());
        if(j.contains("resolution")) {
            j.at("resolution").get_to(rv->resolution);
        }

        if(j.contains("fullscreen")) {
            j.at("fullscreen").get_to(rv->fullscreen);
        }

        if(j.contains("correct_game_aspect_ratio")) {
            j.at("correct_game_aspect_ratio").get_to(rv->correct_game_aspect_ratio);
        }

        if(j.contains("correct_menu_aspect_ratio")) {
            j.at("correct_menu_aspect_ratio").get_to(rv->correct_menu_aspect_ratio);
        }

        if(j.contains("hud_scale")) {
            j.at("hud_scale").get_to(rv->hud_scale);
        }
        
        if(j.contains("max_anisotropy")) {
            j.at("max_anisotropy").get_to(rv->max_anisotropy);
        }

        if(j.contains("antialiasing")) {
            auto const &em = j["antialiasing"];
            if(!em.is_null()) {
                antialiasing_config aa;
                aa.type = em.at("type").get_to(aa.type);

                if(em.contains("samples")) {
                    em.at("samples").get_to(aa.samples);
                }

                if(em.contains("min_sample_factor")) {
                    em.at("min_sample_factor").get_to(aa.min_sample_factor);
                }

                rv->antialiasing = aa;
            }
        }

        if(j.contains("enable_bloom")) {
            j.at("enable_bloom").get_to(rv->enable_bloom);
        }
                        
        if(j.contains("enable_blur")) {
            j.at("enable_blur").get_to(rv->enable_blur);
        }
        if(j.contains("enable_trails")) {
            j.at("enable_trails").get_to(rv->enable_trails);
        }

        if(j.contains("enable_fog")) {
            j.at("enable_fog").get_to(rv->enable_fog);
        }
        if(j.contains("experimental_radial_fog")) {
            j.at("experimental_radial_fog").get_to(rv->experimental_radial_fog);
        }
        if(j.contains("experimental_exponential_fog")) {
            j.at("experimental_exponential_fog").get_to(rv->experimental_exponential_fog);
        }

        if(j.contains("enable_post")) {
            j.at("enable_post").get_to(rv->enable_post);
        }
        if(j.contains("experimental_postfx_vertex_constants")) {
            j.at("experimental_postfx_vertex_constants").get_to(
                rv->experimental_postfx_vertex_constants);
        }
        if(j.contains("experimental_hdr_optimized_tonemap"))
            j.at("experimental_hdr_optimized_tonemap").get_to(
                rv->experimental_hdr_optimized_tonemap);
        if(j.contains("experimental_bloom_bilinear_filters"))
            j.at("experimental_bloom_bilinear_filters").get_to(
                rv->experimental_bloom_bilinear_filters);
        if(j.contains("experimental_bloom_hierarchical_accumulation"))
            j.at("experimental_bloom_hierarchical_accumulation").get_to(
                rv->experimental_bloom_hierarchical_accumulation);
        if(j.contains("experimental_bloom_packed_buffers"))
            j.at("experimental_bloom_packed_buffers").get_to(
                rv->experimental_bloom_packed_buffers);
        if(j.contains("experimental_film_grain_style")) {
            j.at("experimental_film_grain_style").get_to(
                rv->experimental_film_grain_style);
            if(rv->experimental_film_grain_style<0 ||
               rv->experimental_film_grain_style>3)
                rv->experimental_film_grain_style=0;
        }

        if(j.contains("enable_hdr")) {
            j.at("enable_hdr").get_to(rv->enable_hdr);
        }

        if(rv->enable_hdr && j.contains("hdr_exposure_compensation")) {
            auto const &v=j.at("hdr_exposure_compensation");
            if(!v.is_number() || !std::isfinite(static_cast<double>(v))) {
                throw std::runtime_error("hdr_exposure_compensation must be a finite number");
            }
            rv->hdr_exposure_compensation=static_cast<float>(v);
            if(!std::isfinite(rv->hdr_exposure_compensation) ||
               rv->hdr_exposure_compensation<-3.0f ||
               rv->hdr_exposure_compensation>3.0f) {
                throw std::runtime_error("hdr_exposure_compensation must be between -3 and 3");
            }
        }

        if(rv->enable_hdr && j.contains("hdr_shadow_softness")) {
            auto const &v=j.at("hdr_shadow_softness");
            if(!v.is_number() || !std::isfinite(static_cast<double>(v)))
                throw std::runtime_error("hdr_shadow_softness must be finite");
            rv->hdr_shadow_softness=static_cast<float>(v);
            if(!std::isfinite(rv->hdr_shadow_softness) ||
               rv->hdr_shadow_softness<0.0f ||
               rv->hdr_shadow_softness>1.0f)
                throw std::runtime_error("hdr_shadow_softness must be between 0 and 1");
        }

        if(rv->enable_hdr && j.contains("hdr_color_crispness")) {
            auto const &v=j.at("hdr_color_crispness");
            if(!v.is_number() || !std::isfinite(static_cast<double>(v)))
                throw std::runtime_error("hdr_color_crispness must be finite");
            rv->hdr_color_crispness=static_cast<float>(v);
            if(!std::isfinite(rv->hdr_color_crispness) ||
               rv->hdr_color_crispness<0.0f || rv->hdr_color_crispness>1.0f)
                throw std::runtime_error("hdr_color_crispness must be between 0 and 1");
        }

        if(rv->enable_hdr && j.contains("auto_exposure_sensitivity")) {
            auto const &v=j.at("auto_exposure_sensitivity");
            if(!v.is_number() || !std::isfinite(static_cast<double>(v))) {
                throw std::runtime_error("auto_exposure_sensitivity must be a finite number");
            }
            rv->auto_exposure_sensitivity=static_cast<float>(v);
            if(!std::isfinite(rv->auto_exposure_sensitivity) ||
               rv->auto_exposure_sensitivity<0.0f ||
               rv->auto_exposure_sensitivity>2.0f) {
                throw std::runtime_error("auto_exposure_sensitivity must be between 0 and 2");
            }
        }

        if(j.contains("enable_reflections")) {
            j.at("enable_reflections").get_to(rv->enable_reflections);
        }
        if(j.contains("enable_gbuffer_packing")) {
            j.at("enable_gbuffer_packing").get_to(rv->enable_gbuffer_packing);
        } else if(j.contains("enable_gbuffer_color_packing")) {
            // Compatibility alias for the previous color-only toggle.
            j.at("enable_gbuffer_color_packing").get_to(rv->enable_gbuffer_packing);
        }
        if(j.contains("experimental_world_surface_descriptors")) {
            auto const &value=j.at("experimental_world_surface_descriptors");
            // Retain compatibility with the old experimental bool option.
            if(value.is_boolean())
                rv->experimental_world_surface_descriptors=value.get<bool>()?1:0;
            else if(value.is_number_integer()) {
                int const mode=value.get<int>();
                if(mode<0 || mode>2)
                    throw std::runtime_error("experimental_world_surface_descriptors must be 0, 1 or 2");
                rv->experimental_world_surface_descriptors=mode;
            } else throw std::runtime_error(
                "experimental_world_surface_descriptors must be 0, 1 or 2");
        }
        if(j.contains("world_cache_fluid_debug_mode")) {
            auto const &mode=j.at("world_cache_fluid_debug_mode");
            if(!mode.is_number_integer())
                throw std::runtime_error(
                    "world_cache_fluid_debug_mode must be an integer from 0 to 12");
            int const value=mode.get<int>();
            if(value<0 || value>12)
                throw std::runtime_error(
                    "world_cache_fluid_debug_mode must be an integer from 0 to 12");
            rv->world_cache_fluid_debug_mode=value;
        }
        if(j.contains("enable_default_specular")) {
            j.at("enable_default_specular").get_to(rv->enable_default_specular);
        }
        // Keep experimental tuning valid even when the feature is disabled:
        // users can freely A/B the toggle without hiding invalid settings.
        auto read_specular_scalar=[&](char const *key,float &target) {
            if(!j.contains(key))return;
            auto const &v=j.at(key);
            if(!v.is_number()) {
                throw std::runtime_error(std::string(key)+
                    " must be a finite number between 0 and 1");
            }
            double const number=v.get<double>();
            if(!std::isfinite(number) || number<0.0 || number>1.0) {
                throw std::runtime_error(std::string(key)+
                    " must be a finite number between 0 and 1");
            }
            target=static_cast<float>(number);
        };
        read_specular_scalar("default_specular_strength",
                             rv->default_specular_strength);
        read_specular_scalar("default_specular_roughness",
                             rv->default_specular_roughness);
                if(j.contains("enable_dynamic_light_specular")) {
            j.at("enable_dynamic_light_specular").get_to(
                rv->enable_dynamic_light_specular);
        }
        // One canonical switch for baked vertex, sector ambient, and extra
        // light. Older experimental names are accepted only as aliases.
        if(j.contains("enable_baked_overbright")) {
            j.at("enable_baked_overbright").get_to(rv->enable_baked_overbright);
        } else if(j.contains("overbright_intensities")) {
            j.at("overbright_intensities").get_to(rv->enable_baked_overbright);
        } else if(j.contains("enable_baked_vertex_overbrightness")) {
            j.at("enable_baked_vertex_overbrightness").get_to(
                rv->enable_baked_overbright);
        }
        for(auto const *legacy:{
                "overbright_intensities",
                "enable_baked_vertex_overbrightness"}) {
            if(j.contains(legacy))
                LOG_WARNING("Deprecated jkgm.json option ignored or aliased: ",
                    legacy," (use enable_baked_overbright)");
        }
        if(j.contains("gpu_pixel_lighting")) {
            j.at("gpu_pixel_lighting").get_to(rv->gpu_pixel_lighting);
        }
        if(j.contains("enable_normal_mapped_diffuse")) {
            j.at("enable_normal_mapped_diffuse").get_to(
                rv->enable_normal_mapped_diffuse);
        }
        if(j.contains("restore_cmp_lights")) {
            j.at("restore_cmp_lights").get_to(rv->restore_cmp_lights);
        }
        if(j.contains("enable_sector_crossing_lighting")) {
            j.at("enable_sector_crossing_lighting").get_to(
                rv->enable_sector_crossing_lighting);
        }
        if(j.contains("experimental_sector_crossing_vertex")) {
            j.at("experimental_sector_crossing_vertex").get_to(
                rv->experimental_sector_crossing_vertex);
        }
        if(j.contains("enable_ssao")) {
            j.at("enable_ssao").get_to(rv->enable_ssao);
        }
        if(j.contains("experimental_ssao_fused_reconstruction")) {
            j.at("experimental_ssao_fused_reconstruction").get_to(
                rv->experimental_ssao_fused_reconstruction);
        }
                
        if(j.contains("enable_parallax")) {
            j.at("enable_parallax").get_to(rv->enable_parallax);
        }

        if(j.contains("enable_texture_filtering")) {
            j.at("enable_texture_filtering").get_to(rv->enable_texture_filtering);
        }

        if(j.contains("retro_mode")) {
            j.at("retro_mode").get_to(rv->retro_mode);
        }
        if(j.contains("enable_posterized_lighting")) {
            j.at("enable_posterized_lighting").get_to(rv->enable_posterized_lighting);
        }

        if(j.contains("enable_vsync")) {
            j.at("enable_vsync").get_to(rv->enable_vsync);
        }
        if(j.contains("fps_limit")) {
            auto const &v=j.at("fps_limit");
            if(!v.is_number())
                throw std::runtime_error("fps_limit must be numeric (0 or 10..1000 FPS)");
            double const limit=v.get<double>();
            if(!std::isfinite(limit) || limit<0.0 || limit>1000.0 ||
               (limit>0.0 && limit<10.0))
                throw std::runtime_error("fps_limit must be 0 (disabled) or between 10 and 1000 FPS");
            rv->fps_limit=limit;
        }
        if(j.contains("profile_renderer")) {
            j.at("profile_renderer").get_to(rv->profile_renderer);
        }
        if(j.contains("experimental_collision_broadphase")) {
            j.at("experimental_collision_broadphase").get_to(rv->experimental_collision_broadphase);
        }
        if(j.contains("experimental_collision_plane_fast")) {
            j.at("experimental_collision_plane_fast").get_to(rv->experimental_collision_plane_fast);
        }
        if(j.contains("experimental_collision_mesh_fast")) {
            j.at("experimental_collision_mesh_fast").get_to(rv->experimental_collision_mesh_fast);
        }
        if(j.contains("experimental_collision_sector_scan")) {
            j.at("experimental_collision_sector_scan").get_to(rv->experimental_collision_sector_scan);
        }
        if(j.contains("experimental_simulation_profiling")) {
            j.at("experimental_simulation_profiling").get_to(rv->experimental_simulation_profiling);
        }
        if(j.contains("experimental_cog_verb_profiling")) {
            j.at("experimental_cog_verb_profiling").get_to(rv->experimental_cog_verb_profiling);
        }
        if(j.contains("experimental_cog_vm_fast")) {
            j.at("experimental_cog_vm_fast").get_to(rv->experimental_cog_vm_fast);
        }
        if(j.contains("experimental_cog_vm_direct_dispatch")) {
            j.at("experimental_cog_vm_direct_dispatch").get_to(rv->experimental_cog_vm_direct_dispatch);
        }
        if(j.contains("profile_gpu_3do_instancing_audit")) {
            j.at("profile_gpu_3do_instancing_audit").get_to(
                rv->profile_gpu_3do_instancing_audit);
        }
        if(j.contains("profile_renderer_verbose")) {
            j.at("profile_renderer_verbose").get_to(rv->profile_renderer_verbose);
        }
        if(j.contains("profile_audio")) {
            j.at("profile_audio").get_to(rv->profile_audio);
        }
        if(j.contains("use_gpu_cache")) {
            j.at("use_gpu_cache").get_to(rv->use_gpu_cache);
        }
        if(j.contains("gpu_3do_vertex_format")) {
            auto const &v=j.at("gpu_3do_vertex_format");
            if(!v.is_number_integer())
                throw std::runtime_error("gpu_3do_vertex_format must be 0, 1, 2 or 3");
            int const format=v.get<int>();
            if(format<0 || format>3)
                throw std::runtime_error("gpu_3do_vertex_format must be 0, 1, 2 or 3");
            rv->gpu_3do_vertex_format=format;
        } else if(j.contains("experimental_packed_3do_vertices")) {
            // Backward-compatible boolean alias for the former experimental
            // setting. The canonical config is now the vertex format ID.
            bool enabled=false;
            j.at("experimental_packed_3do_vertices").get_to(enabled);
            rv->gpu_3do_vertex_format=enabled?1:0;
            LOG_WARNING("Deprecated experimental_packed_3do_vertices; ",
                        "use gpu_3do_vertex_format (0=80B, 1=52B)");
        }
        if(j.contains("experimental_3do_index_u16"))
            j.at("experimental_3do_index_u16").get_to(
                rv->experimental_3do_index_u16);
                if(j.contains("experimental_3do_occlusion_culling")) {
            j.at("experimental_3do_occlusion_culling").get_to(
                rv->experimental_3do_occlusion_culling);
        }
        if(j.contains("experimental_3do_native_occlusion_culling")) {
            j.at("experimental_3do_native_occlusion_culling").get_to(
                rv->experimental_3do_native_occlusion_culling);
        }
        if(j.contains("gpu_3do_occlusion_proxy_mode")) {
            auto const &v=j.at("gpu_3do_occlusion_proxy_mode");
            if(!v.is_number_integer())
                throw std::runtime_error(
                    "gpu_3do_occlusion_proxy_mode must be integer 0..2");
            int const n=v.get<int>();
            if(n<0 || n>2)
                throw std::runtime_error(
                    "gpu_3do_occlusion_proxy_mode must be between 0 and 2");
            rv->gpu_3do_occlusion_proxy_mode=n;
        }
        if(j.contains("gpu_3do_occlusion_query_budget")) {
            auto const &v=j.at("gpu_3do_occlusion_query_budget");
            if(!v.is_number_integer())
                throw std::runtime_error(
                    "gpu_3do_occlusion_query_budget must be integer 0..256");
            int const n=v.get<int>();
            if(n<0 || n>256)
                throw std::runtime_error(
                    "gpu_3do_occlusion_query_budget must be between 0 and 256");
            rv->gpu_3do_occlusion_query_budget=n;
        }
        if(j.contains("gpu_3do_occlusion_debug_view")) {
            auto const &v=j.at("gpu_3do_occlusion_debug_view");
            if(!v.is_number_integer())
                throw std::runtime_error(
                    "gpu_3do_occlusion_debug_view must be integer 0..2");
            int const n=v.get<int>();
            if(n<0 || n>2)
                throw std::runtime_error(
                    "gpu_3do_occlusion_debug_view must be between 0 and 2");
            rv->gpu_3do_occlusion_debug_view=n;
        }
        if(j.contains("gpu_3do_occlusion_min_triangles")) {
            auto const &v=j.at("gpu_3do_occlusion_min_triangles");
            if(!v.is_number_integer())
                throw std::runtime_error(
                    "gpu_3do_occlusion_min_triangles must be integer 0..50000");
            int const n=v.get<int>();
            if(n<0 || n>50000)
                throw std::runtime_error(
                    "gpu_3do_occlusion_min_triangles must be between 0 and 50000");
            rv->gpu_3do_occlusion_min_triangles=n;
        }
        if(j.contains("experimental_auto_3do_lod")) {
            j.at("experimental_auto_3do_lod").get_to(
                rv->experimental_auto_3do_lod);
        }
        // Both thresholds are PROJECTED THING MODEL RADIUS in internal
        // screen pixels (not per-hierarchy-mesh size or full diameter).
        if(j.contains("gpu_3do_auto_lod_lod1_radius_px")) {
            auto const &v=j.at("gpu_3do_auto_lod_lod1_radius_px");
            if(!v.is_number())throw std::runtime_error(
                "gpu_3do_auto_lod_lod1_radius_px must be a number");
            rv->gpu_3do_auto_lod_lod1_radius_px=v.get<float>();
        }
        if(j.contains("gpu_3do_auto_lod_lod2_radius_px")) {
            auto const &v=j.at("gpu_3do_auto_lod_lod2_radius_px");
            if(!v.is_number())throw std::runtime_error(
                "gpu_3do_auto_lod_lod2_radius_px must be a number");
            rv->gpu_3do_auto_lod_lod2_radius_px=v.get<float>();
        }
        if(!std::isfinite(rv->gpu_3do_auto_lod_lod1_radius_px) ||
           !std::isfinite(rv->gpu_3do_auto_lod_lod2_radius_px) ||
           rv->gpu_3do_auto_lod_lod2_radius_px<1.0f ||
           rv->gpu_3do_auto_lod_lod1_radius_px>4096.0f ||
           rv->gpu_3do_auto_lod_lod1_radius_px<=
               rv->gpu_3do_auto_lod_lod2_radius_px)
            throw std::runtime_error(
                "Auto 3DO LOD radii must satisfy 1 <= LOD2 < LOD1 <= 4096");
        if(j.contains("gpu_3do_auto_lod_debug_mode")) {
            auto const &v=j.at("gpu_3do_auto_lod_debug_mode");
            if(!v.is_number_integer())throw std::runtime_error(
                "gpu_3do_auto_lod_debug_mode must be integer 0..3");
            int const n=v.get<int>();
            if(n<0 || n>3)throw std::runtime_error(
                "gpu_3do_auto_lod_debug_mode must be between 0 and 3");
            rv->gpu_3do_auto_lod_debug_mode=n;
        }
        if(j.contains("gpu_3do_auto_lod_generation_budget")) {
            auto const &v=j.at("gpu_3do_auto_lod_generation_budget");
            if(!v.is_number_integer())
                throw std::runtime_error(
                    "gpu_3do_auto_lod_generation_budget must be a nonnegative integer (0=unlimited)");
            int const n=v.get<int>();
            if(n<0)
                throw std::runtime_error(
                    "gpu_3do_auto_lod_generation_budget cannot be negative");
            rv->gpu_3do_auto_lod_generation_budget=n;
        }
        if(j.contains("gpu_3do_auto_lod_min_object_triangles")) {
            auto const &v=j.at("gpu_3do_auto_lod_min_object_triangles");
            if(!v.is_number_integer())throw std::runtime_error(
                "gpu_3do_auto_lod_min_object_triangles must be an integer 0..1000000");
            int const count=v.get<int>();
            if(count<0||count>1000000)throw std::runtime_error(
                "gpu_3do_auto_lod_min_object_triangles must be between 0 and 1000000");
            rv->gpu_3do_auto_lod_min_object_triangles=count;
        }
        if(j.contains("experimental_planar_thing_discovery")) {
            j.at("experimental_planar_thing_discovery").get_to(
                rv->experimental_planar_thing_discovery);
        }
        if(j.contains("enable_reflection_capture")) {
            j.at("enable_reflection_capture").get_to(
                rv->enable_reflection_capture);
        }
        if(j.contains("enable_reflection_probes")) {
            j.at("enable_reflection_probes").get_to(
                rv->enable_reflection_probes);
        }
        if(j.contains("debug_reflection_mode")) {
            auto const &v=j.at("debug_reflection_mode");
            if(!v.is_string())throw std::runtime_error(
                "debug_reflection_mode must be off, cube, hemi, or shared");
            rv->debug_reflection_mode=v.get<std::string>();
            if(rv->debug_reflection_mode!="off" &&
               rv->debug_reflection_mode!="cube" &&
               rv->debug_reflection_mode!="hemi" &&
               rv->debug_reflection_mode!="shared")
                throw std::runtime_error(
                    "debug_reflection_mode must be off, cube, hemi, or shared");
        }
        if(j.contains("reflection_capture_resolution")) {
            auto const &v=j.at("reflection_capture_resolution");
            if(!v.is_number_integer())
                throw std::runtime_error("reflection_capture_resolution must be an integer");
            rv->reflection_capture_resolution=v.get<int>();
        }
        if(rv->reflection_capture_resolution<32 ||
           rv->reflection_capture_resolution>1024)
            throw std::runtime_error("reflection_capture_resolution must be 32..1024");
        if(j.contains("reflection_capture_update_interval")) {
            auto const &v=j.at("reflection_capture_update_interval");
            if(!v.is_number())throw std::runtime_error(
                "reflection_capture_update_interval must be a number");
            rv->reflection_capture_update_interval=v.get<float>();
        }
        if(!std::isfinite(rv->reflection_capture_update_interval) ||
           rv->reflection_capture_update_interval<0.0f ||
           rv->reflection_capture_update_interval>60.0f)
            throw std::runtime_error(
                "reflection_capture_update_interval must be between 0 and 60 seconds");
        if(j.contains("envmap_capture_face_resolution")) {
            auto const &v=j.at("envmap_capture_face_resolution");
            if(!v.is_number_integer())throw std::runtime_error(
                "envmap_capture_face_resolution must be 32..1024 pixels");
            rv->envmap_capture_face_resolution=v.get<int>();
        }
        if(rv->envmap_capture_face_resolution<32 ||
           rv->envmap_capture_face_resolution>1024)
            throw std::runtime_error(
                "envmap_capture_face_resolution must be 32..1024 pixels");
        if(j.contains("reflection_probe_max_owners")) {
            auto const &v=j.at("reflection_probe_max_owners");
            if(!v.is_number_integer())throw std::runtime_error(
                "reflection_probe_max_owners must be an integer 1..16");
            int const value=v.get<int>();
            if(value<1 || value>16)throw std::runtime_error(
                "reflection_probe_max_owners must be between 1 and 16");
            rv->reflection_probe_max_owners=unsigned(value);
        }
        if(j.contains("reflection_probe_max_distance")) {
            auto const &v=j.at("reflection_probe_max_distance");
            if(!v.is_number())throw std::runtime_error(
                "reflection_probe_max_distance must be numeric (0 or 4..4096)");
            double const distance=v.get<double>();
            if(!std::isfinite(distance) || distance<0.0 || distance>4096.0 ||
               (distance>0.0 && distance<4.0))
                throw std::runtime_error(
                    "reflection_probe_max_distance must be 0 (unlimited) or between 4 and 4096");
            rv->reflection_probe_max_distance=static_cast<float>(distance);
        }
        if(j.contains("experimental_screen_space_reflections")) {
            j.at("experimental_screen_space_reflections").get_to(
                rv->experimental_screen_space_reflections);
        }
        if(j.contains("ssr_resolution_scale")) {
            auto const &v=j.at("ssr_resolution_scale");
            if(!v.is_number())throw std::runtime_error(
                "ssr_resolution_scale must be a number");
            rv->ssr_resolution_scale=v.get<float>();
        }
        if(j.contains("ssr_ray_steps")) {
            auto const &v=j.at("ssr_ray_steps");
            if(!v.is_number_integer())throw std::runtime_error(
                "ssr_ray_steps must be an integer 4..96");
            rv->ssr_ray_steps=v.get<int>();
        }
        if(j.contains("ssr_ray_thickness")) {
            auto const &v=j.at("ssr_ray_thickness");
            if(!v.is_number())throw std::runtime_error(
                "ssr_ray_thickness must be a number");
            rv->ssr_ray_thickness=v.get<float>();
        }
        if(j.contains("ssr_max_distance")) {
            auto const &v=j.at("ssr_max_distance");
            if(!v.is_number())throw std::runtime_error(
                "ssr_max_distance must be a number");
            rv->ssr_max_distance=v.get<float>();
        }
        if(!std::isfinite(rv->ssr_resolution_scale) ||
           rv->ssr_resolution_scale<0.125f ||
           rv->ssr_resolution_scale>1.0f ||
           rv->ssr_ray_steps<4 || rv->ssr_ray_steps>96 ||
           !std::isfinite(rv->ssr_ray_thickness) ||
           rv->ssr_ray_thickness<=0.0f || rv->ssr_ray_thickness>8.0f ||
           !std::isfinite(rv->ssr_max_distance) ||
           rv->ssr_max_distance<1.0f || rv->ssr_max_distance>2048.0f)
            throw std::runtime_error("Invalid SSR resolution, steps, thickness or distance");
        if(j.contains("enable_gpu_sprite_instancing")) {
            j.at("enable_gpu_sprite_instancing").get_to(
                rv->enable_gpu_sprite_instancing);
        }
        if(j.contains("experimental_procedural_sprite_quads")) {
            j.at("experimental_procedural_sprite_quads").get_to(
                rv->experimental_procedural_sprite_quads);
        }
        if(j.contains("experimental_gpu_3do_prepared_models")) {
            j.at("experimental_gpu_3do_prepared_models").get_to(rv->experimental_gpu_3do_prepared_models);
        }
        if(j.contains("experimental_gpu_3do_direct_model_draw")) {
            j.at("experimental_gpu_3do_direct_model_draw").get_to(rv->experimental_gpu_3do_direct_model_draw);
        }
        if(j.contains("experimental_gpu_3do_direct_model_audit")) {
            j.at("experimental_gpu_3do_direct_model_audit").get_to(rv->experimental_gpu_3do_direct_model_audit);
        }
        if(j.contains("experimental_gpu_3do_model_draw_memo")) {
            j.at("experimental_gpu_3do_model_draw_memo").get_to(
                rv->experimental_gpu_3do_model_draw_memo);
        }
        if(j.contains("experimental_gpu_3do_simd_backfaces")) {
            j.at("experimental_gpu_3do_simd_backfaces").get_to(
                rv->experimental_gpu_3do_simd_backfaces);
        }
        if(j.contains("experimental_gpu_3do_specialized_collection")) {
            j.at("experimental_gpu_3do_specialized_collection").get_to(
                rv->experimental_gpu_3do_specialized_collection);
        }
        if(j.contains("experimental_gpu_3do_compact_backfaces")) {
            j.at("experimental_gpu_3do_compact_backfaces").get_to(
                rv->experimental_gpu_3do_compact_backfaces);
        }
        if(j.contains("experimental_gpu_3do_whole_mesh_acceptance")) {
            j.at("experimental_gpu_3do_whole_mesh_acceptance").get_to(
                rv->experimental_gpu_3do_whole_mesh_acceptance);
        }
        if(j.contains("experimental_gpu_3do_shared_collection_layout")) {
            j.at("experimental_gpu_3do_shared_collection_layout").get_to(
                rv->experimental_gpu_3do_shared_collection_layout);
        }
        if(j.contains("experimental_gpu_3do_simple_opaque_shader")) {
            j.at("experimental_gpu_3do_simple_opaque_shader").get_to(
                rv->experimental_gpu_3do_simple_opaque_shader);
        }
        if(j.contains("experimental_gpu_3do_simple_alpha_shader")) {
            j.at("experimental_gpu_3do_simple_alpha_shader").get_to(
                rv->experimental_gpu_3do_simple_alpha_shader);
        }
        if(j.contains("experimental_gpu_3do_diffuse_only_shader")) {
            j.at("experimental_gpu_3do_diffuse_only_shader").get_to(
                rv->experimental_gpu_3do_diffuse_only_shader);
        }
        if(j.contains("experimental_gpu_3do_single_sector_ggx_shader")) {
            j.at("experimental_gpu_3do_single_sector_ggx_shader").get_to(
                rv->experimental_gpu_3do_single_sector_ggx_shader);
        }
        if(j.contains("experimental_half_sun_fast_normal_match")) {
            j.at("experimental_half_sun_fast_normal_match").get_to(
                rv->experimental_half_sun_fast_normal_match);
        }
        if(j.contains("experimental_opaque_shared_sun_projections")) {
            j.at("experimental_opaque_shared_sun_projections").get_to(
                rv->experimental_opaque_shared_sun_projections);
        }
        if(j.contains("experimental_opaque_composite_specialization")) {
            j.at("experimental_opaque_composite_specialization").get_to(
                rv->experimental_opaque_composite_specialization);
        }
        if(j.contains("experimental_gpu_world_simple_shaders")) {
            j.at("experimental_gpu_world_simple_shaders").get_to(
                rv->experimental_gpu_world_simple_shaders);
        }
        if(j.contains("experimental_gpu_3do_rigid_normals")) {
            j.at("experimental_gpu_3do_rigid_normals").get_to(
                rv->experimental_gpu_3do_rigid_normals);
        }
        if(j.contains("experimental_gpu_3do_unlit_shaders")) {
            j.at("experimental_gpu_3do_unlit_shaders").get_to(
                rv->experimental_gpu_3do_unlit_shaders);
        }
        if(j.contains("experimental_gpu_3do_alpha_instancing")) {
            j.at("experimental_gpu_3do_alpha_instancing").get_to(
                rv->experimental_gpu_3do_alpha_instancing);
        }
        if(j.contains("experimental_gpu_3do_buffered_instancing")) {
            j.at("experimental_gpu_3do_buffered_instancing").get_to(
                rv->experimental_gpu_3do_buffered_instancing);
        }
        if(j.contains("experimental_gpu_3do_material_instancing")) {
            j.at("experimental_gpu_3do_material_instancing").get_to(
                rv->experimental_gpu_3do_material_instancing);
        }
        if(j.contains("experimental_gpu_3do_indexed_instancing")) {
            j.at("experimental_gpu_3do_indexed_instancing").get_to(
                rv->experimental_gpu_3do_indexed_instancing);
        }
        if(j.contains("enable_gpu_3do_instancing")) {
            j.at("enable_gpu_3do_instancing").get_to(
                rv->enable_gpu_3do_instancing);
        }
        if(j.contains("experimental_multithreading")) {
            j.at("experimental_multithreading").get_to(
                rv->experimental_multithreading);
        }
        rv->experimental_reflection_capture_multithreading=rv->experimental_multithreading;
        if(j.contains("experimental_reflection_capture_multithreading")) {
            j.at("experimental_reflection_capture_multithreading").get_to(
                rv->experimental_reflection_capture_multithreading);
        }
        if(j.contains("experimental_reflection_capture_whole_mesh_acceptance")) {
            j.at("experimental_reflection_capture_whole_mesh_acceptance").get_to(
                rv->experimental_reflection_capture_whole_mesh_acceptance);
        }
        if(j.contains("experimental_reflection_capture_reuse_scratch")) {
            j.at("experimental_reflection_capture_reuse_scratch").get_to(
                rv->experimental_reflection_capture_reuse_scratch);
        }
        if(j.contains("experimental_reflection_capture_compact_visibility")) {
            j.at("experimental_reflection_capture_compact_visibility").get_to(
                rv->experimental_reflection_capture_compact_visibility);
        }
        if(j.contains("experimental_reflection_capture_prepared_batches")) {
            j.at("experimental_reflection_capture_prepared_batches").get_to(
                rv->experimental_reflection_capture_prepared_batches);
        }
        if(j.contains("experimental_reflection_capture_instancing")) {
            j.at("experimental_reflection_capture_instancing").get_to(
                rv->experimental_reflection_capture_instancing);
        }
        if(j.contains("experimental_reflection_material_discovery_memo")) {
            j.at("experimental_reflection_material_discovery_memo").get_to(
                rv->experimental_reflection_material_discovery_memo);
        }
        if(j.contains("experimental_reflection_shared_native_poses")) {
            j.at("experimental_reflection_shared_native_poses").get_to(
                rv->experimental_reflection_shared_native_poses);
        }
        if(j.contains("experimental_reflection_persistent_capture_buffers")) {
            j.at("experimental_reflection_persistent_capture_buffers").get_to(
                rv->experimental_reflection_persistent_capture_buffers);
        }
        if(j.contains("experimental_reflection_acquisition_direct_instances")) {
            j.at("experimental_reflection_acquisition_direct_instances").get_to(
                rv->experimental_reflection_acquisition_direct_instances);
        }
        if(j.contains("experimental_reflection_acquisition_memo")) {
            j.at("experimental_reflection_acquisition_memo").get_to(
                rv->experimental_reflection_acquisition_memo);
        }
        if(j.contains("experimental_render_worker_threads")) {
            auto const count=j.at("experimental_render_worker_threads").get<int>();
            rv->experimental_render_worker_threads=count<1?1:count>5?5:count;
        }
        if(j.contains("experimental_gpu_3do_parallel_weighted_schedule")) {
            j.at("experimental_gpu_3do_parallel_weighted_schedule").get_to(
                rv->experimental_gpu_3do_parallel_weighted_schedule);
        }
        if(j.contains("experimental_gpu_3do_parallel_compact_visibility")) {
            j.at("experimental_gpu_3do_parallel_compact_visibility").get_to(
                rv->experimental_gpu_3do_parallel_compact_visibility);
        }
        if(j.contains("experimental_half_res_fluid_sprites")) {
            j.at("experimental_half_res_fluid_sprites").get_to(
                rv->experimental_half_res_fluid_sprites);
        }
        if(j.contains("fluid_sprite_layer_budget")) {
            auto const &value=j.at("fluid_sprite_layer_budget");
            if(!value.is_number_integer()) {
                throw std::runtime_error(
                    "fluid_sprite_layer_budget must be an integer from 0 to 255");
            }
            int const budget=value.get<int>();
            if(budget<0 || budget>255) {
                throw std::runtime_error(
                    "fluid_sprite_layer_budget must be an integer from 0 to 255");
            }
            rv->fluid_sprite_layer_budget=static_cast<unsigned int>(budget);
        }
        if(j.contains("enable_saber_trails")) {
            j.at("enable_saber_trails").get_to(rv->enable_saber_trails);
        }
        if(j.contains("saber_trail_delay")) {
            auto const &value=j.at("saber_trail_delay");
            if(!value.is_number())
                throw std::runtime_error("saber_trail_delay must be a number");
            double const seconds=value.get<double>();
            if(!std::isfinite(seconds) || seconds<0.005 || seconds>0.25)
                throw std::runtime_error("saber_trail_delay must be between 0.005 and 0.25 seconds");
            rv->saber_trail_delay=static_cast<float>(seconds);
        }
        if(j.contains("enable_gpu_camera_hud")) {
            j.at("enable_gpu_camera_hud").get_to(rv->enable_gpu_camera_hud);
        }
        if(j.contains("camera_hud_depth_sort")) {
            j.at("camera_hud_depth_sort").get_to(rv->camera_hud_depth_sort);
        }
        // Retired toggles no longer override the single cache setting.
        // Warn explicitly so old configs don't silently switch modes.
        for(auto const *legacy:{
                "use_model_cache","use_sprite_cache","world_cache_preview",
                "mesh_revision_tracking","optimize_hud_uploads",
                "sun_dynamic_shadow_adaptive_resolution",
                "enable_sun_static_cache","sun_shadow_stable_projection_cache",
                "sun_shadow_instance_batches"}) {
            if(j.contains(legacy))
                LOG_WARNING("Deprecated jkgm.json option ignored: ",legacy,
                            " (GPU caching and established mesh/HUD/sun-shadow "
                            "optimizations now use their standard behavior)");
        }
        if(j.contains("enable_native_fallback")) {
            j.at("enable_native_fallback").get_to(rv->enable_native_fallback);
        }
        if(j.contains("enable_gpu_mat_warmup")) {
            j.at("enable_gpu_mat_warmup").get_to(rv->enable_gpu_mat_warmup);
        }
        if(j.contains("gpu_mat_preload") &&
           j.at("gpu_mat_preload").is_boolean() &&
           j.at("gpu_mat_preload").get<bool>()) {
            LOG_WARNING("gpu_mat_preload was removed after a native MAT uploader "
                        "crash during level loading; falling back to safe native warm-up");
        }
        if(j.contains("enable_spotlights")) {
            j.at("enable_spotlights").get_to(rv->enable_spotlights);
        }
        if(j.contains("enable_spotlight_shadows")) {
            j.at("enable_spotlight_shadows").get_to(rv->enable_spotlight_shadows);
        }
        if(j.contains("spotlight_shadow_resolution")) {
            auto const &v = j.at("spotlight_shadow_resolution");
            if(!v.is_number_integer()) {
                throw std::runtime_error(
                    "spotlight_shadow_resolution must be an integer between 64 and 1024");
            }
            auto const pixels = v.get<long long>();
            if(pixels < 64 || pixels > 1024) {
                throw std::runtime_error(
                    "spotlight_shadow_resolution must be between 64 and 1024");
            }
            rv->spotlight_shadow_resolution = static_cast<unsigned int>(pixels);
        }
        if(j.contains("spotlight_shadow_angle_bias_scale")) {
            auto const &v=j.at("spotlight_shadow_angle_bias_scale");
            if(!v.is_number())
                throw std::runtime_error(
                    "spotlight_shadow_angle_bias_scale must be numeric (0..2)");
            double const scale=v.get<double>();
            if(!std::isfinite(scale) || scale<0.0 || scale>2.0)
                throw std::runtime_error(
                    "spotlight_shadow_angle_bias_scale must be between 0 and 2");
            rv->spotlight_shadow_angle_bias_scale=static_cast<float>(scale);
        }
        if(j.contains("retain_hom_pixels")) {
            j.at("retain_hom_pixels").get_to(rv->retain_hom_pixels);
        }
        if(j.contains("enable_sun")) {
            j.at("enable_sun").get_to(rv->enable_sun);
        }
        if(j.contains("enable_sun_shadows")) {
            j.at("enable_sun_shadows").get_to(rv->enable_sun_shadows);
        }
        if(j.contains("experimental_sun_caustics")) {
            j.at("experimental_sun_caustics").get_to(rv->experimental_sun_caustics);
        }
        if(j.contains("experimental_sun_sky_aperture")) {
            j.at("experimental_sun_sky_aperture").get_to(
                rv->experimental_sun_sky_aperture);
        }
        if(j.contains("experimental_sun_sky_caster_pruning")) {
            j.at("experimental_sun_sky_caster_pruning").get_to(
                rv->experimental_sun_sky_caster_pruning);
        }
        if(j.contains("sun_shadow_update_interval")) {
            auto const &v=j.at("sun_shadow_update_interval");
            if(!v.is_number())
                throw std::runtime_error(
                    "sun_shadow_update_interval must be numeric (0..2 seconds)");
            double const seconds=v.get<double>();
            if(!std::isfinite(seconds) || seconds<0.0 || seconds>2.0)
                throw std::runtime_error(
                    "sun_shadow_update_interval must be between 0 and 2 seconds");
            rv->sun_shadow_update_interval=seconds;
        }
        if(j.contains("enable_sprite_shadows")) {
            j.at("enable_sprite_shadows").get_to(rv->enable_sprite_shadows);
        }
        if(j.contains("enable_sun_dynamic_shadows")) {
            j.at("enable_sun_dynamic_shadows").get_to(rv->enable_sun_dynamic_shadows);
        }
        bool const has_sun_cull_back=j.contains("sun_shadow_cull_back_faces");
        bool const has_sun_cull_front=j.contains("sun_shadow_cull_front_faces");
        if(has_sun_cull_back) {
            j.at("sun_shadow_cull_back_faces").get_to(rv->sun_shadow_cull_back_faces);
        }
        if(has_sun_cull_front) {
            j.at("sun_shadow_cull_front_faces").get_to(rv->sun_shadow_cull_front_faces);
        }
        // Back-culling-only legacy configurations must continue to work now
        // that the front-face default is enabled. Explicitly setting both
        // switches still takes priority (false/false = two-sided).
        if(has_sun_cull_back && !has_sun_cull_front &&
           rv->sun_shadow_cull_back_faces)
            rv->sun_shadow_cull_front_faces=false;
        if(rv->sun_shadow_cull_back_faces && rv->sun_shadow_cull_front_faces)
            throw std::runtime_error("sun_shadow_cull_back_faces and sun_shadow_cull_front_faces cannot both be true");
        if(j.contains("sun_dynamic_shadow_resolution")) {
            auto const &v=j.at("sun_dynamic_shadow_resolution");
            if(!v.is_number_integer())
                throw std::runtime_error(
                    "sun_dynamic_shadow_resolution must be an integer between 64 and 1024");
            auto const pixels=v.get<long long>();
            if(pixels<64 || pixels>1024)
                throw std::runtime_error(
                    "sun_dynamic_shadow_resolution must be between 64 and 1024");
            rv->sun_dynamic_shadow_resolution=static_cast<unsigned int>(pixels);
        }
        if(j.contains("sun_dynamic_shadow_pcf_radius")) {
            auto const &v=j.at("sun_dynamic_shadow_pcf_radius");
            if(!v.is_number())
                throw std::runtime_error(
                    "sun_dynamic_shadow_pcf_radius must be numeric (0..2)");
            double const radius=v.get<double>();
            if(!std::isfinite(radius) || radius<0.0 || radius>2.0)
                throw std::runtime_error(
                    "sun_dynamic_shadow_pcf_radius must be between 0 and 2");
            rv->sun_dynamic_shadow_pcf_radius=static_cast<float>(radius);
        }
        if(j.contains("sun_shadow_receiver_bias_scale")) {
            auto const &value=j.at("sun_shadow_receiver_bias_scale");
            if(!value.is_number())
                throw std::runtime_error("sun_shadow_receiver_bias_scale must be numeric (0..2)");
            double const factor=value.get<double>();
            if(!std::isfinite(factor) || factor<0.0 || factor>2.0)
                throw std::runtime_error("sun_shadow_receiver_bias_scale must be between 0 and 2");
            rv->sun_shadow_receiver_bias_scale=static_cast<float>(factor);
        }
        if(j.contains("sun_shadow_caster_bias_scale")) {
            auto const &value=j.at("sun_shadow_caster_bias_scale");
            if(!value.is_number())
                throw std::runtime_error("sun_shadow_caster_bias_scale must be numeric (0..2)");
            double const factor=value.get<double>();
            if(!std::isfinite(factor) || factor<0.0 || factor>2.0)
                throw std::runtime_error("sun_shadow_caster_bias_scale must be between 0 and 2");
            rv->sun_shadow_caster_bias_scale=static_cast<float>(factor);
        }
        if(j.contains("sun_shadow_near_distance")) {
            auto const &v=j.at("sun_shadow_near_distance");
            if(!v.is_number())
                throw std::runtime_error("sun_shadow_near_distance must be numeric (2..128)");
            double const distance=v.get<double>();
            if(!std::isfinite(distance) || distance<2.0 || distance>128.0)
                throw std::runtime_error("sun_shadow_near_distance must be between 2 and 128");
            rv->sun_shadow_near_distance=static_cast<float>(distance);
        }
        if(j.contains("sun_shadow_far_distance")) {
            auto const &v=j.at("sun_shadow_far_distance");
            if(!v.is_number())
                throw std::runtime_error("sun_shadow_far_distance must be numeric (4..512)");
            double const distance=v.get<double>();
            if(!std::isfinite(distance) || distance<4.0 || distance>512.0)
                throw std::runtime_error("sun_shadow_far_distance must be between 4 and 512");
            rv->sun_shadow_far_distance=static_cast<float>(distance);
        }
        if(rv->sun_shadow_far_distance<=rv->sun_shadow_near_distance)
            throw std::runtime_error("sun_shadow_far_distance must exceed sun_shadow_near_distance");
        if(j.contains("sun_max_distance")) {
            auto const &v=j.at("sun_max_distance");
            if(!v.is_number())
                throw std::runtime_error("sun_max_distance must be numeric (0 or 4..512)");
            double const distance=v.get<double>();
            if(!std::isfinite(distance) || distance<0.0 || distance>512.0 ||
               (distance>0.0 && distance<4.0))
                throw std::runtime_error("sun_max_distance must be 0 (unlimited) or between 4 and 512");
            rv->sun_max_distance=static_cast<float>(distance);
        }
        if(rv->sun_max_distance>0.0f &&
           rv->sun_max_distance<=rv->sun_shadow_near_distance)
            throw std::runtime_error("sun_max_distance must exceed sun_shadow_near_distance");
        if(j.contains("sun_shadow_resolution")) {
            auto const &v = j.at("sun_shadow_resolution");
            if(!v.is_number_integer()) {
                throw std::runtime_error(
                    "sun_shadow_resolution must be an integer between 64 and 4096");
            }
            auto const pixels = v.get<long long>();
            if(pixels < 64 || pixels > 4096) {
                throw std::runtime_error(
                    "sun_shadow_resolution must be between 64 and 4096");
            }
            rv->sun_shadow_resolution = static_cast<unsigned int>(pixels);
        }
        if(j.contains("sun_shadow_far_resolution")) {
            auto const &v=j.at("sun_shadow_far_resolution");
            if(!v.is_number_integer())
                throw std::runtime_error(
                    "sun_shadow_far_resolution must be 0 or an integer from 64 to 4096");
            auto const pixels=v.get<long long>();
            if(pixels!=0 && (pixels<64 || pixels>4096))
                throw std::runtime_error(
                    "sun_shadow_far_resolution must be 0 or between 64 and 4096");
            rv->sun_shadow_far_resolution=static_cast<unsigned int>(pixels);
        }
        auto parse_sun_pcf_radius=[&](char const *name,float &out) {
            if(!j.contains(name))return;
            auto const &v=j.at(name);
            if(!v.is_number())
                throw std::runtime_error(std::string(name)+
                                         " must be numeric (0..4)");
            double const radius=v.get<double>();
            if(!std::isfinite(radius) || radius<0.0 || radius>4.0)
                throw std::runtime_error(std::string(name)+
                                         " must be between 0 and 4");
            out=static_cast<float>(radius);
        };
        parse_sun_pcf_radius("sun_shadow_near_pcf_radius",
                             rv->sun_shadow_near_pcf_radius);
        parse_sun_pcf_radius("sun_shadow_far_pcf_radius",
                             rv->sun_shadow_far_pcf_radius);
        auto parse_sun_intensity_pcf=[&](char const *name,float &out,
                                         float min_value,float max_value) {
            if(!j.contains(name))return;
            auto const &v=j.at(name);
            if(!v.is_number())
                throw std::runtime_error(std::string(name)+" must be numeric");
            double const n=v.get<double>();
            if(!std::isfinite(n) || n<min_value || n>max_value)
                throw std::runtime_error(std::string(name)+
                                         " must be within its documented range");
            out=static_cast<float>(n);
        };
        parse_sun_intensity_pcf("experimental_sun_pcf_intensity_softness",
                                rv->experimental_sun_pcf_intensity_softness,
                                0.0f,2.0f);
        parse_sun_intensity_pcf("experimental_sun_pcf_intensity_reference",
                                rv->experimental_sun_pcf_intensity_reference,
                                0.05f,16.0f);
        // Old packs may still ship enable_sprite_decals. Prefer the new
        // enable_decals when both keys are supplied.
        if(j.contains("enable_decals")) {
            j.at("enable_decals").get_to(rv->enable_decals);
        }
        else if(j.contains("enable_sprite_decals")) {
            j.at("enable_sprite_decals").get_to(rv->enable_decals);
        }
        if(j.contains("enable_mesh_collision")) {
            j.at("enable_mesh_collision").get_to(rv->enable_mesh_collision);
        }
        if(j.contains("use_vanilla_renderer")) {
            j.at("use_vanilla_renderer").get_to(rv->use_vanilla_renderer);
        }

        if(j.contains("data_path")) {
            j.at("data_path").get_to(rv->data_path);
        }

        if(j.contains("log_path")) {
            auto const &em = j["log_path"];
            if(!em.is_null()) {
                rv->log_path = em;
            }
        }

        if(j.contains("experimental_texture_compression_bc1"))
            j.at("experimental_texture_compression_bc1").get_to(
                rv->experimental_texture_compression_bc1);
        if(j.contains("experimental_native_texture_compression_bc1"))
            j.at("experimental_native_texture_compression_bc1").get_to(
                rv->experimental_native_texture_compression_bc1);
        if(j.contains("experimental_texture_compression_bc3"))
            j.at("experimental_texture_compression_bc3").get_to(
                rv->experimental_texture_compression_bc3);
        if(j.contains("experimental_native_texture_compression_bc3"))
            j.at("experimental_native_texture_compression_bc3").get_to(
                rv->experimental_native_texture_compression_bc3);
        if(j.contains("experimental_native_texture_deduplication"))
            j.at("experimental_native_texture_deduplication").get_to(
                rv->experimental_native_texture_deduplication);
        if(j.contains("vram_texture_preload_size")) {
            j.at("vram_texture_preload_size").get_to(rv->vram_texture_preload_size);
        }
    }
    catch(std::exception const &e) {
        LOG_WARNING("Failed to load configuration file: ", e.what());
        report_warning_message(
            str(fmt("JkGfxMod could not load the jkgm.json configuration file. This session "
                    "will use the default options.\n\nDetails: ",
                    e.what())));
    }

    return rv;
}
