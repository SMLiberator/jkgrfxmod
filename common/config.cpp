#include <limits>
#include <algorithm>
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

        if(j.contains("enable_post")) {
            j.at("enable_post").get_to(rv->enable_post);
        }
        if(j.contains("enable_color_grading")) {
            j.at("enable_color_grading").get_to(rv->enable_color_grading);
        }
        if(j.contains("experimental_bloom_optimization"))
            j.at("experimental_bloom_optimization").get_to(rv->experimental_bloom_optimization);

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
        if(j.contains("experimental_sector_crossing_mode")) {
            j.at("experimental_sector_crossing_mode").get_to(
                rv->experimental_sector_crossing_mode);
            if(rv->experimental_sector_crossing_mode<0 ||
               rv->experimental_sector_crossing_mode>2)
                rv->experimental_sector_crossing_mode=-1;
            if(rv->experimental_sector_crossing_mode>=0)
                rv->experimental_sector_crossing_vertex=
                    rv->experimental_sector_crossing_mode!=0;
        }
        if(j.contains("experimental_sector_crossing_blend_width")) {
            j.at("experimental_sector_crossing_blend_width").get_to(
                rv->experimental_sector_crossing_blend_width);
            auto &width=rv->experimental_sector_crossing_blend_width;
            if(!std::isfinite(width)||width<0.0001f||width>10.0f)
                width=0.05f;
        }
        if(j.contains("enable_ssao")) {
            j.at("enable_ssao").get_to(rv->enable_ssao);
        }
                
        if(j.contains("enable_parallax")) {
            j.at("enable_parallax").get_to(rv->enable_parallax);
        }

        if(j.contains("enable_texture_mipmaps")) {
            j.at("enable_texture_mipmaps").get_to(rv->enable_texture_mipmaps);
        }
        if(j.contains("texture_mip_bias")) {
            j.at("texture_mip_bias").get_to(rv->texture_mip_bias);
            auto &bias=rv->texture_mip_bias;
            if(!std::isfinite(bias))bias=0.0f;
            bias=bias<-4.0f?-4.0f:bias>4.0f?4.0f:bias;
        }
        if(j.contains("normal_map_mip_bias")) {
            j.at("normal_map_mip_bias").get_to(rv->normal_map_mip_bias);
            auto &bias=rv->normal_map_mip_bias;
            if(!std::isfinite(bias))bias=0.0f;
            bias=bias<-4.0f?-4.0f:bias>4.0f?4.0f:bias;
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
        if(j.contains("experimental_compute_ssbo_probe")) {
            j.at("experimental_compute_ssbo_probe").get_to(rv->experimental_compute_ssbo_probe);
        }
        if(j.contains("experimental_gpu_opaque_group_mdi")) {
            j.at("experimental_gpu_opaque_group_mdi").get_to(rv->experimental_gpu_opaque_group_mdi);
        }
        if(j.contains("experimental_gpu_opaque_group_plane_cache")) {
            j.at("experimental_gpu_opaque_group_plane_cache").get_to(rv->experimental_gpu_opaque_group_plane_cache);
        }
        if(j.contains("experimental_gpu_opaque_group_sparse_upload")) {
            j.at("experimental_gpu_opaque_group_sparse_upload").get_to(rv->experimental_gpu_opaque_group_sparse_upload);
        }
        if(j.contains("experimental_gpu_opaque_group_tiled_compaction")) {
            j.at("experimental_gpu_opaque_group_tiled_compaction").get_to(rv->experimental_gpu_opaque_group_tiled_compaction);
        }
        if(j.contains("experimental_gpu_group_verify_output")) {
            j.at("experimental_gpu_group_verify_output").get_to(rv->experimental_gpu_group_verify_output);
        }
        if(j.contains("experimental_gpu_opaque_groups")) {
            j.at("experimental_gpu_opaque_groups").get_to(rv->experimental_gpu_opaque_groups);
        }
        if(j.contains("experimental_gpu_indirect_draw")) {
            j.at("experimental_gpu_indirect_draw").get_to(rv->experimental_gpu_indirect_draw);
        }
        if(j.contains("experimental_gpu_geometry_pool")) {
            j.at("experimental_gpu_geometry_pool").get_to(rv->experimental_gpu_geometry_pool);
        }
        if(j.contains("experimental_gpu_visibility_audit")) {
            auto const &v=j.at("experimental_gpu_visibility_audit");
            if(!v.is_number_integer())
                throw std::runtime_error("experimental_gpu_visibility_audit must be an integer 0..6");
            auto const n=v.get<int64_t>();
            if(n<0 || n>6)
                throw std::runtime_error("experimental_gpu_visibility_audit must be an integer 0..6");
            rv->experimental_gpu_visibility_audit=int(n);
        }
        if(j.contains("experimental_hiz_mode")) {
            auto const &v=j.at("experimental_hiz_mode");
            if(!v.is_number_integer())
                throw std::runtime_error("experimental_hiz_mode must be 0, 1, 2 or 3");
            auto const n=v.get<int64_t>();
            if(n<0 || n>3)
                throw std::runtime_error("experimental_hiz_mode must be 0, 1, 2 or 3");
            rv->experimental_hiz_mode=int(n);
        }
        if(j.contains("experimental_hiz_main_divisor")) {
            auto const &v=j.at("experimental_hiz_main_divisor");
            if(!v.is_number_integer())
                throw std::runtime_error("experimental_hiz_main_divisor must be 1, 2 or 4");
            auto const n=v.get<int64_t>();
            if(n!=1 && n!=2 && n!=4)
                throw std::runtime_error("experimental_hiz_main_divisor must be 1, 2 or 4");
            rv->experimental_hiz_main_divisor=int(n);
        }
        if(j.contains("experimental_gpu_reflection_groups")) {
            j.at("experimental_gpu_reflection_groups").get_to(rv->experimental_gpu_reflection_groups);
        }
        if(j.contains("experimental_gpu_reflection_frustum")) {
            j.at("experimental_gpu_reflection_frustum").get_to(rv->experimental_gpu_reflection_frustum);
        }
        if(j.contains("experimental_gpu_reflection_radial")) {
            j.at("experimental_gpu_reflection_radial").get_to(rv->experimental_gpu_reflection_radial);
        }
        if(j.contains("experimental_gpu_reflection_plan_cache")) {
            j.at("experimental_gpu_reflection_plan_cache").get_to(rv->experimental_gpu_reflection_plan_cache);
        }
        if(j.contains("experimental_gpu_reflection_cpu_list")) {
            j.at("experimental_gpu_reflection_cpu_list").get_to(rv->experimental_gpu_reflection_cpu_list);
        }
        if(j.contains("experimental_reflection_ssbo_large_batches")) {
            j.at("experimental_reflection_ssbo_large_batches").get_to(rv->experimental_reflection_ssbo_large_batches);
        }
        if(j.contains("experimental_ssbo_instance_buffer")) {
            j.at("experimental_ssbo_instance_buffer").get_to(rv->experimental_ssbo_instance_buffer);
        }
        if(j.contains("experimental_persistent_instance_buffer")) {
            j.at("experimental_persistent_instance_buffer").get_to(rv->experimental_persistent_instance_buffer);
        }
        if(j.contains("experimental_gl_version")) {
            auto const &v=j.at("experimental_gl_version");
            if(!v.is_number_integer())
                throw std::runtime_error("experimental_gl_version must be 0, 33, 43, 44, 45 or 46");
            auto const n=v.get<int64_t>();
            if(n!=0 && n!=33 && (n<43 || n>46))
                throw std::runtime_error("experimental_gl_version must be 0, 33, 43, 44, 45 or 46");
            rv->experimental_gl_version=int(n);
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
        if(j.contains("experimental_articulated_3do_cached_pose"))
            j.at("experimental_articulated_3do_cached_pose").get_to(rv->experimental_articulated_3do_cached_pose);
        if(j.contains("experimental_articulated_3do_persistent_palette"))
            j.at("experimental_articulated_3do_persistent_palette").get_to(rv->experimental_articulated_3do_persistent_palette);
        if(j.contains("experimental_articulated_3do_alpha_mdi"))
            j.at("experimental_articulated_3do_alpha_mdi").get_to(rv->experimental_articulated_3do_alpha_mdi);
        if(j.contains("experimental_articulated_3do_alpha_batching"))
            j.at("experimental_articulated_3do_alpha_batching").get_to(rv->experimental_articulated_3do_alpha_batching);
        if(j.contains("experimental_gpu_alpha_group_unanchored_commutative"))
            j.at("experimental_gpu_alpha_group_unanchored_commutative").get_to(rv->experimental_gpu_alpha_group_unanchored_commutative);
        if(j.contains("experimental_alpha_instanced_sun_ggx"))
            j.at("experimental_alpha_instanced_sun_ggx").get_to(rv->experimental_alpha_instanced_sun_ggx);
        if(j.contains("experimental_gpu_alpha_group_reuse_depths"))
            j.at("experimental_gpu_alpha_group_reuse_depths").get_to(rv->experimental_gpu_alpha_group_reuse_depths);
        if(j.contains("experimental_gpu_alpha_group_depth_partitions"))
            j.at("experimental_gpu_alpha_group_depth_partitions").get_to(rv->experimental_gpu_alpha_group_depth_partitions);
        if(j.contains("experimental_gpu_alpha_group_mixed_runs"))
            j.at("experimental_gpu_alpha_group_mixed_runs").get_to(rv->experimental_gpu_alpha_group_mixed_runs);
        if(j.contains("experimental_gpu_alpha_group_separate_ring"))
            j.at("experimental_gpu_alpha_group_separate_ring").get_to(rv->experimental_gpu_alpha_group_separate_ring);
        if(j.contains("experimental_gpu_alpha_groups"))
            j.at("experimental_gpu_alpha_groups").get_to(rv->experimental_gpu_alpha_groups);
        if(j.contains("experimental_order_independent_alpha_ssbo"))
            j.at("experimental_order_independent_alpha_ssbo").get_to(rv->experimental_order_independent_alpha_ssbo);
        if(j.contains("experimental_order_independent_alpha_buckets"))
            j.at("experimental_order_independent_alpha_buckets").get_to(rv->experimental_order_independent_alpha_buckets);
        if(j.contains("experimental_order_independent_alpha"))
            j.at("experimental_order_independent_alpha").get_to(rv->experimental_order_independent_alpha);
        if(j.contains("experimental_transparency_debug_mode")) {
            auto const &mode=j.at("experimental_transparency_debug_mode");
            if(!mode.is_number_integer())throw std::runtime_error(
                "experimental_transparency_debug_mode must be an integer from 0 to 3");
            int const value=mode.get<int>();
            if(value<0 || value>3)throw std::runtime_error(
                "experimental_transparency_debug_mode must be an integer from 0 to 3");
            rv->experimental_transparency_debug_mode=value;
        }
        if(j.contains("experimental_3do_animation_fps_limit"))
            j.at("experimental_3do_animation_fps_limit").get_to(rv->experimental_3do_animation_fps_limit);
        if(j.contains("experimental_3do_animation_early_submit"))
            j.at("experimental_3do_animation_early_submit").get_to(rv->experimental_3do_animation_early_submit);
        if(j.contains("experimental_articulated_3do_cached_pose_verify"))
            j.at("experimental_articulated_3do_cached_pose_verify").get_to(rv->experimental_articulated_3do_cached_pose_verify);
        if(j.contains("experimental_articulated_3do_mutation_audit"))
            j.at("experimental_articulated_3do_mutation_audit").get_to(rv->experimental_articulated_3do_mutation_audit);
        if(j.contains("experimental_articulated_3do_local_pose"))
            j.at("experimental_articulated_3do_local_pose").get_to(rv->experimental_articulated_3do_local_pose);
        if(j.contains("experimental_articulated_3do_direct"))
            j.at("experimental_articulated_3do_direct").get_to(rv->experimental_articulated_3do_direct);
        if(j.contains("experimental_articulated_3do_whole_model"))
            j.at("experimental_articulated_3do_whole_model").get_to(rv->experimental_articulated_3do_whole_model);
        if(j.contains("experimental_articulated_3do_fast_queue"))
            j.at("experimental_articulated_3do_fast_queue").get_to(rv->experimental_articulated_3do_fast_queue);
        if(j.contains("experimental_articulated_3do"))
            j.at("experimental_articulated_3do").get_to(rv->experimental_articulated_3do);
        if(j.contains("profile_articulated_3do"))
            j.at("profile_articulated_3do").get_to(rv->profile_articulated_3do);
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
        if(j.contains("experimental_cog_thing_in_view_fast")) {
            j.at("experimental_cog_thing_in_view_fast").get_to(rv->experimental_cog_thing_in_view_fast);
        }
        if(j.contains("experimental_collision_sector_scan")) {
            j.at("experimental_collision_sector_scan").get_to(rv->experimental_collision_sector_scan);
        }
        if(j.contains("fast_sector_mode")) {
            j.at("fast_sector_mode").get_to(rv->fast_sector_mode);
        } else if(j.contains("experimental_native_sector_visibility_mode")) {
            j.at("experimental_native_sector_visibility_mode").get_to(rv->fast_sector_mode);
            if(rv->fast_sector_mode==3) {
                LOG_WARNING("Legacy connectivity-only sector mode retired; using fast_sector_mode=1");
                rv->fast_sector_mode=1;
            }
        }
        if(rv->fast_sector_mode<0 || rv->fast_sector_mode>2) {
            LOG_WARNING("Invalid fast_sector_mode; using native mode 0");
            rv->fast_sector_mode=0;
        }
        if(j.contains("experimental_native_visibility_prepared_frustum")) {
            j.at("experimental_native_visibility_prepared_frustum").get_to(rv->experimental_native_visibility_prepared_frustum);
        }
        if(j.contains("experimental_native_visibility_profiling")) {
            j.at("experimental_native_visibility_profiling").get_to(
                rv->experimental_native_visibility_profiling);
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
        if(j.contains("profile_renderer_verbose")) {
            j.at("profile_renderer_verbose").get_to(rv->profile_renderer_verbose);
        }
        if(j.contains("profile_audio")) {
            j.at("profile_audio").get_to(rv->profile_audio);
        }
        if(j.contains("use_gpu_cache")) {
            j.at("use_gpu_cache").get_to(rv->use_gpu_cache);
        }
        if(j.contains("experimental_3do_occlusion_culling")) {
            j.at("experimental_3do_occlusion_culling").get_to(
                rv->experimental_3do_occlusion_culling);
        }
        if(j.contains("experimental_3do_occlusion_backend")) {
            auto const &v=j.at("experimental_3do_occlusion_backend");
            if(!v.is_number_integer())
                throw std::runtime_error("experimental_3do_occlusion_backend must be 0 or 1");
            auto const n=v.get<int64_t>();
            if(n<0 || n>1)
                throw std::runtime_error("experimental_3do_occlusion_backend must be 0 or 1");
            rv->experimental_3do_occlusion_backend=int(n);
        }
        if(j.contains("experimental_hiz_thing_persistent_readback"))
            j.at("experimental_hiz_thing_persistent_readback").get_to(rv->experimental_hiz_thing_persistent_readback);
        if(j.contains("experimental_hiz_thing_timestamps"))
            j.at("experimental_hiz_thing_timestamps").get_to(rv->experimental_hiz_thing_timestamps);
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
        if(j.contains("experimental_impostors"))
            j.at("experimental_impostors").get_to(rv->experimental_impostors);
        auto impostor_integer=[&](char const *key,int &out,int low,int high) {
            if(!j.contains(key))return;
            auto const &v=j.at(key);
            if(!v.is_number_integer())
                throw std::runtime_error(std::string(key)+" must be an integer");
            int const n=v.get<int>();
            if(n<low || n>high)
                throw std::runtime_error(std::string(key)+" out of range");
            out=n;
        };
        auto impostor_float=[&](char const *key,float &out,float low,float high) {
            if(!j.contains(key))return;
            auto const &v=j.at(key);
            if(!v.is_number())
                throw std::runtime_error(std::string(key)+" must be a number");
            float const n=v.get<float>();
            if(!std::isfinite(n) || n<low || n>high)
                throw std::runtime_error(std::string(key)+" out of range");
            out=n;
        };
        if(j.contains("experimental_baked_3do"))
            j.at("experimental_baked_3do").get_to(rv->experimental_baked_3do);
        if(j.contains("experimental_reflection_baked_3do"))
            j.at("experimental_reflection_baked_3do").get_to(rv->experimental_reflection_baked_3do);
        if(j.contains("debug_3do_preparation"))
            j.at("debug_3do_preparation").get_to(rv->debug_3do_preparation);
        if(j.contains("impostor_debug_mode")) {
            auto const &v=j.at("impostor_debug_mode");
            if(v.is_boolean())rv->impostor_debug_mode=v.get<bool>()?1:0;
            else if(v.is_number_integer() && v.get<int>()>=0 && v.get<int>()<=7)
                rv->impostor_debug_mode=v.get<int>();
            else throw std::runtime_error("impostor_debug_mode must be an integer from 0 to 7 (or a legacy boolean)");
        }
        if(j.contains("impostor_whole_model"))
            j.at("impostor_whole_model").get_to(rv->impostor_whole_model);
        if(j.contains("impostor_early_model"))
            j.at("impostor_early_model").get_to(rv->impostor_early_model);
        if(j.contains("impostor_sun_shadows"))
            j.at("impostor_sun_shadows").get_to(rv->impostor_sun_shadows);
        if(j.contains("impostor_instancing"))
            j.at("impostor_instancing").get_to(rv->impostor_instancing);
        if(j.contains("impostor_reuse_depth_samples"))
            j.at("impostor_reuse_depth_samples").get_to(rv->impostor_reuse_depth_samples);
        if(j.contains("impostor_binary_alpha_specialization"))
            j.at("impostor_binary_alpha_specialization").get_to(rv->impostor_binary_alpha_specialization);
        if(j.contains("impostor_nonemissive_specialization"))
            j.at("impostor_nonemissive_specialization").get_to(rv->impostor_nonemissive_specialization);
        if(j.contains("experimental_impostor_shader"))
            j.at("experimental_impostor_shader").get_to(rv->experimental_impostor_shader);
        if(j.contains("experimental_impostor_base_instance"))
            j.at("experimental_impostor_base_instance").get_to(rv->experimental_impostor_base_instance);
        impostor_float("impostor_view_weight_cutoff",rv->impostor_view_weight_cutoff,0.0f,0.2f);
        if(j.contains("impostor_reuse_billboard_preparation"))
            j.at("impostor_reuse_billboard_preparation").get_to(rv->impostor_reuse_billboard_preparation);
        if(j.contains("impostor_depth_sorting"))
            j.at("impostor_depth_sorting").get_to(rv->impostor_depth_sorting);
        impostor_float("impostor_depth_bias",rv->impostor_depth_bias,-1.0f,1.0f);
        if(j.contains("impostor_view_interpolation"))
            j.at("impostor_view_interpolation").get_to(rv->impostor_view_interpolation);
        if(j.contains("impostor_depth_parallax"))
            j.at("impostor_depth_parallax").get_to(rv->impostor_depth_parallax);
        if(j.contains("impostor_depth_interpolation"))
            j.at("impostor_depth_interpolation").get_to(rv->impostor_depth_interpolation);
        if(j.contains("impostor_normal_reprojection"))
            j.at("impostor_normal_reprojection").get_to(rv->impostor_normal_reprojection);
        if(j.contains("impostor_parallax_validation"))
            j.at("impostor_parallax_validation").get_to(rv->impostor_parallax_validation);
        if(j.contains("impostor_parallax_refinement"))
            j.at("impostor_parallax_refinement").get_to(rv->impostor_parallax_refinement);
        if(j.contains("impostor_parallax_hole_filling")) {
            auto const &v=j.at("impostor_parallax_hole_filling");
            if(!v.is_number_integer() || v.get<int>()<0 || v.get<int>()>4)
                throw std::runtime_error("impostor_parallax_hole_filling must be an integer from 0 to 4");
            rv->impostor_parallax_hole_filling=v.get<int>();
        }
        if(j.contains("impostor_parallax_coverage_recovery"))
            j.at("impostor_parallax_coverage_recovery").get_to(rv->impostor_parallax_coverage_recovery);
        if(j.contains("impostor_perspective_correction"))
            j.at("impostor_perspective_correction").get_to(rv->impostor_perspective_correction);
        if(j.contains("impostor_depth_weighting"))
            j.at("impostor_depth_weighting").get_to(rv->impostor_depth_weighting);
        if(j.contains("impostor_fragment_depth"))
            j.at("impostor_fragment_depth").get_to(rv->impostor_fragment_depth);
        if(j.contains("impostor_shading"))
            j.at("impostor_shading").get_to(rv->impostor_shading);
        if(j.contains("impostor_compact_albedo"))
            j.at("impostor_compact_albedo").get_to(rv->impostor_compact_albedo);
        if(j.contains("impostor_compact_surface"))
            j.at("impostor_compact_surface").get_to(rv->impostor_compact_surface);
        if(j.contains("impostor_upper_hemisphere"))
            j.at("impostor_upper_hemisphere").get_to(rv->impostor_upper_hemisphere);
        impostor_integer("impostor_cache_budget_mib",rv->impostor_cache_budget_mib,1,2048);
        impostor_integer("impostor_min_mesh_triangles",rv->impostor_min_mesh_triangles,1,1000000);
        impostor_integer("impostor_atlas_views",rv->impostor_atlas_views,2,16);
        impostor_float("impostor_alpha_threshold",rv->impostor_alpha_threshold,0.01f,1.0f);
        if(j.contains("impostor_adaptive_rectangles"))j.at("impostor_adaptive_rectangles").get_to(rv->impostor_adaptive_rectangles);
        impostor_integer("impostor_crop_padding",rv->impostor_crop_padding,0,8);
        impostor_integer("impostor_refinement_iterations",rv->impostor_refinement_iterations,1,8);
        impostor_float("impostor_validation_tolerance",rv->impostor_validation_tolerance,0.0f,8.0f);
        impostor_float("impostor_billboard_padding",rv->impostor_billboard_padding,0.0f,16.0f);
        if(j.contains("impostor_fold_aware"))j.at("impostor_fold_aware").get_to(rv->impostor_fold_aware);
        if(j.contains("impostor_projected_aabb_bounds"))j.at("impostor_projected_aabb_bounds").get_to(rv->impostor_projected_aabb_bounds);
        impostor_integer("impostor_captures_per_frame",rv->impostor_captures_per_frame,1,64);
        impostor_integer("impostor_standard_resolution",rv->impostor_standard_resolution,1,4096);
        impostor_integer("impostor_max_resolution",rv->impostor_max_resolution,16,512);
        impostor_float("impostor_screen_size",rv->impostor_screen_size,1.0f,4096.0f);
        impostor_float("lod_bias",rv->lod_bias,0.0f,(std::numeric_limits<float>::max)());
        impostor_float("impostor_transition_time",rv->impostor_transition_time,0.0f,10.0f);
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
                "debug_reflection_mode must be off, cube, or shared");
            rv->debug_reflection_mode=v.get<std::string>();
            if(rv->debug_reflection_mode!="off" &&
               rv->debug_reflection_mode!="cube" &&
               rv->debug_reflection_mode!="shared")
                throw std::runtime_error(
                    "debug_reflection_mode must be off, cube, or shared");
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
        if(j.contains("enable_gpu_instancing")) {
            j.at("enable_gpu_instancing").get_to(rv->enable_gpu_instancing);
        }
        if(j.contains("experimental_reflection_submission_mode")) {
            auto const &value=j.at("experimental_reflection_submission_mode");
            if(!value.is_number_integer())
                throw std::runtime_error("experimental_reflection_submission_mode must be an integer from -1 to 2");
            int const mode=value.get<int>();
            if(mode<-1 || mode>2)
                throw std::runtime_error("experimental_reflection_submission_mode must be an integer from -1 to 2");
            rv->experimental_reflection_submission_mode=mode;
        }
        // The integer mode takes precedence over the old pair of booleans.
        if(j.contains("render_multithreading_mode")) {
            auto const &value=j.at("render_multithreading_mode");
            if(!value.is_number_integer())
                throw std::runtime_error("render_multithreading_mode must be an integer from 0 to 2");
            int const mode=value.get<int>();
            if(mode<0 || mode>2)
                throw std::runtime_error("render_multithreading_mode must be an integer from 0 to 2");
            rv->render_multithreading_mode=mode;
        } else if(j.contains("experimental_multithreading") ||
                  j.contains("experimental_reflection_capture_multithreading")) {
            bool const main=j.value("experimental_multithreading",false);
            bool const reflections=j.value("experimental_reflection_capture_multithreading",main);
            rv->render_multithreading_mode=main?2:reflections?1:0;
            if(main && !reflections)
                LOG_WARNING("Legacy main-camera-only multithreading maps to mode 2 (main camera and reflections)");
        }
        if(j.contains("render_worker_threads") || j.contains("experimental_render_worker_threads")) {
            auto const count=j.contains("render_worker_threads")
                ?j.at("render_worker_threads").get<int>()
                :j.at("experimental_render_worker_threads").get<int>();
            rv->render_worker_threads=count<1?1:count>5?5:count;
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
        if(j.contains("experimental_particle_instancing")) {
            j.at("experimental_particle_instancing").get_to(rv->experimental_particle_instancing);
        }
        if(j.contains("camera_near_fade_distance")) {
            auto const &value=j.at("camera_near_fade_distance");
            if(!value.is_number())
                throw std::runtime_error("camera_near_fade_distance must be a number");
            double const distance=value.get<double>();
            if(!std::isfinite(distance) || distance<0.0 || distance>64.0)
                throw std::runtime_error("camera_near_fade_distance must be between 0 and 64 JK units");
            rv->camera_near_fade_distance=static_cast<float>(distance);
        }
        if(j.contains("camera_near_fade_sprite_distance")) {
            auto const &value=j.at("camera_near_fade_sprite_distance");
            if(!value.is_number())
                throw std::runtime_error("camera_near_fade_sprite_distance must be a number");
            double const distance=value.get<double>();
            if(!std::isfinite(distance) || distance<0.0 || distance>64.0)
                throw std::runtime_error("camera_near_fade_sprite_distance must be between 0 and 64 JK units");
            rv->camera_near_fade_sprite_distance=static_cast<float>(distance);
        }
        if(j.contains("enable_gpu_camera_hud")) {
            j.at("enable_gpu_camera_hud").get_to(rv->enable_gpu_camera_hud);
        }
        if(j.contains("experimental_hud_sparse_rows")) {
            j.at("experimental_hud_sparse_rows").get_to(rv->experimental_hud_sparse_rows);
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
        if(j.contains("experimental_native_world_draw_bypass")) {
            j.at("experimental_native_world_draw_bypass").get_to(rv->experimental_native_world_draw_bypass);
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
        if(j.contains("experimental_sun_independent_baked_casters"))
            j.at("experimental_sun_independent_baked_casters").get_to(rv->experimental_sun_independent_baked_casters);
        if(j.contains("experimental_sun_baked_registry"))
            j.at("experimental_sun_baked_registry").get_to(rv->experimental_sun_baked_registry);
        if(j.contains("experimental_sun_baked_registry_audit"))
            j.at("experimental_sun_baked_registry_audit").get_to(rv->experimental_sun_baked_registry_audit);
        if(j.contains("experimental_sun_fixed_square_projection"))
            j.at("experimental_sun_fixed_square_projection").get_to(rv->experimental_sun_fixed_square_projection);
        if(j.contains("experimental_sun_incremental_scroll"))
            j.at("experimental_sun_incremental_scroll").get_to(rv->experimental_sun_incremental_scroll);
        if(j.contains("experimental_sun_identity_geometry_cache"))
            j.at("experimental_sun_identity_geometry_cache").get_to(rv->experimental_sun_identity_geometry_cache);
        if(j.contains("experimental_sun_skip_specular_shadows"))
            j.at("experimental_sun_skip_specular_shadows").get_to(rv->experimental_sun_skip_specular_shadows);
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

        if(j.contains("enable_texture_compression"))
            j.at("enable_texture_compression").get_to(rv->enable_texture_compression);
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
