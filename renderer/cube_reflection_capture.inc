
        // Multiple independently retained GPU reflection probes. Owners are
        // selected from main-camera 3DOs, sorted nearest first, then capped to
        // limit memory and six-face capture cost. Each owner retains its
        // previous image between refreshes; no sharing of another car's map.
        void render_cube_capture()
        {
            // The COG capture is independent of realtime per-Thing probes.
            // Retain completed EnvMaps between frames, dropping them only
            // when SetGlobalEnvMap/ResetGlobalEnvMap cancels the request.
            auto const global_request=get_global_env_capture_controls().snapshot();
            global_env_active_sequence=global_request
                ?global_request->sequence:0U;
            if(global_env_previous && global_env_current &&
               (global_env_fade_seconds<=0.0f ||
                std::chrono::duration<float>(
                    std::chrono::steady_clock::now()-
                    global_env_fade_start).count()>=global_env_fade_seconds))
                global_env_retired.push_back(std::move(global_env_previous));
            if(!global_request) {
                // Earlier reflection passes may already have cached these GL
                // handles. Defer deletion until the next frame's cache reset.
                if(global_env_current)
                    global_env_retired.push_back(std::move(global_env_current));
                if(global_env_previous)
                    global_env_retired.push_back(std::move(global_env_previous));
                global_env_completed_sequence=0U;
            }
            // An unsuccessful request must not turn a one-shot capture into
            // an unbounded six-view render loop. New requests reset the budget.
            if(global_env_attempt_sequence!=global_env_active_sequence) {
                global_env_attempt_sequence=global_env_active_sequence;
                global_env_attempt_count=0U;
            }
            bool const capture_global=global_request &&
                global_request->sequence!=global_env_completed_sequence &&
                global_env_attempt_count<global_env_max_attempts;
            if(!the_config->enable_reflections || !the_config->use_gpu_cache ||
               mode!=renderer_mode::ingame || !ogs ||
               !world_cache_target || !world_cache_target->ready ||
               !world_prep.ready || !frame_world_cache_camera.valid ||
               !frame_world_cache_camera.perspective) {
                reflection_probes.clear();
                return;
            }
            static GLint fragment_units=0;
            if(fragment_units==0)
                glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS,&fragment_units);
            // Realtime probe sampling needs the extended sampler on unit 23,
            // but one-off COG captures use only units 0/1 and must also work
            // on ordinary GL 3.3 hardware with fewer fragment texture units.
            bool const realtime_supported=fragment_units>23 &&
                the_config->enable_reflection_capture;
            // The viewer requests the SAME normal capture pass (projection,
            // eligibility, materials and culling) at the camera position.
            // It only needs the capture pass's two texture units. Unlike
            // materials, the fullscreen viewer does not bind unit 23 and
            // must not depend on enable_reflection_capture being on.
            bool const debug_supported=fragment_units>=2 &&
                the_config->debug_reflection_mode!="off";
            if(!realtime_supported && !debug_supported && !capture_global) {
                reflection_probes.clear();
                return;
            }
            auto const &viewer=frame_world_cache_camera.camera;
            struct candidate {
                uint64_t owner=0U;
                int mode=0;
                std::array<float,3> position{};
                float distance2=0.0f;
                uint64_t exclude_owner=0U;
                bool is_global=false;
                bool is_shared=false;
                bool is_debug=false;
            };
            auto const shared_search_started=the_config->profile_renderer
                ?profile_clock::now():profile_clock::time_point{};
            std::vector<candidate> candidates;
            std::unordered_set<uint64_t> visited;
            std::map<std::pair<uintptr_t,int32_t>,gpu_3do_texture> mats;
            // Geometry snapshots are immutable and shared by instances. Match
            // the lifetime of the existing MAT/cel cache: no classification
            // survives this invocation (animated cels and COG overrides).
            std::unordered_map<void const *,int> probe_modes;
            std::unordered_map<void const *,std::vector<gpu_3do_group const *>> shared_groups;
            for(auto const &instance:secondary_3do_instances()) {
                if(instance.impostor_early_proxy || !instance.shadow_owner ||
                   visited.count(instance.shadow_owner)!=0U ||
                   !instance.owning_thing_world_position_valid ||
                   !instance.geometry || instance.shadow_only ||
                   instance.is_sprite_quad || instance.is_projected_decal ||
                   instance.camera_hud || instance.thing_opacity<=0.0f)
                    continue;
                auto classify_probe=[&]() -> int {
                    for(auto const &group:instance.geometry->groups) {
                        auto const key=std::make_pair(group.material,group.cel);
                        auto it=mats.find(key);
                        if(it==mats.end())
                            it=mats.emplace(key,resolve_gpu_3do_material(group)).first;
                        int const reflection_mode=it->second.reflection_mode;
                        if(realtime_supported &&
                           the_config->enable_reflection_probes &&
                           reflection_mode==6 &&
                            (it->second.reflection_strength>0.0f ||
                             (fragment_units>=28 &&
                              get<0>(it->second.clearcoat_params)>0.0f))) {
                            return reflection_mode;
                        }
                    }
                    return 0;
                };
                auto const key=instance.geometry.get();
                auto it=probe_modes.find(key);
                if(it==probe_modes.end())
                    it=probe_modes.emplace(key,classify_probe()).first;
                int const candidate_mode=it->second;
                if(!candidate_mode)continue;
                visited.insert(instance.shadow_owner);
                candidate item{};
                item.owner=instance.shadow_owner;
                item.mode=candidate_mode;
                item.position=instance.owning_thing_world_position;
                for(unsigned a=0;a<3;++a) {
                    float const delta=item.position[a]-viewer.position[a];
                    item.distance2+=delta*delta;
                }
                candidates.push_back(item);
            }
            std::sort(candidates.begin(),candidates.end(),
                [](candidate const &a,candidate const &b) {
                    if(a.distance2!=b.distance2)
                        return a.distance2<b.distance2;
                    return a.owner<b.owner;
                });
            if(candidates.size()>the_config->reflection_probe_max_owners)
                candidates.resize(the_config->reflection_probe_max_owners);
            std::unordered_set<uint64_t> active_owners;
            for(auto const &c:candidates)active_owners.insert(c.owner);
            if(capture_global) {
                candidate global{};
                global.owner=0U; // never matches a real GPU 3DO owner
                global.mode=6;
                global.position=global_request->position;
                global.exclude_owner=global_request->exclude_owner;
                global.is_global=true;
                candidates.push_back(global);
                active_owners.insert(0U);
            }
            // One camera-centered six-face probe, captured only while a
            // currently eligible visible 3DO or world material requests it.
            // It is outside the per-Thing probe budget.
            bool shared_requested=false;
            if(realtime_supported) {
                for(auto const &inst:secondary_3do_instances()) {
                    if(inst.impostor_early_proxy || !inst.geometry || inst.shadow_only || inst.camera_hud ||
                       inst.is_sprite_quad || inst.is_projected_decal ||
                       inst.thing_opacity<=0.0f)continue;
                    gpu_3do_matrix34 main_modelview{};
                    bool main_modelview_ready=false;
                    auto matches_shared=[&](gpu_3do_group const &group) {
                        auto const key=std::make_pair(group.material,group.cel);
                        auto it=mats.find(key);
                        if(it==mats.end())
                            it=mats.emplace(
                                key,resolve_gpu_3do_material(group)).first;
                        return effective_capture_reflection_mode(
                                   it->second.reflection_mode)==7 &&
                               (it->second.reflection_strength>0.0f ||
                                (fragment_units>=28 &&
                                 get<0>(it->second.clearcoat_params)>0.0f));
                    };
                    auto visible_shared=[&](gpu_3do_group const &group) {
                        // Visibility is per instance, even for shared materials.
                        // Invalid transforms/bounds still fail open.
                        if(!main_modelview_ready) {
                            main_modelview=gpu_3do_native_modelview(
                                frame_world_cache_camera.native_view,
                                inst.transform);
                            main_modelview_ready=true;
                        }
                        if(gpu_3do_batch_outside_frustum(
                               frame_world_cache_camera.frustum,
                               main_modelview,group.bounds_min,group.bounds_max)) {
                            return false;
                        }
                        return true;
                    };
                    {
                        auto const key=inst.geometry.get();
                        auto found=shared_groups.find(key);
                        if(found!=shared_groups.end()) {
                            for(auto const *group:found->second)
                                if(visible_shared(*group)) {
                                    shared_requested=true;break;
                                }
                        } else {
                            auto &matching=shared_groups[key];
                            for(auto const &group:inst.geometry->groups) {
                                if(!matches_shared(group))continue;
                                matching.push_back(&group);
                                if(visible_shared(group)) {
                                    // An incomplete list is safe: a successful
                                    // match terminates the entire shared scan.
                                    shared_requested=true;break;
                                }
                            }
                        }
                    }
                    if(shared_requested)break;
                }
                if(!shared_requested && world_cache_target &&
                   world_cache_target->ready) {
                    auto const &cache=*world_cache_target;
                    std::set<std::tuple<uintptr_t,int32_t,bool>> checked;
                    auto wants_shared=[&](auto const &faces) {
                        for(auto const &face:faces) {
                            if(face.count<3U || !face.material ||
                               face.geometry_mode<3U)continue;
                            bool const solid=face.geometry_mode==3U;
                            // These sector candidates are already roughly
                            // camera-selected. A face may still lie completely
                            // outside the main frustum. Check its immutable
                            // cached world bounds BEFORE MAT deduplication so
                            // one offscreen occurrence cannot mask a visible
                            // occurrence of the same material.
                            if(face.surface_index<
                               cache.cached_surface_lookup.size()) {
                                uint32_t const cached=
                                    cache.cached_surface_lookup[face.surface_index];
                                if(cached<cache.mesh.surfaces.size()) {
                                    auto const &surface=cache.mesh.surfaces[cached];
                                    if(surface.surface_index==face.surface_index &&
                                       gpu_3do_batch_outside_frustum(
                                           frame_world_cache_camera.frustum,
                                           frame_world_cache_camera.native_view,
                                           surface.bounds_min,surface.bounds_max)) {
                                        continue;
                                    }
                                }
                            }
                            if(!checked.emplace(
                                face.material,face.cel,solid).second)continue;
                            gpu_3do_group group{};
                            group.material=face.material;group.cel=face.cel;
                            auto const mat=solid
                                ?resolve_gpu_3do_solid_material(group,false)
                                :resolve_gpu_3do_material(group);
                            if(effective_capture_reflection_mode(
                                   mat.reflection_mode)==7 &&
                               (mat.reflection_strength>0.0f ||
                                (fragment_units>=28 &&
                                 get<0>(mat.clearcoat_params)>0.0f))) {
                                return true;
                            }
                        }
                        return false;
                    };
                    shared_requested=wants_shared(cache.sector_candidates) ||
                        wants_shared(cache.sector_special_candidates);
                }
            }
            if(the_config->debug_reflection_mode=="shared" && debug_supported)
                shared_requested=true;
            if(shared_requested) {
                candidate shared{};
                shared.owner=shared_reflection_owner_key;
                shared.mode=7;
                shared.position=viewer.position;
                shared.is_shared=true;
                candidates.push_back(shared);
                active_owners.insert(shared.owner);
            } else if(realtime_supported &&
                      reflection_probes.count(shared_reflection_owner_key)) {
                // Visibility can change across consecutive frames. Reuse the
                // already allocated target the next time a receiver
                // enters view instead of reallocating textures/FBOs. No draw
                // occurs while dormant; seen_frame prevents stale sampling.
                // World changes and disabled captures still clear this cache.
                active_owners.insert(shared_reflection_owner_key);
            }
            // A separate camera-centered owner selects the same dedicated
            // capture mode, not a simplified or less-culled debug pipeline.
            if(debug_supported && the_config->debug_reflection_mode=="cube") {
                candidate debug{};
                debug.owner=debug_reflection_owner_key;
                debug.mode=6;
                debug.position=viewer.position;
                debug.is_debug=true;
                candidates.push_back(debug);
                active_owners.insert(debug.owner);
            }
            // Free targets belonging to missing/non-selected owners, including
            // destroyed Things; the cached images cannot leak across worlds.
            for(auto it=reflection_probes.begin();it!=reflection_probes.end();) {
                if(active_owners.count(it->first)==0U)
                    it=reflection_probes.erase(it);
                else ++it;
            }
            if(candidates.empty())return;
            if(!cube_capture_program)
                cube_capture_program=
                    std::make_unique<planar_reflection_capture_shader>(
                        the_config->data_path);
            // Share the planar portal graph, but traverse independently for
            // each capture camera. Never borrow main-camera portal visibility.
            auto read_portals=[](uintptr_t at,void *dst,size_t n) {
                return engine_material_debug::read_bytes(at,dst,n);
            };
            auto &probe_world=*world_cache_target;
            auto &portals=probe_world.reflected_portal_graph;
            bool const portal_ready=
                engine_material_debug::matches_tested_executable() &&
                portals.ensure(read_portals,probe_world.loaded_world,
                    probe_world.revision,probe_world.world,
                    probe_world.mesh,probe_world.cached_surface_lookup);
            if(the_config->profile_renderer && shared_requested) {
                auto &diag=shared_capture_profile_window;
                diag.search_ns+=elapsed_profile_ns(
                    shared_search_started,profile_clock::now());
                ++diag.search_frames;
            }
            struct capture_portal_view {
                bool valid=false,thing_mask_fail_open=false;
                uint32_t visible_sectors=0U,extra_thing_sectors=0U;
                uint32_t near_portal_inherited=0U;
                uint32_t sectors_processed=0U,duplicate_portals_skipped=0U,polygon_clips=0U;
                char const *reason="portal_graph_unavailable";
                std::vector<uint8_t> surfaces,thing_sectors;
            };
            auto build_capture_portal_view=[&](
                    engine_camera const &camera)->capture_portal_view {
                capture_portal_view result{};
                if(!portal_ready || !camera.valid)return result;
                auto const view=planar_camera_native_view(camera);
                float const half_fov=std::tan(
                    camera.fov*0.008726646259971648f);
                std::vector<world_cache_sector_span> spans;
                std::vector<planar_reflection_portal_rect> windows;
                auto const stats=portals.traverse(
                    read_portals,{},probe_world.mesh,
                    probe_world.cached_surface_lookup,view,camera.position,
                    half_fov,1.0f,spans,&windows,&result.thing_sectors,
                    the_config->fast_sector_mode);
                result.reason=stats.reason;
                result.sectors_processed=stats.sectors_processed;
                result.duplicate_portals_skipped=stats.duplicate_portals_skipped;
                result.polygon_clips=stats.polygon_clips;
                if(!stats.valid)return result;
                result.visible_sectors=stats.visible_sectors;
                result.near_portal_inherited=stats.near_portal_inherited;
                result.extra_thing_sectors=stats.extra_thing_sectors;
                result.thing_mask_fail_open=stats.thing_mask_fail_open;
                auto const &lookup=probe_world.cached_surface_lookup;
                result.surfaces.assign(lookup.size(),uint8_t(0));
                for(auto const &span:spans) {
                    for(uint32_t i=0;i<span.surface_count;++i) {
                        uint32_t const si=span.first_surface+i;
                        if(si>=lookup.size())continue;
                        uint32_t const cached=lookup[si];
                        if(cached>=probe_world.mesh.surfaces.size())continue;
                        auto const &range=probe_world.mesh.surfaces[cached];
                        if(range.surface_index!=si)continue;
                        if(portals.surface_in_window(
                            si,range.bounds_min,range.bounds_max,
                            view,half_fov,1.0f,windows))
                            result.surfaces[si]=1U;
                    }
                }
                result.valid=true;
                return result;
            };
            auto const now=std::chrono::steady_clock::now();
            reflection_thing_exclusion_cache excluded_thing_types;
            for(auto const &candidate:candidates) {
                if(candidate.is_global) {
                    ++global_env_attempt_count;
                    if(global_env_attempt_count==global_env_max_attempts)
                        LOG_INFO("CaptureEnvMap final retry: sequence=",
                                 global_env_active_sequence,
                                 " (new request resets retry budget)");
                }
                uint64_t const selected_owner=candidate.is_global
                    ?candidate.exclude_owner
                    :((candidate.is_shared || candidate.is_debug)
                        ?0U:candidate.owner);
                int const selected_mode=candidate.mode;
                auto const &focus=candidate.position;
                // Global COG capture uses native Thing eligibility, not the
                // sun-shadow dynamic-caster hint. That hint can be set by
                // PATH movement or assigned puppet resources, both allowed
                // in an explicit one-time environment snapshot.
                std::unordered_map<uint64_t,bool> static_capture_owners;
                // Keep each native ownership decision stable across six
                // directions, including when shadows are disabled entirely.
                auto capture_static_owner=[&](uint64_t owner)->bool {
                    if(!candidate.is_global)return true;
                    if(!owner)return false; // Unknown owners are never scenery.
                    auto found=static_capture_owners.find(owner);
                    if(found!=static_capture_owners.end())return found->second;
                    auto read=[](uintptr_t address,void *dst,size_t bytes) {
                        return engine_material_debug::read_bytes(
                            address,dst,bytes);
                    };
                    bool const eligible=global_env_capture_static_thing(
                        read,owner);
                    static_capture_owners.emplace(owner,eligible);
                    return eligible;
                };
                constexpr int face_count=6;
                auto &shader=*cube_capture_program;
                // Debug views do not override the real mode's distance rule.
                float const probe_distance_limit=
                    reflection_probe_capture_distance_limit(
                        selected_mode,candidate.is_global,candidate.is_shared,
                        the_config->reflection_probe_max_distance);
                float const cog_render_distance=candidate.is_shared?get_render_distance():0.0f;
                float const world_distance_limit=reflection_capture_world_distance_limit(
                    probe_distance_limit,cog_render_distance,candidate.is_shared,candidate.is_global);
                auto const world_depth=make_radial_depth_limits(world_distance_limit,1.0f,1.0f);
                auto const world_radial_params=world_depth.shader_parameters(world_distance_limit);
                std::array<float,3> const no_radial_clip{};
                float const far_plane=reflection_capture_scene_far(focus);
                if(!(std::isfinite(far_plane)&&far_plane>0.1f))continue;
                int const side=candidate.is_global
                    ?the_config->envmap_capture_face_resolution
                    :the_config->reflection_capture_resolution;
                int const output_side=side;
                constexpr int output_layers=6;
                int const capture_side=side;
                auto &entry=reflection_probes[candidate.owner];
                entry.seen_frame=gpu_3do_present_serial;
                bool const needs_reconfigure=entry.mode!=selected_mode ||
                    !entry.target || !entry.target->ready() ||
                    entry.target->width()!=output_side ||
                    entry.target->layers()!=output_layers;
                float const interval=candidate.is_global?0.0f:
                    the_config->reflection_capture_update_interval;
                if(entry.ready && !needs_reconfigure &&
                   entry.render_distance==world_distance_limit && interval>0.0f &&
                   std::chrono::duration<float>(
                       now-entry.last_refresh).count()<interval) {
                    // A held probe is normal: display that same completed
                    // texture at the correct presentation frame.
                    if(candidate.is_debug ||
                       (candidate.is_shared &&
                        the_config->debug_reflection_mode=="shared")) {
                        reflection_debug_display_camera=viewer;
                        reflection_debug_display_serial=gpu_3do_present_serial;
                    }
                    continue;
                }
                entry.ready=false;
                entry.mode=selected_mode;
                if(!entry.target)
                    entry.target=
                        std::make_unique<reflection_probe_capture_target>();
                auto *probe_target=entry.target.get();
                if(!probe_target->ensure(output_side,output_layers))continue;
                // Build a Thing-attached reflection family once per probe
                // refresh; all cube views share the same exclusions.
                // CaptureEnvMap keeps its separate Cog-only capture policy.
                std::unordered_set<uint64_t> reflection_excluded_owners{
                    selected_owner};
                if(!candidate.is_global && !candidate.is_shared &&
                   !candidate.is_debug &&
                   engine_material_debug::matches_tested_executable()) {
                    auto read=[](uintptr_t at,void *dst,size_t bytes) {
                        return engine_material_debug::read_bytes(at,dst,bytes);
                    };
                    reflection_excluded_owners=
                        build_reflection_attachment_family(
                            read,selected_owner);
                }
                size_t total_world_drawn=0,total_model_drawn=0;
                size_t total_acquired_nodes=0,total_model_batches=0;
                size_t total_model_groups_culled=0,total_world_bounds_culled=0;
                size_t total_model_backface_culled=0;
                size_t total_thing_range_culled=0,capture_scene_preps=0;
                size_t large_instance_chunks=0,instance_chunks_saved=0,max_instance_chunk=0;
                size_t gpu_reflection_meshes=0,gpu_reflection_jobs=0,gpu_reflection_calls=0,gpu_reflection_fallback_meshes=0,gpu_reflection_faces=0;
                size_t gpu_geometry_candidates=0,gpu_geometry_rejected=0,gpu_material_rejected=0,gpu_residency_rejected=0;
                size_t gpu_deferred_candidates=0,gpu_singleton_batches=0,gpu_skipped_material_groups=0,gpu_capacity_rejected=0;
                size_t gpu_partial_frustum_meshes=0,gpu_partial_frustum_jobs=0;
                size_t gpu_partial_radial_meshes=0,gpu_partial_radial_jobs=0;
                size_t gpu_cpu_list_candidates=0,gpu_cpu_list_rejected=0,gpu_cpu_list_ineligible=0;
                size_t gpu_cpu_list_draws=0,gpu_cpu_list_owner_reads=0;
                uint64_t gpu_cpu_list_prepare_ns=0;
                size_t gpu_planned_batches=0,gpu_max_batch_members=0,gpu_invalid_batches=0,gpu_dispatch_rejected_faces=0;
                uint32_t portal_views_used=0U,portal_sector_visits=0U,portal_duplicates=0U,portal_polygon_clips=0U;
                bool const profile_shared=
                    candidate.is_shared && the_config->profile_renderer;
                auto const shared_refresh_started=profile_shared
                    ?profile_clock::now():profile_clock::time_point{};
                // All six-view probe captures cover a full sphere.
                // Build directional portals once. Shared acquisition uses
                // their union, while rendering retains per-face masks.
                // If any directional portal view fails, the union fails
                // open instead of erasing potentially visible Things.
                std::array<capture_portal_view,6> cube_visibility{};
                capture_portal_view all_directions_visibility{};
                if(portal_ready) {
                    bool complete=true;
                    for(unsigned direction=0;direction<6U;++direction) {
                        auto const cube_camera=
                            make_cube_reflection_camera(focus,direction);
                        cube_visibility[direction]=
                            build_capture_portal_view(cube_camera);
                        auto const &face_visibility=cube_visibility[direction];
                        portal_sector_visits+=face_visibility.sectors_processed;
                        portal_duplicates+=face_visibility.duplicate_portals_skipped;
                        portal_polygon_clips+=face_visibility.polygon_clips;
                        if(!face_visibility.valid) {
                            complete=false;continue;
                        }
                        if(!complete)continue;
                        if(direction==0U)
                            all_directions_visibility=face_visibility;
                        else {
                            if(all_directions_visibility.surfaces.size()!=
                                   face_visibility.surfaces.size() ||
                               all_directions_visibility.thing_sectors.size()!=
                                   face_visibility.thing_sectors.size()) {
                                complete=false;continue;
                            }
                            for(size_t i=0;i<
                                all_directions_visibility.surfaces.size();++i)
                                all_directions_visibility.surfaces[i] |=
                                    face_visibility.surfaces[i];
                            for(size_t i=0;i<
                                all_directions_visibility.thing_sectors.size();++i)
                                all_directions_visibility.thing_sectors[i] |=
                                    face_visibility.thing_sectors[i];
                        }
                    }
                    if(!complete)all_directions_visibility={};
                }
                if(profile_shared)
                    shared_capture_profile_window.cpu_ns[0]+=
                        elapsed_profile_ns(
                            shared_refresh_started,profile_clock::now());
                // Independent discovery and posing are shared by every
                // face of the same probe (two disks or six cube faces).
                // Individual face visibility is still checked when drawing.
                auto prepare_scene=[&](
                    std::vector<uint8_t> const *sector_mask)
                    ->planar_reflection_offscreen_gpu {
                    ++capture_scene_preps;
                    planar_reflection_offscreen_gpu scene{};
                    if(!engine_material_debug::matches_tested_executable())
                        return scene;
                    uint32_t world=0;
                    if(!engine_material_debug::read_object(
                           engine_material_debug::current_world_global,world))
                        return scene;
                    auto read=[](uintptr_t at,void *dst,size_t bytes) {
                        return engine_material_debug::read_bytes(at,dst,bytes);
                    };
                    planar_reflection_thing_scan scan{};
                    reflection_capture_buffer_scope<planar_reflection_model_thing> scan_lease(
                        scan.models,&probe_discovery_models);
                    if(!collect_planar_reflection_things(
                           read,world,scan,sector_mask,nullptr,true))
                        return scene;
                    auto &things=scan.models;
                    things.erase(std::remove_if(things.begin(),things.end(),
                        [&](auto const &thing) {
                            uint64_t const owner=
                                planar_reflection_thing_owner_key(thing);
                            if(frame_early_impostor_owners.count(owner)!=0U ||
                               reflection_excluded_owners.count(owner)!=0U ||
                               (candidate.is_global &&
                                !capture_static_owner(owner)))return true;
                            // Apply the same policy before native poses.
                            // Shared's local Thing budget exempts LEVELGEO; its COG limit does not.
                            float const thing_limit=candidate.is_shared
                                ?shared_render_distance_limit(probe_distance_limit,
                                    cog_render_distance,true,thing.thing_flags)
                                :reflection_probe_thing_distance_limit(probe_distance_limit,false,true,thing.thing_flags);
                            if(thing_limit>0.0f &&
                               planar_reflection_thing_outside_probe_range(
                                   read,thing,focus,thing_limit)) {
                                ++total_thing_range_culled;
                                return true;
                            }
                            return false;
                        }),things.end());
                    auto const sort_started=profile_shared
                        ?profile_clock::now():profile_clock::time_point{};
                    sort_reflection_things_by_distance(things,focus);
                    if(profile_shared) {
                        auto &diag=shared_capture_profile_window;
                        diag.acquire_distance_sort_ns+=elapsed_profile_ns(
                            sort_started,profile_clock::now());
                        diag.acquire_distance_sort_things+=things.size();
                    }
                    return acquire_planar_reflection_offscreen_gpu(
                        things,things.size(),nullptr,nullptr,
                        &probe_acquisition_nodes,!candidate.is_global,
                        candidate.is_global?nullptr:&frame_articulated_packets);
                };
                auto const *capture_thing_mask=
                    all_directions_visibility.valid &&
                    !all_directions_visibility.thing_sectors.empty()
                    ?&all_directions_visibility.thing_sectors:nullptr;
                // One complete animated node snapshot for every face.
                auto const acquisition_started=profile_shared
                    ?profile_clock::now():profile_clock::time_point{};
                planar_reflection_offscreen_gpu capture_offscreen=
                    prepare_scene(capture_thing_mask);
                if(profile_shared) {
                    auto &diag=shared_capture_profile_window;
                    diag.cpu_ns[1]+=elapsed_profile_ns(
                        acquisition_started,profile_clock::now());
                    diag.acquired_nodes+=capture_offscreen.stats.ready_nodes;
                    auto const &stats=capture_offscreen.stats;
                    diag.acquire_baked_ns+=stats.baked_ns;
                    diag.acquire_baked_attempts+=stats.baked_attempts;
                    diag.acquire_baked_hits+=stats.baked_hits;
                    diag.acquire_baked_memo_hits+=stats.baked_memo_hits;
                    diag.acquire_baked_source_checks+=stats.baked_source_checks;
                    diag.acquire_baked_reject_memo_hits+=stats.baked_reject_memo_hits;
                    diag.acquire_baked_main_reuse_hits+=stats.baked_main_reuse_hits;
                    diag.acquire_baked_main_transform_hits+=stats.baked_main_transform_hits;
                    diag.acquire_disconnected_mesh_nodes+=stats.disconnected_mesh_nodes_skipped;
                    diag.acquire_articulated_pose_attempts+=stats.articulated_pose_attempts;
                    diag.acquire_articulated_pose_hits+=stats.articulated_pose_hits;
                    diag.acquire_articulated_pose_joints+=stats.articulated_pose_joints;
                    diag.acquire_articulated_cached_pose_hits+=stats.articulated_cached_pose_hits;
                    diag.acquire_articulated_limited_pose_hits+=stats.articulated_limited_pose_hits;
                    diag.acquire_pose_ns+=stats.pose_ns;
                    diag.acquire_pose_accessor_calls+=stats.pose_accessor_calls;
                    diag.acquire_pose_accessor_ns+=stats.pose_accessor_ns;
                    diag.acquire_pose_accessor_failures+=stats.pose_accessor_failures;
                    diag.acquire_sector_ns+=stats.sector_ns;
                    diag.acquire_mesh_ns+=stats.mesh_ns;
                    diag.acquire_native_ns+=stats.acquire_ns;
                    diag.acquire_mesh_hits+=stats.mesh_memo_hits;
                    diag.acquire_mesh_entries+=stats.mesh_memo_entries;
                    diag.acquire_sector_hits+=stats.sector_memo_hits;
                }
                std::unordered_set<uint64_t> acquired;
                for(auto const &inst:capture_offscreen.nodes)
                    if(inst.shadow_owner)acquired.insert(inst.shadow_owner);
                auto &cache=*world_cache_target;
                // Radial world bounds are orientation independent: classify once
                // for all six views, before staging/uploading new faces.
                std::vector<radial_range> capture_world_ranges;
                size_t world_range_rejected=0U,world_range_crossing=0U,world_range_accepted=0U;
                if(world_distance_limit>0.0f)
                    capture_world_ranges.resize(cache.cached_surface_lookup.size(),radial_range::inside);
                prepare_capture_world([&](world_cache_surface_range const &surface) {
                    auto const &all=all_directions_visibility;
                    if(all.valid && (surface.surface_index>=all.surfaces.size() ||
                                      !all.surfaces[surface.surface_index]))return false;
                    if(!capture_world_ranges.empty() &&
                       surface.surface_index<capture_world_ranges.size() &&
                       !(surface.surface_flags&0x600U)) {
                        auto const range=classify_radial_world_bounds(surface.bounds_min,
                            surface.bounds_max,focus,world_distance_limit);
                        capture_world_ranges[surface.surface_index]=range;
                        if(range==radial_range::outside){++world_range_rejected;return false;}
                        if(range==radial_range::inside)++world_range_accepted;
                        else ++world_range_crossing;
                    }
                    return true;
                });
                upload_world_attributes();

                // Native scans, poses, materials and GL remain on the render
                // thread; only immutable face and model visibility is shared.
                std::vector<gpu_3do_instance const *> capture_models;
                reflection_capture_buffer_scope<gpu_3do_instance const *> model_lease(
                    capture_models,&probe_model_pointers);
                capture_models.reserve(capture_offscreen.nodes.size()+
                                       secondary_3do_instances().size());
                // Reject draw-ineligible nodes before multiplying the
                // visibility work and scratch records by six cube faces.
                auto const capture_preeligible=[&](gpu_3do_instance const &inst) {
                    return reflection_capture_model_preeligible(inst,false) &&
                        !reflection_excluded_owners.count(inst.shadow_owner);
                };
                for(auto const &inst:capture_offscreen.nodes)
                    if(capture_preeligible(inst))capture_models.push_back(&inst);
                for(auto const &inst:secondary_3do_instances())
                    if(capture_preeligible(inst) && !inst.impostor_early_proxy &&
                       !frame_early_impostor_owners.count(inst.shadow_owner) &&
                       (!inst.shadow_owner || !acquired.count(inst.shadow_owner)) &&
                       !inst.ghost_thing &&
                       !excluded_thing_types.excluded(read_portals,inst.shadow_owner))
                        capture_models.push_back(&inst);
                // Fallback main-view nodes must obey the same policy.
                // Resolve owner flags once on the render thread, before
                // CPU workers read the immutable distance-limit array.
                std::unordered_map<uint64_t,float> owner_distance_limits;
                std::vector<float> capture_model_distance_limits;
                reflection_capture_buffer_scope<float> limits_lease(
                    capture_model_distance_limits,&probe_model_limits);
                capture_model_distance_limits.reserve(capture_models.size());
                std::vector<radial_depth_limits> capture_model_depth_limits;
                capture_model_depth_limits.reserve(capture_models.size());
                std::map<float,radial_depth_limits> depth_memo;
                size_t shared_range_exempt_nodes=0U;
                for(auto const *inst:capture_models) {
                    float limit=probe_distance_limit;
                    if(candidate.is_shared && (limit>0.0f || cog_render_distance>0.0f)) {
                        auto found=owner_distance_limits.find(inst->shadow_owner);
                        if(found==owner_distance_limits.end()) {
                            uintptr_t const thing=uintptr_t(uint32_t(
                                inst->shadow_owner>>32U));
                            uint32_t flags=0U,signature=0U;
                            bool const known=inst->shadow_owner!=0U &&
                                planar_reflection_valid_native_pointer(thing) &&
                                read_portals(thing,&flags,sizeof(flags)) &&
                                read_portals(thing+0x74U,&signature,
                                             sizeof(signature)) &&
                                signature==uint32_t(inst->shadow_owner);
                            limit=shared_render_distance_limit(
                                probe_distance_limit,cog_render_distance,known,flags);
                            found=owner_distance_limits.emplace(
                                inst->shadow_owner,limit).first;
                        }
                        limit=found->second;
                        if(limit==0.0f)++shared_range_exempt_nodes;
                    }
                    if(inst->skybox_vertex_lighting)limit=0.0f;
                    capture_model_distance_limits.push_back(limit);
                    auto const inserted=depth_memo.try_emplace(limit);
                    if(inserted.second)inserted.first->second=make_radial_depth_limits(limit,1.0f,1.0f);
                    capture_model_depth_limits.push_back(inserted.first->second);
                }
                // Resolve live MAT/cel once per distinct key per refresh,
                // never persist the result into another game frame.
                std::map<reflection_capture_material_key,gpu_3do_texture>
                    resolved_capture_materials;
                auto resolve_capture_material=[&](
                    reflection_capture_material_key const &key)
                    ->gpu_3do_texture const & {
                    auto it=resolved_capture_materials.find(key);
                    if(it!=resolved_capture_materials.end())return it->second;
                    gpu_3do_group group{};
                    group.material=std::get<0>(key);
                    group.cel=std::get<1>(key);
                    gpu_3do_texture mat=std::get<2>(key)
                        ?resolve_gpu_3do_solid_material(group,false)
                        :resolve_gpu_3do_material(group);
                    return resolved_capture_materials.emplace(
                        key,std::move(mat)).first->second;
                };
                auto gpu_capture_material_eligible=[&](gpu_3do_group_submission::capture_key const& key) {
                    reflection_capture_material_key const mat_key{std::get<0>(key),std::get<1>(key),std::get<2>(key)};
                    auto const& mat=resolve_capture_material(mat_key);
                    bool const textured=!std::get<2>(key) && mat.albedo_source==1 && mat.has_image;
                    // Capture already treats these alpha modes as cutoff tests.
                    return !mat.special && !mat.emissive_only &&
                        mat.blend!=material_blend_mode::fluid && mat.blend!=material_blend_mode::multiply &&
                        std::isfinite(mat.opacity) && mat.opacity>=0.999f &&
                        (textured || std::get<2>(key) || mat.albedo_source==2);
                };
                auto const visibility_started=profile_shared
                    ?profile_clock::now():profile_clock::time_point{};
                auto &capture_model_visibility=probe_visibility_scratch;
                auto &capture_world_visibility=probe_world_visibility_scratch;
                auto const execution=reflection_capture_policy(
                    the_config->render_multithreading_mode,
                    the_config->experimental_reflection_submission_mode);
                constexpr bool accept_whole_mesh=true,compact_visibility=true;
                bool const prepare_batches=execution.prepare_batches;
                bool const instance_capture=candidate.is_shared && execution.allow_instancing;
                // Warnings flush the batched file backend. These are CPU
                // progress markers, not GPU fences.
                bool const trace_capture=the_config->experimental_reflection_submission_mode>=0 &&
                    the_config->profile_renderer_verbose;
                auto trace_phase=[&](char const *phase,int face) {
                    if(trace_capture)LOG_WARNING("REFLECTION TRACE frame=",gpu_3do_present_serial,
                        " owner=",selected_owner," shared=",candidate.is_shared?1:0,
                        " face=",face," phase=",phase,
                        " submission_mode=",the_config->experimental_reflection_submission_mode,
                        " workers_requested=",execution.workers?1:0);
                };
                bool const gpu_capture_groups=instance_capture && modern_gl::reflection_group_mdi && reflection_group_compute.ready();
                std::vector<uint8_t> gpu_geometry_eligible;
                if(gpu_capture_groups) {
                    auto const eligibility_started=profile_shared
                        ?profile_clock::now():profile_clock::time_point{};
                    std::map<std::pair<uintptr_t,bool>,bool> geometry_memo;
                    gpu_geometry_eligible.resize(capture_models.size(),0U);
                    for(size_t i=0;i<capture_models.size();++i) {
                        auto const& inst=*capture_models[i];
                        if(!inst.geometry || !inst.shadow_owner || inst.transient_procedural || inst.saber_trail_active ||
                           inst.shadow_only || inst.camera_hud || inst.is_sprite_quad || inst.is_projected_decal ||
                           inst.thing_opacity<0.999f || inst.effective_geometry_mode<3U)continue;
                        bool const solid=inst.effective_geometry_mode==3U;
                        auto const key=std::make_pair(reinterpret_cast<uintptr_t>(inst.geometry.get()),solid);
                        auto it=geometry_memo.find(key);
                        if(it==geometry_memo.end()) {
                            bool const geometry_ok=reflection_capture_gpu_group_geometry(*inst.geometry,solid);
                            bool material_ok=false;
                            if(geometry_ok)for(auto const& group:inst.geometry->cached_group_submissions())
                                if(gpu_capture_material_eligible(group.capture_keys[solid?1U:0U])) {
                                    material_ok=true;break;
                                }
                            if(!geometry_ok)++gpu_geometry_rejected;
                            else if(!material_ok)++gpu_material_rejected;
                            it=geometry_memo.emplace(key,geometry_ok && material_ok).first;
                        }
                        if(!it->second)continue;
                        if(gpu_3do_gl_cache.find(inst.id)==gpu_3do_gl_cache.end()) {
                            ++gpu_residency_rejected;continue;
                        }
                        gpu_geometry_eligible[i]=1U;
                        ++gpu_geometry_candidates;
                    }
                    reflection_group_compute.begin_plane_cache_frame();
                    if(profile_shared)shared_capture_profile_window.gpu_group_eligibility_ns+=
                        elapsed_profile_ns(eligibility_started,profile_clock::now());
                }
                bool capture_parallel=false,capture_visibility_ready=false;
                size_t capture_parallel_work=0U;
                uint64_t capture_parallel_wall_us=0U;
                if(execution.precompute) {
                    size_t group_work=0;
                    for(auto const *inst:capture_models)
                        if(inst->geometry)group_work+=inst->geometry->groups.size();
                    capture_parallel_work=size_t(face_count)*
                        (group_work+reflection_world_buckets.size());
                    if(capture_parallel_work>=512U) {
                        std::array<gpu_3do_matrix34,6> capture_views{};
                        std::array<gpu_3do_native_frustum,6> capture_frusta{};
                        bool views_ready=true;
                        for(int f=0;f<face_count;++f) {
                            auto const c=make_cube_reflection_camera(focus,unsigned(f));
                            if(!c.valid) {views_ready=false;break;}
                            auto const projection=make_offscreen_capture_projection(
                                capture_side,capture_side,c.fov,0.0f,far_plane);
                            if(!projection.valid) {views_ready=false;break;}
                            capture_views[size_t(f)]=planar_camera_native_view(c);
                            auto &fr=capture_frusta[size_t(f)];
                            fr=frame_world_cache_camera.frustum;
                            fr.clip_far=0;
                            fr.near_plane=0.01f;
                            fr.far_plane=far_plane;
                            fr.far_left=-projection.half_horizontal;
                            fr.right=projection.half_horizontal;
                            fr.far_top=projection.half_horizontal;
                            fr.bottom=-projection.half_horizontal;
                        }
                        if(views_ready) {
                            auto const parallel_started=profile_clock::now();
                            trace_phase("prepare_begin",-1);
                            try {
                                auto const count=capture_models.size();
                                reflection_world_buckets.flatten(probe_world_indices);
                                auto const world_count=probe_world_indices.size();
                                capture_model_visibility.resize(size_t(face_count)*count);
                                capture_world_visibility.resize(size_t(face_count)*world_count);
                                // Identical immutable inputs and indexed
                                // outputs, irrespective of the executor.
                                auto prepare_lane=[&](unsigned lane,unsigned lanes) {
                                    for(size_t job=lane;job<size_t(face_count)*count;job+=lanes) {
                                        size_t const f=job/count;
                                        prepare_reflection_capture_parallel_visibility(
                                            *capture_models[job%count],
                                            capture_views[f],capture_frusta[f],
                                            capture_model_distance_limits[job%count],
                                            capture_model_visibility[job],accept_whole_mesh,true,compact_visibility,prepare_batches,
                                            gpu_capture_groups && gpu_geometry_eligible[job%count]!=0U,
                                            the_config->experimental_gpu_reflection_frustum,
                                            the_config->experimental_gpu_reflection_radial,
                                            &capture_model_depth_limits[job%count]);
                                    }
                                    for(size_t job=lane;job<size_t(face_count)*world_count;job+=lanes) {
                                        size_t const f=job/world_count;
                                        size_t const index=probe_world_indices[job%world_count];
                                        auto const &surface=cache.mesh.surfaces[index];
                                        auto const &portal=cube_visibility[f];
                                        auto &reason=capture_world_visibility[job];
                                        if(portal.valid &&
                                           (surface.surface_index>=portal.surfaces.size() ||
                                            !portal.surfaces[surface.surface_index])) {
                                            reason=reflection_capture_cull::portal;
                                        } else reason=reflection_capture_bounds_reason(
                                            capture_views[f],capture_frusta[f],0.0f,
                                            surface.bounds_min,surface.bounds_max);
                                    }
                                };
                                if(execution.workers) {
                                    if(!cpu_visibility_workers)
                                        cpu_visibility_workers=std::make_unique<cpu_render_workers>(
                                            unsigned(the_config->render_worker_threads));
                                    auto &workers=*cpu_visibility_workers;
                                    if(workers.available()) {
                                        auto const lanes=workers.lane_count();
                                        capture_visibility_ready=workers.execute(
                                            [&](unsigned lane){prepare_lane(lane,lanes);});
                                        capture_parallel=capture_visibility_ready;
                                    }
                                }
                                // Explicit serial preparation uses the same
                                // function; auto retains failure fallback.
                                if(!execution.workers ||
                                   (!capture_visibility_ready &&
                                    the_config->experimental_reflection_submission_mode>=1)) {
                                    prepare_lane(0U,1U);
                                    capture_visibility_ready=true;
                                }
                            } catch(...) {
                                capture_parallel=false;capture_visibility_ready=false;
                                LOG_WARNING("REFLECTION preparation failed; conventional fallback");
                            }
                            capture_parallel_wall_us=elapsed_profile_us(parallel_started,profile_clock::now());
                            if(profile_shared) {
                                auto &diag=shared_capture_profile_window;
                                ++diag.visibility_dispatches;
                                if(!capture_visibility_ready)++diag.visibility_failures;
                                diag.visibility_dispatch_us+=capture_parallel_wall_us;
                            }
                            trace_phase(capture_visibility_ready?"prepare_ready":"prepare_fallback",-1);
                        }
                    }
                }
                // Snapshot immutable base eligibility and native owner sectors
                // once for this shared refresh. Only portal-mask membership
                // changes between cube faces. Never retain native data across
                // refreshes or use this path for individual/global captures.
                bool const compact_cpu_list=gpu_capture_groups && capture_visibility_ready &&
                    the_config->experimental_gpu_reflection_cpu_list;
                struct capture_owner_sector {
                    uint32_t sector=0;
                    bool known=false;
                };
                struct capture_cpu_eligibility {
                    capture_owner_sector owner{};
                    bool eligible=false;
                };
                std::vector<capture_cpu_eligibility> cpu_eligibility;
                std::vector<size_t> cpu_remaining;
                if(compact_cpu_list) {
                    auto const started=profile_clock::now();
                    std::unordered_map<uint64_t,capture_owner_sector> owner_sectors;
                    cpu_eligibility.reserve(capture_models.size());
                    cpu_remaining.reserve(capture_models.size());
                    for(auto const* source:capture_models) {
                        auto const& inst=*source;
                        capture_cpu_eligibility e{};
                        e.eligible=capture_preeligible(inst);
                        if(e.eligible && inst.shadow_owner) {
                            auto it=owner_sectors.find(inst.shadow_owner);
                            if(it==owner_sectors.end()) {
                                capture_owner_sector s{};
                                uintptr_t const source_thing=
                                    uintptr_t(uint32_t(inst.shadow_owner>>32U));
                                if(planar_reflection_valid_native_pointer(source_thing)) {
                                    ++gpu_cpu_list_owner_reads;
                                    s.known=read_portals(source_thing+0x5cU,&s.sector,4U);
                                }
                                it=owner_sectors.emplace(inst.shadow_owner,s).first;
                            }
                            e.owner=it->second;
                        }
                        cpu_eligibility.push_back(e);
                    }
                    if(profile_shared)gpu_cpu_list_prepare_ns+=
                        elapsed_profile_ns(started,profile_clock::now());
                }
                if(profile_shared)shared_capture_profile_window.visibility_ns+=
                    elapsed_profile_ns(visibility_started,profile_clock::now());
                // Keep scratch allocation capacity across all six faces.
                std::vector<GLsizei> counts;
                std::vector<void const *> offsets;
                std::vector<gpu_3do_group_submission const *>
                    model_group_scratch;
                // The same immutable candidate snapshot serves every face.
                // Upload only once before the first face, not six times.
                bool const audit_scene_ready=candidate.is_shared &&
                    the_config->experimental_gpu_visibility_audit && visibility_audit.ready() &&
                    visibility_audit.prepare(modern_gl::hiz_depth_pyramid::first_cube_view,
                        capture_models,
                        [](gpu_3do_instance const* inst)->gpu_3do_instance const& {return *inst;},
                        gpu_3do_present_serial);
                engine_camera first_camera{};
                bool all_faces_ready=true;
                bool shared_gpu_timing=false;
                {
                // Isolated, nonblocking GPU timestamp pair for Shared only.
                basic_presentation_gpu_profile<1>::completed_sample
                    shared_gpu_completed{};
                shared_gpu_timing=profile_shared &&
                    shared_capture_gpu_queries.begin(shared_gpu_completed);
                if(shared_gpu_completed.ready) {
                    shared_capture_gpu_ns_window+=
                        shared_gpu_completed.nanoseconds[0];
                    ++shared_capture_gpu_samples_window;
                }
                if(shared_gpu_completed.skipped)
                    ++shared_capture_gpu_busy_window;
                if(shared_gpu_timing)
                    shared_capture_gpu_queries.timestamp(0U,true);
                // A single GL snapshot for the full probe, not each face.
                // Per-face framebuffer/shader/depth initialization is kept.
                offscreen_capture_gl_scope restore;
                for(int face=0;face<face_count;++face) {
                    trace_phase("face_begin",face);
                    auto const camera=make_cube_reflection_camera(focus,unsigned(face));
                    if(!camera.valid) {all_faces_ready=false;break;}
                    if(face==0)first_camera=camera;
                    auto const view=planar_camera_native_view(camera);
                    auto const projection=make_offscreen_capture_projection(
                        capture_side,capture_side,camera.fov,0.0f,far_plane);
                    if(!projection.valid) {all_faces_ready=false;break;}
                    auto const &portal_visibility=cube_visibility[size_t(face)];
                    if(portal_visibility.valid)++portal_views_used;
                    auto const *thing_sector_mask=portal_visibility.valid &&
                        !portal_visibility.thing_sectors.empty()
                        ?&portal_visibility.thing_sectors:nullptr;
                    auto const *surface_mask=portal_visibility.valid
                        ?&portal_visibility.surfaces:nullptr;
                    gpu_3do_native_frustum frustum=
                        frame_world_cache_camera.frustum;
                    // Projection far remains independent of the radial world/Thing cutoff.
                    frustum.clip_far=0;
                    frustum.near_plane=0.01f;
                    frustum.far_plane=far_plane;
                    frustum.far_left=-projection.half_horizontal;
                    frustum.right=projection.half_horizontal;
                    frustum.far_top=projection.half_horizontal;
                    frustum.bottom=-projection.half_horizontal;
                    auto const &offscreen=capture_offscreen;
            glBindFramebuffer(GL_FRAMEBUFFER,probe_target->framebuffer());
            if(!probe_target->select_layer(face)) {all_faces_ready=false;break;}
            glViewport(0,0,capture_side,capture_side);
            glDisable(GL_BLEND);
            glDisable(GL_SCISSOR_TEST);
            glDisable(GL_STENCIL_TEST);
            glDisable(GL_POLYGON_OFFSET_FILL);
            glDisable(GL_FRAMEBUFFER_SRGB);
            glEnable(GL_DEPTH_TEST);
            glDepthFunc(GL_LESS);
            glDepthMask(GL_TRUE);
            gl::set_cull_face_enabled(true);
            gl::set_face_cull_mode(gl::face_mode::back);
            gl::set_front_face_raw(GL_CCW);
            glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
            // A globally captured EnvMap must remain opaque even where
            // sky faces or translucent surfaces are not rendered. Use fog
            // as an approximate environment background; never leak black.
            auto const background=get_fog_settings().color.value();
            glClearColor(candidate.is_global?background[0]:0.0f,
                         candidate.is_global?background[1]:0.0f,
                         candidate.is_global?background[2]:0.0f,
                         candidate.is_global?1.0f:0.0f);
            glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
            shader.use_program();
            // Initialize sampler types even when descriptor decoding is off.
            // The sky VAO has no world descriptors.
            shader.set_world_surface_descriptors(0);
            shader.set_projection(projection);
            shader.set_clip({{0.0f,0.0f,0.0f,0.0f}},false);
            auto const fog=get_fog_settings();
            auto const fi=fog.info.value(),fc=fog.color.value();
            shader.set_fog(make_point(fi[0],fi[1],
                the_config->enable_fog?fi[2]:0.0f,fog_density(fi)),
                make_point(fc[0],fc[1],fc[2]));
            jk_palette_effect effect{};
            if(!the_config->enable_sector_crossing_lighting ||
               native_sector_palette_mode().load(std::memory_order_relaxed)!=0)
                effect=read_native_jk_hardware_color_effects();
            shader.set_color_effects(
                make_point(float(effect.filter[0]),float(effect.filter[1]),
                    float(effect.filter[2]),effect.active?1.0f:0.0f),
                make_point(effect.tint[0],effect.tint[1],effect.tint[2],0.0f),
                make_point(effect.add[0]/255.0f,effect.add[1]/255.0f,
                    effect.add[2]/255.0f,effect.fade),
                authored_light_limit(the_config->enable_baked_overbright));
            // Keep MAT depth preference in Cube/Shared/EnvMap
            // captures; reuse the state while adjacent buckets share bias.
            gpu_cached_polygon_offset capture_depth_offset(0.0f,0.0f);
            // Reuse a material binding only while the shader and sampler
            // state stay unchanged.
            std::optional<std::pair<reflection_capture_material_key,bool>>
                last_submitted_material;
            auto submit_material=[&](gpu_3do_texture const &mat,bool solid,
                reflection_capture_material_key const &key,bool model) {
                // Captured shaders draw only base pigment, not nested
                // reflections. Other shiny cars remain opaque geometry.
                if((mat.special&&!mat.emissive_only) ||
                   mat.blend==material_blend_mode::fluid ||
                   mat.blend==material_blend_mode::multiply ||
                   mat.emissive_only ||
                   !std::isfinite(mat.opacity) || mat.opacity<0.999f)
                    return false;
                bool const textured=!solid && mat.albedo_source==1 &&
                                     mat.has_image;
                if(!textured && !(solid || mat.albedo_source==2))return false;
                capture_depth_offset.set(mat.depth_bias);
                auto const binding=std::make_pair(key,model);
                if(last_submitted_material &&
                   *last_submitted_material==binding)return true;
                gl::set_active_texture_unit(0);
                gl::bind_texture(gl::texture_bind_target::texture_2d,
                    textured?mat.texture:gl::default_texture);
                gl::set_active_texture_unit(1);
                gl::bind_texture(gl::texture_bind_target::texture_2d,
                    mat.has_emission?mat.emission:gl::default_texture);
                shader.set_material(mat.width,mat.height,mat.tint,
                    mat.albedo_scroll,textured,
                    (mat.masked||mat.alpha||mat.dithered)?
                       mat.alpha_cutoff:0.0f);
                shader.set_emission(mat.has_emission,
                                    mat.emission_factor,
                                    mat.emissive_scroll,false);
                gl::set_active_texture_unit(0);
                last_submitted_material=binding;
                return true;
            };
            size_t world_drawn=0,model_drawn=0;
            auto const sky_started=profile_shared
                ?profile_clock::now():profile_clock::time_point{};
            draw_reflection_capture_sky(shader,camera,view,frustum,
                projection,capture_side,capture_side,
                {{0.0f,0.0f,0.0f,0.0f}},false,false,
                surface_mask);
            if(profile_shared)shared_capture_profile_window.cpu_ns[2]+=
                elapsed_profile_ns(sky_started,profile_clock::now());
            shader.set_world_surface_descriptors(cache.descriptor_mode);
            cache.bind_surface_descriptors();
            gl::set_front_face_raw(GL_CCW);
            shader.set_modelview(view,false);
            shader.set_thing_fade(1.0f,0);
            gl::bind_vertex_array(cache.vao);
            // Independently clipped portal sectors filter the world, while
            // unknown/ambiguous eyes fail open to whole-world frustum tests.
            // This never reuses the primary camera's visible sectors.
            // Material buckets are already sorted and immutable. Only face
            // visibility and transformed geometry bounds vary per direction.
            auto const world_started=profile_shared
                ?profile_clock::now():profile_clock::time_point{};
            size_t visibility_slot=size_t(face)*reflection_world_buckets.size();
            std::vector<GLsizei> radial_counts;
            std::vector<void const *> radial_offsets;
            for(auto const &bucket:reflection_world_buckets.buckets()) {
                counts.clear();offsets.clear();radial_counts.clear();radial_offsets.clear();
                for(size_t const index:bucket.surfaces) {
                    auto const &surface=cache.mesh.surfaces[index];
                    if(capture_visibility_ready) {
                        auto const reason=capture_world_visibility[visibility_slot++];
                        if(reason!=reflection_capture_cull::visible) {
                            if(reason==reflection_capture_cull::frustum)
                                ++total_world_bounds_culled;
                            continue;
                        }
                    } else {
                    if(surface_mask &&
                       (surface.surface_index>=surface_mask->size() ||
                        !(*surface_mask)[surface.surface_index]))continue;
                    if(gpu_3do_batch_outside_frustum(
                            frustum,view,surface.bounds_min,surface.bounds_max)) {
                        ++total_world_bounds_culled;continue;
                    }
                    }
                    bool const crossing=!capture_world_ranges.empty() &&
                        surface.surface_index<capture_world_ranges.size() &&
                        capture_world_ranges[surface.surface_index]==radial_range::intersecting;
                    auto &selected_counts=crossing?radial_counts:counts;
                    auto &selected_offsets=crossing?radial_offsets:offsets;
                    selected_counts.push_back(GLsizei(surface.count));
                    selected_offsets.push_back(reinterpret_cast<void const *>(
                        uintptr_t(surface.first_index)*sizeof(uint32_t)));
                }
                if(counts.empty() && radial_counts.empty())continue;
                auto const &mat=resolve_capture_material(bucket.key);
                bool const solid=std::get<2>(bucket.key);
                if(!submit_material(mat,solid,bucket.key,false))continue;
                auto submit_ranges=[&](auto const &ns,auto const &os,auto const &params) {
                    if(ns.empty())return;
                    shader.set_radial_clip(params);
                    glMultiDrawElements(GL_TRIANGLES,ns.data(),
                        GL_UNSIGNED_INT,os.data(),GLsizei(ns.size()));
                    if(profile_shared) {
                        ++shared_capture_profile_window.world_batches;
                        shared_capture_profile_window.world_ranges+=ns.size();
                    }
                    world_drawn+=ns.size();
                };
                submit_ranges(counts,offsets,no_radial_clip);
                submit_ranges(radial_counts,radial_offsets,world_radial_params);
            }
            if(profile_shared)shared_capture_profile_window.cpu_ns[3]+=
                elapsed_profile_ns(world_started,profile_clock::now());
            struct capture_instance_member {
                gpu_3do_instance const *instance;
                reflection_capture_parallel_visibility const *visibility;
                std::array<float,3> radial_clip{};
            };
            struct capture_instance_bucket {
                std::vector<capture_instance_member> members;
                bool reversed=false,worthwhile=false,submitted=false;
                int ssbo_offset=-1;
            };
            std::vector<capture_instance_bucket> instance_buckets;
            std::vector<std::pair<size_t,size_t>> instance_source_order;
            std::unordered_multimap<uint64_t,size_t> instance_bucket_lookup;
            // Preserve the original six-vec4 capture record, including the
            // per-instance ambient, effective light mode and sector/CMP tints.
            auto pack_capture_member=[](float *d,capture_instance_member const &member) {
                auto const &m=member.visibility->modelview;
                auto const &source=*member.instance;
                for(size_t axis=0;axis<4U;++axis)
                    for(size_t k=0;k<3U;++k)d[4U*axis+k]=m[3U*axis+k];
                d[3]=source.ambient;
                d[7]=float(source.effective_light_mode);
                d[11]=member.radial_clip[0];d[15]=member.radial_clip[1];d[19]=member.radial_clip[2];
                for(size_t k=0;k<3U;++k) {
                    d[16U+k]=source.colormap_tint[k];
                    d[20U+k]=source.sector_tint[k];
                }
            };
            auto submit_model=[&](gpu_3do_instance const &inst,
                gpu_3do_matrix34 const &modelview,
                reflection_capture_prepared_batches const *prepared,
                std::vector<gpu_3do_group_submission const *> const &model_group_scratch,
                std::vector<capture_instance_member> const *members,
                size_t first_member,size_t instance_count,
                std::array<float,3> const &radial,int ssbo_offset=-1) {
                bool const force_solid=inst.effective_geometry_mode==3U;
                auto group_key=[force_solid](gpu_3do_group_submission const *entry)
                    ->gpu_3do_group_submission::capture_key const & {
                    return entry->capture_keys[force_solid?1U:0U];
                };
                auto it=gpu_3do_gl_cache.find(inst.id);
                if(it==gpu_3do_gl_cache.end()) {
                    if(gpu_3do_gl_cache.size()>=8192U)return;
                    it=gpu_3do_gl_cache.emplace(inst.id,
                        std::make_unique<gpu_3do_gl_mesh>(
                            *inst.geometry,
                            the_config->profile_renderer
                                ?&packed_3do_upload_profile:nullptr,
                            pool_for(inst))).first;
                }
                // The normal view and shadow passes update last_drawn, but
                // offscreen-only meshes may be invisible to both. Without
                // this touch, the periodic 16-frame sweep immediately evicts
                // actively used capture meshes, forcing repeated GL uploads.
                // A capture counts as genuine mesh use, not a speculative
                // acquisition. Keep the ordinary 256-frame expiration policy.
                gpu_3do_last_drawn[inst.id]=gpu_3do_present_serial;
                shader.set_modelview(modelview,true,
                                     it->second->vertex_format);
                shader.set_radial_clip(radial);
                shader.set_model_lighting(inst.ambient,inst.effective_light_mode,
                    make_point(inst.colormap_tint[0],inst.colormap_tint[1],
                               inst.colormap_tint[2]),
                    make_point(inst.sector_tint[0],inst.sector_tint[1],
                               inst.sector_tint[2]));
                if(instance_count>1U) {
                    if(ssbo_offset>=0) {
                        shader.set_capture_buffered_instances(ssbo_offset,instance_count);
                    } else {
                        std::array<float,24U*planar_reflection_capture_shader::max_capture_instances> data{};
                        for(size_t n=0;n<instance_count;++n)
                            pack_capture_member(data.data()+24U*n,(*members)[first_member+n]);
                        shader.set_capture_instances(data,instance_count);
                    }
                }
                shader.set_thing_fade(1.0f,0);
                // Bind the correct VAO only at submission time, not at
                // mesh entry; consecutive pooled draws can retain the page.
                // Leave the disabled/local-capture baseline unchanged.
                if(!indirect_draw.capture_active())gl::bind_vertex_array(it->second->vao);
                // Keep the projection-specific front convention, but use
                // the same mirrored-Thing CullFace policy as the main view.
                gl::set_front_face_raw(GL_CCW);
                gl::set_face_cull_mode(gpu_3do_reversed_winding(inst.transform)
                    ?gl::face_mode::front:gl::face_mode::back);
                // Keep source order for exactly coplanar alpha cutouts.
                size_t const item_count=prepared?prepared->runs.size():model_group_scratch.size();
                for(size_t i=0;i<item_count;) {
                    auto const &key=prepared?prepared->runs[i].key:group_key(model_group_scratch[i]);
                    size_t group_end=i+1U;
                    while(group_end<item_count &&
                          (prepared?prepared->runs[group_end].key:
                              group_key(model_group_scratch[group_end]))==key)
                        ++group_end;
                    reflection_capture_material_key const material_key{
                        std::get<0>(key),std::get<1>(key),
                        std::get<2>(key)};
                    bool const solid=std::get<2>(key);
                    auto const &mat=resolve_capture_material(material_key);
                    if(submit_material(mat,solid,material_key,true)) {
                        if(std::get<3>(key))gl::set_cull_face_enabled(false);
                        else gl::set_cull_face_enabled(true);
                        GLsizei const *draw_counts=nullptr;
                        void const *const *draw_offsets=nullptr;
                        size_t draw_range_count=0U;
                        if(prepared) {
                            auto const first=prepared->runs[i].first;
                            auto const &last=prepared->runs[group_end-1U];
                            draw_range_count=last.first+last.count-first;
                            draw_counts=prepared->counts.data()+first;
                            auto const &prepared_offsets=it->second->packed_index_format
                                ?prepared->offsets16:prepared->offsets32;
                            draw_offsets=prepared_offsets.data()+first;
                            // Prepared batches hold mesh-local byte offsets.
                            // Rebase even when indirect rendering is disabled.
                            if(it->second->pooled.page) {
                                offsets.clear();offsets.reserve(draw_range_count);
                                uintptr_t const base=it->second->index_offset(0);
                                for(size_t k=0;k<draw_range_count;++k)
                                    offsets.push_back(reinterpret_cast<void const*>(
                                        base+reinterpret_cast<uintptr_t>(draw_offsets[k])));
                                draw_offsets=offsets.data();
                            }
                        } else {
                            counts.clear();offsets.clear();
                            for(size_t k=i;k<group_end;++k) {
                                auto const *group=model_group_scratch[k];
                                counts.push_back(GLsizei(group->index_count));
                                offsets.push_back(
                                    reinterpret_cast<void const *>(
                                        it->second->index_offset(
                                            group->index_offset_bytes/sizeof(uint32_t))));
                            }
                            draw_counts=counts.data();draw_offsets=offsets.data();
                            draw_range_count=counts.size();
                        }
                        // Isolation modes also check the exact final EBO
                        // ranges before *direct* GL submission. An indirect
                        // validation failure must not replay invalid ranges
                        // through the direct fallback. The automatic mode
                        // retains the original hot path for performance A/B.
                        if(the_config->experimental_reflection_submission_mode>=0) {
                            bool valid=draw_range_count<=size_t(std::numeric_limits<GLsizei>::max()) &&
                                instance_count<=size_t(std::numeric_limits<GLsizei>::max());
                            for(size_t k=0;valid && k<draw_range_count;++k) {
                                uint32_t first=0U;
                                valid=draw_counts[k]>=0 && modern_gl::indirect_mesh_range(
                                    reinterpret_cast<uintptr_t>(draw_offsets[k]),
                                    it->second->index_stride,it->second->pooled.first_index,
                                    it->second->num_indices,uint32_t(draw_counts[k]),first);
                                if(!valid)LOG_WARNING("REFLECTION unsafe index range skipped frame=",
                                    gpu_3do_present_serial," face=",face," mesh=",inst.id,
                                    " offset=",reinterpret_cast<uintptr_t>(draw_offsets[k]),
                                    " count=",draw_counts[k]," mesh_indices=",it->second->num_indices);
                            }
                            if(!valid) {
                                i=group_end;
                                continue;
                            }
                        }
                        if(instance_count>1U) {
                            // Preserve the exact selected sequence and
                            // instance uniforms; merge only profitable MDI.
                            indirect_draw.submit_capture(*it->second,draw_counts,
                                draw_offsets,draw_range_count,instance_count);
                            model_drawn+=draw_range_count*instance_count;
                            total_model_batches+=draw_range_count;
                            if(profile_shared) {
                                auto &diag=shared_capture_profile_window;
                                diag.model_batches+=draw_range_count;
                                diag.model_ranges+=draw_range_count*instance_count;
                                diag.instance_draws+=draw_range_count;
                                diag.instance_ranges+=draw_range_count*instance_count;
                                diag.instance_baseline_batches+=instance_count;
                            }
                            i=group_end;
                            continue;
                        }
                        if(profile_shared) {
                            auto &diag=shared_capture_profile_window;
                            ++diag.model_batches;
                            diag.model_ranges+=draw_range_count;
                        }
                        indirect_draw.submit_capture(*it->second,draw_counts,
                            draw_offsets,draw_range_count,1U);
                        model_drawn+=draw_range_count;
                        ++total_model_batches;
                    }
                    i=group_end;
                }
                if(instance_count>1U)shader.set_capture_instances({},0U);
            };
            auto flush_instance_buckets=[&] {
                if(instance_buckets.empty())return;
                constexpr size_t limit=planar_reflection_capture_shader::max_capture_instances;
                for(auto &bucket:instance_buckets) {
                    auto const &b=bucket.members.front().visibility->batches;
                    size_t material_batches=0U;
                    for(size_t i=0;i<b.runs.size();++i)
                        if(i==0U || b.runs[i].key!=b.runs[i-1U].key)++material_batches;
                    bucket.worthwhile=reflection_capture_instancing_worthwhile(
                        bucket.members.size(),b.counts.size(),material_batches,limit);
                    if(profile_shared) {
                        auto &diag=shared_capture_profile_window;
                        ++diag.instance_buckets;
                        diag.instance_candidates+=bucket.members.size();
                    }
                }
                // Upload once for this ordered flush, rather than once per
                // uniform batch. Keep identical bucket/chunk sizes for A/B.
                // This is a separate fenced stream: no main-camera slot can
                // be recycled while a reflection face is still using it.
                modern_gl::instance_stream::lease capture_lease(capture_instance_stream);
                bool capture_buffered=false;
                if(modern_gl::instance_ssbo_bytes) {
                    size_t const max_records=modern_gl::instance_ssbo_bytes/(24U*sizeof(float));
                    size_t records=0;
                    bool fits=true;
                    for(auto const &bucket:instance_buckets) {
                        if(!bucket.worthwhile)continue;
                        if(bucket.members.size()>max_records-records) {fits=false;break;}
                        records+=bucket.members.size();
                    }
                    if(fits && records) {
                        static thread_local std::vector<std::array<float,24>> packed;
                        packed.clear();
                        packed.reserve(records);
                        for(auto &bucket:instance_buckets) {
                            if(!bucket.worthwhile)continue;
                            bucket.ssbo_offset=int(packed.size()*6U);
                            for(auto const &member:bucket.members) {
                                packed.emplace_back(std::array<float,24>{});
                                pack_capture_member(packed.back().data(),member);
                            }
                        }
                        size_t const bytes=packed.size()*sizeof(packed[0]);
                        modern_gl::instance_stream::clear_errors();
                        if(the_config->experimental_persistent_instance_buffer) {
                            capture_lease.index=capture_instance_stream.upload(
                                packed.data(),bytes,modern_gl::instance_ssbo_bytes);
                            if(capture_lease.index>=0)
                                capture_buffered=modern_gl::bind_instance_ssbo(
                                    modern_gl::capture_instance_binding,
                                    capture_instance_stream.buffer(capture_lease.index));
                        }
                        if(!capture_buffered) {
                            modern_gl::instance_stream::clear_errors();
                            if(!capture_instance_buffer)glGenBuffers(1,&capture_instance_buffer);
                            if(capture_instance_buffer) {
                                glBindBuffer(modern_gl::shader_storage_buffer,capture_instance_buffer);
                                glBufferData(modern_gl::shader_storage_buffer,GLsizeiptr(bytes),
                                    packed.data(),GL_STREAM_DRAW);
                                if(glGetError()==GL_NO_ERROR)
                                    capture_buffered=modern_gl::bind_instance_ssbo(
                                        modern_gl::capture_instance_binding,capture_instance_buffer);
                                glBindBuffer(modern_gl::shader_storage_buffer,0);
                            }
                        }
                        if(capture_buffered) {
                            ++capture_ssbo_uploads;
                            capture_ssbo_bytes+=bytes;
                        } else ++capture_ssbo_fallbacks;
                    } else if(!fits)++capture_ssbo_fallbacks;
                }
                size_t const chunk_limit=reflection_capture_instance_chunk_limit(limit,capture_buffered,
                    the_config->experimental_reflection_ssbo_large_batches);
                std::vector<gpu_3do_group_submission const *> const unused_groups;
                // Unprofitable buckets are replayed at their original
                // positions; profitable ones draw at their first occurrence.
                for(auto const &pos:instance_source_order) {
                    auto &bucket=instance_buckets[pos.first];
                    if(!bucket.worthwhile) {
                        auto const &member=bucket.members[pos.second];
                        submit_model(*member.instance,member.visibility->modelview,
                            &member.visibility->batches,unused_groups,nullptr,0U,1U,member.radial_clip);
                        continue;
                    }
                    if(bucket.submitted)continue;
                    bucket.submitted=true;
                    instance_chunks_saved+=(bucket.members.size()+limit-1U)/limit-
                        (bucket.members.size()+chunk_limit-1U)/chunk_limit;
                    for(size_t i=0;i<bucket.members.size();) {
                        size_t const n=(std::min)(chunk_limit,bucket.members.size()-i);
                        if(n>limit)++large_instance_chunks;
                        max_instance_chunk=(std::max)(max_instance_chunk,n);
                        auto const &member=bucket.members[i];
                        if(profile_shared && n>1U)
                            shared_capture_profile_window.instance_batched_meshes+=n;
                        submit_model(*member.instance,member.visibility->modelview,
                            &member.visibility->batches,unused_groups,&bucket.members,i,n,member.radial_clip,
                            capture_buffered?bucket.ssbo_offset+int(i*6U):-1);
                        i+=n;
                    }
                }
                instance_source_order.clear();
                instance_bucket_lookup.clear();
                instance_buckets.clear();
            };
            auto capture_model_eligible=[&](gpu_3do_instance const &inst)->bool {
                if(!capture_preeligible(inst))return false;
                // The same static+motion eligibility applies to
                // primary-camera instances, which bypass offscreen discovery.
                if(candidate.is_global &&
                   !capture_static_owner(inst.shadow_owner))return false;
                // Main-view GPU fallback nodes are also filtered by this
                // capture's sector mask. Unknown Thing pointers fail open.
                if(thing_sector_mask && inst.shadow_owner) {
                    uintptr_t const source_thing=
                        uintptr_t(uint32_t(inst.shadow_owner>>32U));
                    uint32_t source_sector=0U;
                    if(planar_reflection_valid_native_pointer(source_thing) &&
                       read_portals(source_thing+0x5cU,&source_sector,4U) &&
                       !portals.thing_sector_visible(
                           source_sector,*thing_sector_mask))
                        return false;
                }
                return true;
            };
            auto cached_model_eligible=[&](size_t i) {
                auto const& e=cpu_eligibility[i];
                return e.eligible && (!thing_sector_mask || !e.owner.known ||
                    portals.thing_sector_visible(e.owner.sector,*thing_sector_mask));
            };
            auto draw_model=[&](gpu_3do_instance const &inst,size_t model_index,
                                bool eligibility_checked=false) {
                if(!eligibility_checked && !capture_model_eligible(inst))return;
                if(capture_visibility_ready) {
                    auto &prepared_visibility=capture_model_visibility[size_t(face)*capture_models.size()+model_index];
                    if(prepared_visibility.gpu_deferred) {
                        ++gpu_reflection_fallback_meshes;
                        prepare_reflection_capture_parallel_visibility(inst,view,frustum,
                            capture_model_distance_limits[model_index],prepared_visibility,
                            accept_whole_mesh,true,compact_visibility,prepare_batches,false,false,false,
                             &capture_model_depth_limits[model_index]);
                    }
                }
                auto const *parallel=capture_visibility_ready &&
                    capture_model_visibility[
                        size_t(face)*capture_models.size()+model_index].ready
                    ?&capture_model_visibility[
                        size_t(face)*capture_models.size()+model_index]
                    :nullptr;
                auto const modelview=parallel?parallel->modelview:
                    gpu_3do_native_modelview(view,inst.transform);
                if(!gpu_3do_matrix_finite(modelview))return;
                float const model_distance_limit=
                    capture_model_distance_limits[model_index];
                auto const &model_depth=capture_model_depth_limits[model_index];
                if(parallel && parallel->mesh!=reflection_capture_cull::visible) {
                    total_model_groups_culled+=inst.geometry->groups.size();
                    if(profile_shared) {
                        auto &diag=shared_capture_profile_window;
                        ++diag.whole_mesh_rejections;
                        diag.group_walks_avoided+=inst.geometry->groups.size();
                    }
                    return;
                }
                std::array<float,3> mesh_min{},mesh_max{};
                bool mesh_inside=parallel && parallel->mesh_inside;
                bool mesh_range_inside=parallel && parallel->mesh_range_inside;
                if(!parallel && inst.geometry->cached_group_bounds(mesh_min,mesh_max)) {
                    bool const outside=reflection_capture_bounds_reason(
                        modelview,frustum,model_distance_limit,
                        mesh_min,mesh_max,accept_whole_mesh?&mesh_inside:nullptr,
                        accept_whole_mesh?&mesh_range_inside:nullptr,false,false,&model_depth)
                        !=reflection_capture_cull::visible;
                    if(outside) {
                        total_model_groups_culled+=inst.geometry->groups.size();
                        if(profile_shared) {
                            auto &diag=shared_capture_profile_window;
                            ++diag.whole_mesh_rejections;
                            diag.group_walks_avoided+=inst.geometry->groups.size();
                        }
                        return;
                    }
                }
                if(profile_shared) {
                    auto &diag=shared_capture_profile_window;
                    if(mesh_inside)++diag.accepted_meshes;
                    if(mesh_range_inside)++diag.range_accepted_meshes;
                    if(parallel) {
                        diag.frustum_tests_avoided+=parallel->group_frustum_tests_avoided;
                        diag.range_tests_avoided+=parallel->group_range_tests_avoided;
                    }
                }
                // Like the main-camera path, transform the local eye once
                // per model, not once for every opaque material group.
                std::array<float,3> local_eye{};
                bool const has_local_eye=!parallel &&
                    gpu_3do_local_eye(modelview,local_eye);
                // Capture blending is disabled. Shared capture sorts only
                // uninterrupted fully opaque runs. Alpha-tested groups keep
                // authored order; Cube/EnvMap behavior is unchanged.
                model_group_scratch.clear();
                bool const force_solid=inst.effective_geometry_mode==3U;
                auto const &submission=inst.geometry->cached_group_submissions();
                auto group_key=[force_solid](
                    gpu_3do_group_submission const *entry)
                    ->gpu_3do_group_submission::capture_key const & {
                    return entry->capture_keys[force_solid?1U:0U];
                };
                auto const *prepared=parallel && parallel->batches.ready
                    ?&parallel->batches:nullptr;
                auto opaque_capture_key=[&](gpu_3do_group_submission::capture_key const &key) {
                    reflection_capture_material_key const mat_key{
                        std::get<0>(key),std::get<1>(key),std::get<2>(key)};
                    auto const &mat=resolve_capture_material(mat_key);
                    return !mat.alpha && !mat.masked && !mat.dithered &&
                        !mat.special && !mat.emissive_only &&
                        mat.blend!=material_blend_mode::fluid &&
                        mat.blend!=material_blend_mode::multiply &&
                        std::isfinite(mat.opacity) && mat.opacity>=0.999f;
                };
                reflection_capture_batch_order_stats prepared_order{};
                if(prepared && candidate.is_shared &&
                   !prepared->source_order_valid(opaque_capture_key,prepared_order)) {
                    if(profile_shared)++shared_capture_profile_window.prepared_order_fallbacks;
                    prepared=nullptr;
                }
                if(parallel && parallel->compact_ready) {
                    // Submission metadata is cached in native group order.
                    // Keep the original opaque-span ordering/barriers below;
                    // the worker list changes only which groups we visit.
                    if(!prepared)for(auto index:parallel->visible_groups)
                        model_group_scratch.push_back(&submission[index]);
                    total_model_groups_culled+=parallel->range_rejected;
                    total_model_backface_culled+=parallel->backface_rejected;
                    if(profile_shared) {
                        auto &diag=shared_capture_profile_window;
                        auto const selected=parallel->visible_groups.size();
                        ++diag.compact_meshes;
                        diag.compact_groups_skipped+=submission.size()-selected;
                        // Count actual per-group serial visits, not ranges
                        // already represented in the worker's draw runs.
                        if(!prepared)diag.groups_checked+=selected;
                        diag.groups_selected+=selected;
                        if(prepared && selected) {
                            ++diag.prepared_meshes;
                            diag.prepared_ranges+=selected;
                        }
                    }
                } else for(auto const &entry:submission) {
                    auto const &group=inst.geometry->groups[entry.group_index];
                    if(profile_shared)
                        ++shared_capture_profile_window.groups_checked;
                    if(parallel) {
                        auto const reason=parallel->groups[entry.group_index];
                        if(reason!=reflection_capture_cull::visible) {
                            if(reason==reflection_capture_cull::range)
                                ++total_model_groups_culled;
                            if(reason==reflection_capture_cull::backface)
                                ++total_model_backface_culled;
                            continue;
                        }
                    } else {
                    bool const accepted_range=mesh_range_inside && group.count!=0U;
                    if(profile_shared && accepted_range)
                        ++shared_capture_profile_window.range_tests_avoided;
                    if(model_distance_limit>0.0f && !accepted_range &&
                       reflection_probe_bounds_outside_range(
                           modelview,group.bounds_min,group.bounds_max,
                           model_distance_limit,nullptr,&model_depth)) {
                        ++total_model_groups_culled;continue;
                    }
                    if(!(mesh_inside && group.count!=0U) &&
                       gpu_3do_batch_outside_frustum(
                           frustum,modelview,
                           group.bounds_min,group.bounds_max))continue;
                    if(profile_shared && mesh_inside && group.count!=0U)
                        ++shared_capture_profile_window.frustum_tests_avoided;
                    // Match the main-camera authored JK face-plane test.
                    if(has_local_eye && !(group.face_type&0x1U) &&
                       group.plane_count>0 &&
                       group.plane_start+group.plane_count<=
                           inst.geometry->face_planes.size()) {
                            bool any_visible=false;
                            for(uint32_t p=group.plane_start;
                                p<group.plane_start+group.plane_count;++p) {
                                auto const &plane=inst.geometry->face_planes[p];
                                if(gpu_3do_face_facing_camera(
                                       local_eye,plane.anchor,plane.normal)) {
                                    any_visible=true;
                                    break;
                                }
                            }
                            if(!any_visible) {
                                ++total_model_backface_culled;
                                continue;
                            }
                    }
                    }
                    model_group_scratch.push_back(&entry);
                    if(profile_shared)
                        ++shared_capture_profile_window.groups_selected;
                }
                // No drawable groups: skip GL cache lookup, shader uniforms,
                // VAO binding and material resolution for this 3DO node.
                if(prepared?prepared->counts.empty():model_group_scratch.empty())return;
                if(candidate.is_shared) {
                    if(!prepared)order_reflection_capture_opaque_spans(
                        model_group_scratch,
                        [&](gpu_3do_group_submission const *entry) {
                            if(entry->native_translucent)return false;
                            return opaque_capture_key(group_key(entry));
                        },
                        [&](gpu_3do_group_submission const *a,
                            gpu_3do_group_submission const *b) {
                            auto const &ak=group_key(a),&bk=group_key(b);
                            if(ak!=bk)return ak<bk;
                            return a->group_index<b->group_index;
                        });
                }
                auto const radial=mesh_range_inside?no_radial_clip:
                    model_depth.shader_parameters(model_distance_limit);
                // Cross-Thing reordering is experimental: capture has
                // depth writes and no blending, but equal-depth ties can
                // differ across distinct Things. Preserve order within each
                // mesh, require exact selected ranges, and never batch HUD,
                // sprites, decals, faded Things or a sorter fallback.
                if(instance_capture && prepared && inst.shadow_owner &&
                   !inst.transient_procedural) {
                    bool const reversed=gpu_3do_reversed_winding(inst.transform);
                    auto const hash=reflection_capture_instance_hash(
                        inst,parallel->visible_groups,reversed);
                    auto const candidates=instance_bucket_lookup.equal_range(hash);
                    size_t bucket_index=instance_buckets.size();
                    for(auto it=candidates.first;it!=candidates.second;++it) {
                        auto const &bucket=instance_buckets[it->second];
                        auto const &first=bucket.members.front();
                        if(reflection_capture_instance_compatible(
                            inst,parallel->visible_groups,reversed,
                            *first.instance,first.visibility->visible_groups,bucket.reversed)) {
                            bucket_index=it->second;break;
                        }
                    }
                    if(bucket_index==instance_buckets.size()) {
                        instance_buckets.push_back({{},reversed});
                        instance_bucket_lookup.emplace(hash,bucket_index);
                    }
                    auto &bucket=instance_buckets[bucket_index];
                    instance_source_order.emplace_back(bucket_index,bucket.members.size());
                    bucket.members.push_back({&inst,parallel,radial});
                    return;
                }
                // Do not reorder past a model using the original collector
                // or one which was deliberately excluded from instancing.
                flush_instance_buckets();
                submit_model(inst,modelview,prepared,model_group_scratch,nullptr,0U,1U,radial);
            };
            trace_phase("world_submitted",face);
            auto const models_started=profile_shared
                ?profile_clock::now():profile_clock::time_point{};
            {
                using compute=modern_gl::gpu_opaque_group_compute;
                compute::lease gpu_lease(reflection_group_compute);
                struct gpu_capture_run {
                    gpu_3do_group_submission::capture_key key{};
                    size_t first_job=0,job_count=0;
                };
                struct gpu_capture_batch {
                    std::vector<size_t> members;
                    std::vector<gpu_capture_run> runs;
                    size_t first_job=0,job_count=0;
                    gpu_3do_gl_mesh const* mesh=nullptr;
                    bool partial_frustum=false,partial_radial=false;
                };
                std::vector<gpu_capture_batch> gpu_batches;
                std::vector<int> gpu_member_batch;
                bool gpu_active=false;
                if(gpu_capture_groups && capture_visibility_ready) {
                    // The capture pass writes depth with blending disabled.
                    // Group compatible instances over the entire face.
                    // Draw the conventional sequence first, then GPU classes
                    // in first-occurrence order. Authored group order remains
                    // intact; equal-depth ties between Things can differ.
                    auto const plan_started=profile_shared
                        ?profile_clock::now():profile_clock::time_point{};
                    std::map<std::tuple<uint64_t,uintptr_t,bool,bool,bool,bool>,size_t> class_lookup;
                    cpu_remaining.clear();
                    for(size_t i=0;i<capture_models.size();++i) {
                        auto const& vis=capture_model_visibility[size_t(face)*capture_models.size()+i];
                        auto const& inst=*capture_models[i];
                        if(compact_cpu_list) {
                            ++gpu_cpu_list_candidates;
                            auto const route=reflection_capture_classify_cpu_route(
                                cached_model_eligible(i),vis);
                            if(route==reflection_capture_cpu_route::ineligible) {
                                ++gpu_cpu_list_ineligible;continue;
                            }
                            if(route==reflection_capture_cpu_route::whole_mesh_rejected) {
                                ++gpu_cpu_list_rejected;
                                auto const groups=inst.geometry->groups.size();
                                total_model_groups_culled+=groups;
                                if(profile_shared) {
                                    auto& diag=shared_capture_profile_window;
                                    ++diag.whole_mesh_rejections;
                                    diag.group_walks_avoided+=groups;
                                }
                                continue;
                            }
                            // Preserve original order until successful dispatch.
                            cpu_remaining.push_back(i);
                        } else {
                            if(vis.ready && vis.mesh!=reflection_capture_cull::visible)continue;
                        }
                        if(!vis.gpu_deferred)continue;
                        if(!compact_cpu_list && !capture_model_eligible(inst))continue;
                        bool const solid=inst.effective_geometry_mode==3U;
                        ++gpu_deferred_candidates;
                        // Geometry and capture materials were checked before worker deferral.
                        auto const mesh=gpu_3do_gl_cache.find(inst.id);
                        if(mesh==gpu_3do_gl_cache.end())continue;
                        bool const partial=!vis.mesh_inside;
                        bool const radial=capture_model_distance_limits[i]>0.0f && !vis.mesh_range_inside;
                        auto const class_key=std::make_tuple(inst.id,reinterpret_cast<uintptr_t>(inst.geometry.get()),
                            solid,gpu_3do_reversed_winding(inst.transform),partial,radial);
                        auto it=class_lookup.find(class_key);
                        if(it==class_lookup.end()) {
                            size_t const index=gpu_batches.size();
                            gpu_batches.emplace_back();
                            gpu_batches.back().mesh=mesh->second.get();
                            gpu_batches.back().partial_frustum=partial;
                            gpu_batches.back().partial_radial=radial;
                            it=class_lookup.emplace(class_key,index).first;
                        }
                        gpu_batches[it->second].members.push_back(i);
                    }
                    std::vector<compute::candidate> gpu_candidates;
                    std::vector<compute::job> jobs;
                    std::vector<std::array<float,4>> texels;
                    std::vector<compute::plane> const no_planes;
                    // Account for both instance records and compute-written
                    // membership before accepting a class. A large class
                    // should not force already accepted classes to fall back.
                    constexpr size_t max_capture_texels=4194304U;
                    size_t planned_texels=0U;
                    gpu_planned_batches+=gpu_batches.size();
                    for(auto &batch:gpu_batches) {
                        auto const& inst=*capture_models[batch.members.front()];
                        auto const& geo=*inst.geometry;
                        gpu_max_batch_members=(std::max)(gpu_max_batch_members,batch.members.size());
                        if(batch.members.size()==1U)++gpu_singleton_batches;
                        // Singletons also share this face's compute dispatch.
                        // Measure their cost before introducing a heuristic.
                        if(batch.members.size()>699050U-gpu_candidates.size() ||
                           geo.groups.size()>65536U-jobs.size() ||
                           batch.members.size()>(max_capture_texels-planned_texels)/6U) {
                            ++gpu_capacity_rejected;continue;
                        }
                        size_t const instance_texels=batch.members.size()*6U;
                        size_t const membership_per_job=(batch.members.size()+3U)/4U;
                        size_t const available_membership=max_capture_texels-planned_texels-instance_texels;
                        bool const solid=inst.effective_geometry_mode==3U;
                        auto const& meta=geo.cached_group_submissions();
                        size_t const first=jobs.size();
                        bool valid=true;
                        // Cache validated immutable ranges and authored material
                        // runs; live eligibility is still checked for this face.
                        auto const* plan=the_config->experimental_gpu_reflection_plan_cache
                            ?reflection_gpu_templates.get(inst.geometry,solid,
                                batch.mesh->index_stride,batch.mesh->pooled.first_index,
                                batch.mesh->num_indices,[&](gpu_3do_group const& group,uint32_t& first_index) {
                                    return modern_gl::indirect_mesh_range(batch.mesh->index_offset(group.offset),
                                        batch.mesh->index_stride,batch.mesh->pooled.first_index,
                                        batch.mesh->num_indices,group.count,first_index);
                                }):nullptr;
                        if(plan) {
                            // Resolve generation-dependent cache bases once
                            // per class, never store them in a persistent plan.
                            uint32_t plane_base=0,bounds_base=0;
                            bool have_planes=false,have_bounds=false;
                            for(auto const& run:plan->runs) {
                                if(!gpu_capture_material_eligible(run.key)) {
                                    gpu_skipped_material_groups+=run.count;continue;
                                }
                                for(size_t i=run.first;i<run.first+run.count;++i) {
                                    auto const& range=plan->ranges[i];
                                    if(!range.valid) {valid=false;break;}
                                    if(range.plane_count && !have_planes) {
                                        if(!reflection_group_compute.cached_plane_range(
                                            inst.geometry,0U,1U,plane_base)) {valid=false;break;}
                                        have_planes=true;
                                    }
                                    if((batch.partial_frustum || batch.partial_radial) && !have_bounds) {
                                        if(!reflection_group_compute.cached_reflection_bounds(
                                            inst.geometry,0U,bounds_base)) {valid=false;break;}
                                        have_bounds=true;
                                    }
                                    compute::job job{};
                                    job.input={uint32_t(gpu_candidates.size()),uint32_t(batch.members.size()),
                                        range.plane_count?plane_base+range.plane_start:0U,range.plane_count};
                                    job.output={0U,0U,range.index_count,range.first_index};
                                    if(have_bounds)job.merge[0]=bounds_base+range.group;
                                    if(batch.partial_radial)job.merge[3]=batch.partial_frustum?1U:3U;
                                    if(batch.runs.empty() || batch.runs.back().key!=run.key)
                                        batch.runs.push_back({run.key,jobs.size(),0U});
                                    ++batch.runs.back().job_count;
                                    jobs.push_back(job);
                                }
                                if(!valid)break;
                            }
                        } else
                        // Original path retained for A/B comparison and
                        // oversized templates. Preserve authored order.
                        for(auto const& entry:meta) {
                            auto const& key=entry.capture_keys[solid?1U:0U];
                            if(!gpu_capture_material_eligible(key)) {
                                ++gpu_skipped_material_groups;continue;
                            }
                            auto const& group=geo.groups[entry.group_index];
                            uint32_t first_index=0,plane_offset=0;
                            uint32_t const plane_count=(!(group.face_type&1U) &&
                                group.plane_start<=geo.face_planes.size() &&
                                group.plane_count<=geo.face_planes.size()-group.plane_start)?group.plane_count:0U;
                            if(!modern_gl::indirect_mesh_range(batch.mesh->index_offset(group.offset),
                                batch.mesh->index_stride,batch.mesh->pooled.first_index,
                                batch.mesh->num_indices,group.count,first_index) ||
                               !reflection_group_compute.cached_plane_range(inst.geometry,group.plane_start,plane_count,plane_offset)) {
                                valid=false;break;
                            }
                            compute::job job{};
                            job.input={uint32_t(gpu_candidates.size()),uint32_t(batch.members.size()),plane_offset,plane_count};
                            job.output={0U,0U,group.count,first_index};
                            if((batch.partial_frustum || batch.partial_radial) &&
                               !reflection_group_compute.cached_reflection_bounds(inst.geometry,
                                   entry.group_index,job.merge[0])) {
                                valid=false;break;
                            }
                            if(batch.partial_radial)job.merge[3]=batch.partial_frustum?1U:3U;
                            if(batch.runs.empty() || batch.runs.back().key!=key)
                                batch.runs.push_back({key,jobs.size(),0U});
                            ++batch.runs.back().job_count;
                            jobs.push_back(job);
                        }
                        if(!valid || jobs.size()==first) {
                            ++gpu_invalid_batches;
                            jobs.resize(first);batch.runs.clear();continue;
                        }
                        size_t const batch_jobs=jobs.size()-first;
                        if(batch_jobs>available_membership/membership_per_job) {
                            ++gpu_capacity_rejected;
                            jobs.resize(first);batch.runs.clear();continue;
                        }
                        planned_texels+=instance_texels+batch_jobs*membership_per_job;
                        batch.first_job=first;batch.job_count=batch_jobs;
                        for(auto index:batch.members) {
                            auto const& source=*capture_models[index];
                            auto const& vis=capture_model_visibility[size_t(face)*capture_models.size()+index];
                            compute::candidate record{};
                            std::array<float,3> eye{};
                            bool const has_eye=gpu_3do_local_eye(vis.modelview,eye);
                            record.eye={eye[0],eye[1],eye[2],
                                batch.partial_radial?capture_model_distance_limits[index]:0.0f};
                            record.meta={uint32_t(gpu_candidates.size()),has_eye?1U:0U,0U,0U};
                            gpu_candidates.push_back(record);
                            std::array<float,24> packed{};
                            auto const radial=vis.mesh_range_inside?no_radial_clip:
                                capture_model_depth_limits[index].shader_parameters(capture_model_distance_limits[index]);
                            pack_capture_member(packed.data(),{&source,&vis,radial});
                            for(size_t row=0;row<6U;++row)
                                texels.push_back({packed[row*4U],packed[row*4U+1U],packed[row*4U+2U],packed[row*4U+3U]});
                        }
                    }
                    size_t reserved=texels.size();
                    bool fits=reserved<=max_capture_texels;
                    for(auto &job:jobs) {
                        size_t const n=(size_t(job.input[1])+3U)/4U;
                        if(!fits || n>max_capture_texels-reserved){fits=false;break;}
                        job.output[0]=uint32_t(reserved*4U);
                        job.merge[2]=uint32_t(reserved);
                        reserved+=n;
                    }
                    std::vector<compute::texel_span> spans{{0U,0U,texels.size()}};
                    if(profile_shared)shared_capture_profile_window.gpu_group_plan_ns+=
                        elapsed_profile_ns(plan_started,profile_clock::now());
                    auto const dispatch_started=profile_shared
                        ?profile_clock::now():profile_clock::time_point{};
                    std::array<float,8> const gpu_frustum{{frustum.far_left,frustum.right,
                        frustum.far_top,frustum.bottom,frustum.near_plane,frustum.far_plane,
                        frustum.clip_far?1.0f:0.0f,0.0f}};
                    if(!jobs.empty())trace_phase("group_compute_begin",face);
                    bool const dispatched=fits && !jobs.empty() &&
                        reflection_group_compute.run(gpu_lease,gpu_candidates,no_planes,
                            jobs,texels,gpu_candidates.size(),6U,true,reserved,&spans,true,false,
                            (the_config->experimental_gpu_reflection_frustum ||
                             the_config->experimental_gpu_reflection_radial)?&gpu_frustum:nullptr);
                    if(!jobs.empty())trace_phase(dispatched?"group_compute_queued":"group_compute_fallback",face);
                    if(profile_shared && !jobs.empty())
                        shared_capture_profile_window.gpu_group_dispatch_ns+=
                            elapsed_profile_ns(dispatch_started,profile_clock::now());
                    if(dispatched) {
                        gpu_active=true;++gpu_reflection_faces;
                        gpu_member_batch.assign(capture_models.size(),-1);
                        for(size_t b=0;b<gpu_batches.size();++b)if(gpu_batches[b].job_count) {
                            auto const& batch=gpu_batches[b];
                            // Verify every run before removing its members from
                            // the conventional sequence. The capture material
                            // cache is immutable for the rest of this face.
                            bool materials_ready=true;
                            // Every emitted run was validated against the
                            // immutable refresh-local material cache.
                            if(!compact_cpu_list)for(auto const& run:batch.runs)
                                if(!gpu_capture_material_eligible(run.key)) {
                                    materials_ready=false;break;
                                }
                            if(!materials_ready) {
                                ++gpu_invalid_batches;continue;
                            }
                            gpu_reflection_meshes+=batch.members.size();
                            gpu_reflection_jobs+=batch.job_count;
                            if(batch.partial_frustum) {
                                gpu_partial_frustum_meshes+=batch.members.size();
                                gpu_partial_frustum_jobs+=batch.job_count;
                            }
                            if(batch.partial_radial) {
                                gpu_partial_radial_meshes+=batch.members.size();
                                gpu_partial_radial_jobs+=batch.job_count;
                            }
                            for(auto index:batch.members)gpu_member_batch[index]=int(b);
                        }
                    } else if(!jobs.empty()) {
                        ++gpu_dispatch_rejected_faces;
                    }
                }
                gpu_3do_indirect_cache::capture_scope indirect_scope(indirect_draw,candidate.is_shared);
                // Leave the conventional buckets uninterrupted by GPU
                // anchors. Their own ordering/fallback barriers still apply.
                trace_phase("model_submit_begin",face);
                auto const conventional_started=profile_shared
                    ?profile_clock::now():profile_clock::time_point{};
                if(compact_cpu_list) {
                    for(auto i:cpu_remaining)
                        if(reflection_capture_needs_cpu(i,gpu_active,gpu_member_batch)) {
                            ++gpu_cpu_list_draws;
                            draw_model(*capture_models[i],i,true);
                        }
                } else {
                    for(size_t i=0;i<capture_models.size();++i)
                        if(!gpu_active || gpu_member_batch[i]<0)
                            draw_model(*capture_models[i],i);
                }
                flush_instance_buckets();
                trace_phase("conventional_models_submitted",face);
                if(profile_shared)shared_capture_profile_window.gpu_group_conventional_ns+=
                    elapsed_profile_ns(conventional_started,profile_clock::now());
                auto const submit_started=profile_shared
                    ?profile_clock::now():profile_clock::time_point{};
                if(gpu_active)for(auto const& batch:gpu_batches) {
                    if(!batch.job_count)continue;
                    size_t const i=batch.members.front();
                    if(gpu_member_batch[i]<0)continue;
                    auto const& inst=*capture_models[i];
                    auto const& vis=capture_model_visibility[size_t(face)*capture_models.size()+i];
                    shader.set_modelview(vis.modelview,true,batch.mesh->vertex_format);
                    shader.set_radial_clip({});
                    gpu_3do_last_drawn[inst.id]=gpu_3do_present_serial;
                    shader.set_model_lighting(inst.ambient,inst.effective_light_mode,
                        make_point(inst.colormap_tint[0],inst.colormap_tint[1],inst.colormap_tint[2]),
                        make_point(inst.sector_tint[0],inst.sector_tint[1],inst.sector_tint[2]));
                    shader.set_thing_fade(1.0f,0);
                    gl::set_front_face_raw(GL_CCW);
                    gl::set_face_cull_mode(gpu_3do_reversed_winding(inst.transform)?gl::face_mode::front:gl::face_mode::back);
                    gl::bind_vertex_array(batch.mesh->vao);
                    GLint old_capture=0,old_generic=0;
                    glGetIntegeri_v(0x90D3,modern_gl::capture_instance_binding,&old_capture);
                    glGetIntegerv(0x90D3,&old_generic);
                    glBindBufferBase(modern_gl::shader_storage_buffer,modern_gl::capture_instance_binding,gpu_lease.membership_buffer());
                    shader.set_capture_buffered_instances(-2,1U);
                    gpu_lease.bind_commands();
                    for(auto const& run:batch.runs) {
                        auto const& key=run.key;
                        reflection_capture_material_key const mat_key{std::get<0>(key),std::get<1>(key),std::get<2>(key)};
                        auto const& mat=resolve_capture_material(mat_key);
                        submit_material(mat,std::get<2>(key),mat_key,true);
                        gl::set_cull_face_enabled(!std::get<3>(key));
                        modern_gl::api.multi_draw_elements_indirect(GL_TRIANGLES,batch.mesh->raw_index_type(),
                            reinterpret_cast<void const*>(run.first_job*sizeof(modern_gl::indexed_indirect_command)),
                            GLsizei(run.job_count),0);
                        ++gpu_reflection_calls;
                    }
                    gpu_lease.unbind_commands();
                    shader.set_capture_instances({},0U);
                    glBindBufferBase(modern_gl::shader_storage_buffer,modern_gl::capture_instance_binding,GLuint(old_capture));
                    glBindBuffer(modern_gl::shader_storage_buffer,GLuint(old_generic));
                    // Legacy range counters remain CPU-only; no GPU readback.
                }
                if(profile_shared && gpu_active)
                    shared_capture_profile_window.gpu_group_submit_ns+=
                        elapsed_profile_ns(submit_started,profile_clock::now());
            }
            if(profile_shared)shared_capture_profile_window.cpu_ns[4]+=
                elapsed_profile_ns(models_started,profile_clock::now());
            // The source renderbuffer is reused by the next face; preserve
            // an independent pyramid before that face clears depth.
            bool face_hiz_built=false;
            size_t const audit_view=modern_gl::hiz_depth_pyramid::first_cube_view+size_t(face);
            if(candidate.is_shared && (the_config->experimental_hiz_mode&2) &&
               hiz_depth.ready())
                face_hiz_built=hiz_depth.build(audit_view,
                    probe_target->framebuffer(),capture_side,capture_side,
                    gpu_3do_present_serial,the_config->profile_renderer);
            if(audit_scene_ready)
                visibility_audit.run(audit_view,
                    view,frustum,projection.half_horizontal,projection.aspect,
                    projection.reciprocal_far,
                    face_hiz_built && the_config->experimental_gpu_visibility_audit==2
                        ?&hiz_depth.view(audit_view):nullptr,
                    gpu_3do_present_serial,the_config->profile_renderer);
            trace_phase("face_submitted",face);
            total_world_drawn+=world_drawn;
            total_model_drawn+=model_drawn;
            if(face==0)
                total_acquired_nodes+=offscreen.stats.ready_nodes;
            } // Six cube faces.
                } // Restore external GL state once after all faces.
            auto const mips_started=profile_shared
                ?profile_clock::now():profile_clock::time_point{};
            // Texture-array mip levels are filtered independently per face.
            // Restore the array binding at texture unit zero so other passes
            // never inherit this optional capture target.
            gl::set_active_texture_unit(0);
            GLint previous_array=0;
            glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY,&previous_array);
            gl::bind_texture_raw(GL_TEXTURE_2D_ARRAY,
                          probe_target->color_texture());
            trace_phase("mipmaps_begin",-1);
            glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
            trace_phase("mipmaps_queued",-1);
            gl::bind_texture_raw(GL_TEXTURE_2D_ARRAY,GLuint(previous_array));
            if(shared_gpu_timing) {
                shared_capture_gpu_queries.timestamp(0U,false);
                shared_capture_gpu_queries.end();
            }
            if(profile_shared) {
                auto &diag=shared_capture_profile_window;
                diag.cpu_ns[5]+=elapsed_profile_ns(
                    mips_started,profile_clock::now());
                diag.cpu_ns[6]+=elapsed_profile_ns(
                    shared_refresh_started,profile_clock::now());
                ++diag.attempts;
                if(all_faces_ready)++diag.completed;
            }
            if(!all_faces_ready)continue;
            entry.camera=first_camera;
            entry.render_distance=world_distance_limit;
            entry.mode=selected_mode;
            entry.ready=true;
            entry.last_refresh=now;
            // The scene is displayed at the start of the NEXT present_game().
            // Store its camera before stage_world_cache() overwrites the live
            // camera at that presentation boundary. The view must not compare
            // this completed probe against the already-incremented serial.
            if(candidate.is_debug ||
               (candidate.is_shared &&
                the_config->debug_reflection_mode=="shared")) {
                reflection_debug_display_camera=viewer;
                reflection_debug_display_serial=gpu_3do_present_serial;
                if(gpu_3do_present_serial%120U==0U)
                    LOG_INFO("REFLECTION debug capture mode=",
                        the_config->debug_reflection_mode,
                        " serial=",reflection_debug_display_serial,
                        " layers=",output_layers,
                        " size=",output_side,
                        " thing_distance_limit=",probe_distance_limit,
                        " thing_range_rejected=",total_thing_range_culled,
                        " model_groups_bounds_rejected=",total_model_groups_culled,
                        " world_distance_limit=",world_distance_limit,
                        " world_range_rejected=",world_range_rejected,
                        " world_range_crossing=",world_range_crossing);
            }
            if(the_config->profile_renderer && !candidate.is_global)
                ++reflection_refreshes_window[
                    candidate.is_shared?0U:1U];
            if(candidate.is_global) {
                // Publish only after all six scene views and the complete
                // equirectangular image have been drawn. A failure leaves
                // the previous global map untouched and retries next frame.
                if(!global_env_converter)
                    global_env_converter=
                        std::make_unique<global_env_equirect_converter>();
                auto output=std::make_unique<offscreen_capture_target>();
                auto const background=get_fog_settings().color.value();
                if(global_env_converter->convert(
                        *probe_target,*output,side,
                        {{background[0],background[1],background[2]}})) {
                    // A second CaptureEnvMap may finish while A->B is still
                    // fading. Starting B->C instead would jump, because B
                    // isn't the image currently visible to the player.
                    // Freeze the actual A/B mixture in one HDR GPU pass,
                    // then begin the new fade from that complete image.
                    auto const published_at=std::chrono::steady_clock::now();
                    float const old_blend=global_env_fade_factor(
                        global_env_fade_seconds,
                        std::chrono::duration<float>(
                            published_at-global_env_fade_start).count());
                    auto const origin=choose_global_env_fade_origin(
                        global_env_current && global_env_current->ready(),
                        global_env_previous && global_env_previous->ready(),
                        global_request->fade_time,old_blend);
                    std::unique_ptr<offscreen_capture_target> fade_from;
                    bool rebase_ok=true;
                    switch(origin) {
                    case global_env_fade_origin::none:
                        break; // initial image or zero fade: switch directly
                    case global_env_fade_origin::previous_capture:
                        fade_from=std::move(global_env_previous);
                        break; // previous blend was still at zero
                    case global_env_fade_origin::current_capture:
                        fade_from=std::move(global_env_current);
                        break; // prior fade already completed
                    case global_env_fade_origin::composited_capture:
                        fade_from=std::make_unique<offscreen_capture_target>();
                        rebase_ok=global_env_converter->rebase(
                            *global_env_previous,*global_env_current,
                            *fade_from,old_blend);
                        break;
                    }
                    if(!rebase_ok) {
                        // Keep both existing images and their fade intact.
                        // Retry publication on a later frame; NEVER publish
                        // an uninitialized or black transition texture.
                        LOG_WARNING("CaptureEnvMap fade rebase failed; "
                                    "previous transition preserved");
                    } else {
                        // The current frame may have resolved MATs before this
                        // capture completed. Retire superseded images instead
                        // of deleting textures still referenced by those draws.
                        if(global_env_previous)
                            global_env_retired.push_back(
                                std::move(global_env_previous));
                        if(global_env_current)
                            global_env_retired.push_back(
                                std::move(global_env_current));
                        global_env_previous=std::move(fade_from);
                        global_env_current=std::move(output);
                        global_env_fade_seconds=global_request->fade_time;
                        global_env_fade_start=published_at;
                        global_env_completed_sequence=global_request->sequence;
                        if(the_config->profile_renderer)
                            ++reflection_refreshes_window[2U];
                        LOG_INFO("CaptureEnvMap published: source=",selected_owner,
                                 " face=",side," equirect=",side*4,"x",side*2,
                                 " fade=",global_env_fade_seconds,
                                 " overlap_rebased=",
                                 origin==global_env_fade_origin::composited_capture
                                     ?1:0);
                    }
                } else {
                    LOG_WARNING("CaptureEnvMap conversion failed: sequence=",
                                global_env_active_sequence,
                                " attempt=",global_env_attempt_count,
                                " previous map retained");
                }
                reflection_probes.erase(0U);
                continue;
            }
            if(the_config->profile_renderer && candidate.is_shared &&
               modern_gl::instance_ssbo_bytes && gpu_3do_present_serial%120U==0U) {
                auto const &s=capture_instance_stream.stats;
                LOG_INFO("PERF reflection_instance_ssbo uploads=",capture_ssbo_uploads,
                    " bytes=",capture_ssbo_bytes," uniform_fallbacks=",capture_ssbo_fallbacks,
                    " persistent_uploads=",s.uploads," persistent_busy=",s.busy,
                    " persistent_failures=",s.failures," persistent_allocations=",s.allocations,
                    " NOTE=cumulative;unchanged_batch_sizes_and_order");
            }
            if(the_config->profile_renderer && gpu_3do_present_serial%120U==0U)
                LOG_INFO(candidate.is_shared
                             ?"SHARED cube owner="
                             :"CUBE capture owner=",
                         selected_owner,
                         " capture_side=",capture_side,
                         " distance_limit=",probe_distance_limit,
                         " world_distance_limit=",world_distance_limit,
                         " world_range_accepted=",world_range_accepted,
                         " world_range_crossing=",world_range_crossing,
                         " world_range_rejected=",world_range_rejected,
                         " projection_far=",far_plane,
                         " source_faces=",face_count,
                         " portal_views=",portal_views_used,
                         " fast_sector_mode=",the_config->fast_sector_mode,
                         " portal_sector_visits=",portal_sector_visits,
                         " portal_duplicates=",portal_duplicates,
                         " portal_polygon_clips=",portal_polygon_clips,
                          " parallel=",capture_parallel?1:0,
                          " prepared_visibility=",capture_visibility_ready?1:0,
                          " submission_mode=",the_config->experimental_reflection_submission_mode,
                          " gpu_groups_requested=",gpu_capture_groups?1:0,
                          " parallel_work=",capture_parallel_work,
                          " parallel_us=",capture_parallel_wall_us,
                          " compact_visibility=",compact_visibility?1:0,
                          " prepared_batches=",prepare_batches?1:0,
                          " instancing=",instance_capture?1:0,
                         " result_side=",output_side,
                         " result_layers=",output_layers,
                         " world_faces=",total_world_drawn,
                         " model_groups=",total_model_drawn,
                         " multi_draw_batches=",total_model_batches,
                         " large_instance_chunks=",large_instance_chunks,
                         " instance_chunks_saved=",instance_chunks_saved,
                         " max_instance_chunk=",max_instance_chunk,
                         " gpu_group_faces=",gpu_reflection_faces,
                         " gpu_group_meshes=",gpu_reflection_meshes,
                         " gpu_group_partial_frustum_meshes=",gpu_partial_frustum_meshes,
                         " gpu_group_partial_frustum_jobs=",gpu_partial_frustum_jobs,
                         " gpu_group_partial_radial_meshes=",gpu_partial_radial_meshes,
                         " gpu_group_partial_radial_jobs=",gpu_partial_radial_jobs,
                         " gpu_group_cpu_list_candidates=",gpu_cpu_list_candidates,
                         " gpu_group_cpu_list_rejected=",gpu_cpu_list_rejected,
                         " gpu_group_cpu_list_ineligible=",gpu_cpu_list_ineligible,
                         " gpu_group_cpu_list_draws=",gpu_cpu_list_draws,
                         " gpu_group_cpu_list_owner_reads=",gpu_cpu_list_owner_reads,
                         " gpu_group_cpu_list_prepare_us=",gpu_cpu_list_prepare_ns/1000U,
                         " gpu_group_template_hits=",reflection_gpu_templates.hits,
                         " gpu_group_template_misses=",reflection_gpu_templates.misses,
                         " gpu_group_template_resets=",reflection_gpu_templates.resets,
                         " gpu_group_template_oversize=",reflection_gpu_templates.oversize,
                         " gpu_group_template_entries=",reflection_gpu_templates.entries(),
                         " gpu_group_template_ranges=",reflection_gpu_templates.retained_ranges(),
                         " gpu_group_jobs=",gpu_reflection_jobs,
                         " gpu_group_calls=",gpu_reflection_calls,
                         " gpu_group_fallback_meshes=",gpu_reflection_fallback_meshes,
                         " gpu_group_busy_total=",reflection_group_compute.busy,
                         " gpu_group_failures_total=",reflection_group_compute.failures,
                         " gpu_group_allocations_total=",reflection_group_compute.allocations,
                         " gpu_group_validation_rejects=",reflection_group_compute.validation_rejects,
                         " gpu_group_workload_rejects=",reflection_group_compute.workload_rejects,
                         " gpu_group_memory_rejects=",reflection_group_compute.memory_rejects,
                         " gpu_group_retained_bytes=",reflection_group_compute.retained_bytes(),
                         " gpu_group_peak_retained_bytes=",reflection_group_compute.peak_retained_bytes,
                         " gpu_group_last_dispatch_work=",reflection_group_compute.last_dispatch_work,
                         " gpu_group_peak_dispatch_work=",reflection_group_compute.peak_dispatch_work,
                          " gpu_group_geometry_candidates=",gpu_geometry_candidates,
                          " gpu_group_geometry_rejected_classes=",gpu_geometry_rejected,
                          " gpu_group_material_rejected_classes=",gpu_material_rejected,
                          " gpu_group_residency_rejected=",gpu_residency_rejected,
                          " gpu_group_deferred_candidates=",gpu_deferred_candidates,
                          " gpu_group_singleton_batches=",gpu_singleton_batches,
                          " gpu_group_skipped_material_groups=",gpu_skipped_material_groups,
                          " gpu_group_capacity_rejected=",gpu_capacity_rejected,
                          " gpu_group_planned_batches=",gpu_planned_batches,
                          " gpu_group_max_batch_members=",gpu_max_batch_members,
                          " gpu_group_invalid_batches=",gpu_invalid_batches,
                          " gpu_group_dispatch_rejected_faces=",gpu_dispatch_rejected_faces,
                         " groups_bounds_culled=",total_model_groups_culled,
                         " groups_backface_culled=",total_model_backface_culled,
                         " world_bounds_culled=",total_world_bounds_culled,
                         " thing_range_culled=",total_thing_range_culled,
                         " shared_range_exempt_nodes=",shared_range_exempt_nodes,
                         " probe_classified_geometries=",probe_modes.size(),
                         " shared_classified_geometries=",shared_groups.size(),
                         " scene_preparations=",capture_scene_preps,
                         " acquired_nodes=",total_acquired_nodes,
                         " cached_owners=",reflection_probes.size());
            } // Each owner receives its own independently retained probe.
        }

