        // Mesh-local geometry is independent of the hierarchy pose
        // and owning Thing motion. Never bake procedural or faded geometry.
        char const *impostor_mesh_rejection(gpu_3do_instance const &inst) const
        {
            if(!inst.geometry || !inst.id || !inst.shadow_owner)return "missing_source";
            if(inst.shadow_only || inst.camera_hud || inst.is_sprite_quad ||
               inst.is_projected_decal || inst.transient_procedural ||
               inst.skybox_vertex_lighting || inst.saber_trail_active ||
               inst.world_lighting_exempt)return "excluded_type";
            if(inst.effective_geometry_mode!=4U)return "geometry_mode";
            if(inst.thing_opacity<0.999f)return "thing_opacity";
            if(inst.geometry->indices.size()/3U<
               unsigned(the_config->impostor_min_mesh_triangles))return "triangle_minimum";
            // The native model hook already validated the embedded rdThing
            // and snapshotted its identity and flags. Do not reread live
            // native memory in the presentation or capture hot paths.
            if(!inst.impostor_owner_eligible)return "owner_type_or_flags";
            return nullptr;
        }
        void impostor_capture_reject(uint64_t id,char const *reason)
        {
            impostor_retry_after[id]=gpu_3do_present_serial+120U;
            if(the_config->profile_renderer)
                LOG_INFO("IMPOSTOR reject id=",id," reason=",reason);
        }
        void render_impostor_atlas_captures()
        {
            if(!the_config->experimental_impostors || !the_config->use_gpu_cache ||
               mode!=renderer_mode::ingame || the_config->experimental_auto_3do_lod ||
               !engine_material_debug::matches_tested_executable())return;
            unsigned const axis=unsigned(the_config->impostor_atlas_views);
            bool const six_view=the_config->impostor_six_view;
            unsigned const layers=impostor_view_count(axis,six_view);
            bool const upper=!six_view && the_config->impostor_upper_hemisphere;
            bool const whole_model=the_config->impostor_whole_model;
            bool const surface=the_config->impostor_shading;
            bool const compact_color=the_config->impostor_compact_albedo;
            bool const compact_surface=surface && the_config->impostor_compact_surface;
            uint64_t const budget=uint64_t(the_config->impostor_cache_budget_mib)*1024ULL*1024ULL;
            bool const depth=six_view || the_config->impostor_depth_parallax ||
                             the_config->impostor_fragment_depth ||
                             (the_config->impostor_depth_weighting &&
                              the_config->impostor_view_interpolation);
            uint64_t used=0;
            for(auto it=impostor_atlases.begin();it!=impostor_atlases.end();) {
                if(it->second.source.expired() ||
                   it->second.runtime_revision!=last_runtime_revision ||
                   it->second.upper!=upper || it->second.axis!=axis ||
                   it->second.six_view!=six_view ||
                   it->second.whole_model!=whole_model ||
                   (it->second.target->depth_texture()!=0)!=depth ||
                   (it->second.target->surface_texture()!=0)!=surface ||
                   it->second.target->compact_color()!=compact_color ||
                   it->second.target->compact_surface()!=compact_surface)
                    it=impostor_atlases.erase(it);
                else {used+=impostor_atlas_bytes(it->second.side,it->second.axis,depth,surface,
                           it->second.target->emission_texture()!=0,compact_color,compact_surface,six_view);++it;}
            }
            // No useful candidate last scan: avoid continuously searching
            // an unchanged fully baked or over-budget scene. Active capture
            // still advances once per frame.
            if(gpu_3do_present_serial<impostor_discovery_resume)return;
            // Aggregate unique visible sources in the selected mode only.
            // Prefer completing existing atlases, then maximize potential
            // triangles saved per atlas byte.
            // This keeps very large single-instance terrain meshes from
            // dominating discovery before repeated cars/vegetation.
            struct candidate_record {
                gpu_3do_instance const *inst=nullptr;
                size_t count=0;
                bool whole=false;
            };
            std::unordered_map<uint64_t,candidate_record> candidates;
            std::map<std::string,size_t> rejected;
            bool const report=the_config->profile_renderer && gpu_3do_present_serial%120U==0U;
            auto consider=[&](gpu_3do_instance const &inst,bool whole) {
                if(!inst.geometry || !inst.id)return;
                auto const found=impostor_atlases.find(inst.id);
                if(found!=impostor_atlases.end() &&
                   found->second.next_layer>=impostor_view_count(found->second.axis,found->second.six_view))return;
                auto const retry=impostor_retry_after.find(inst.id);
                if(retry!=impostor_retry_after.end() && retry->second>gpu_3do_present_serial)return;
                auto const reason=impostor_mesh_rejection(inst);
                if(reason){if(report)++rejected[reason];return;}
                auto &c=candidates[inst.id];c.inst=&inst;++c.count;c.whole=whole;
            };
            if(whole_model) {
                for(auto const &inst:frame_impostor_models)consider(inst,true);
            } else {
                for(auto const &inst:frame_gpu_3do_instances)consider(inst,false);
            }
            if(report) {
                LOG_INFO("IMPOSTOR cache entries=",impostor_atlases.size(),
                    " bytes=",used," budget=",budget," candidates=",candidates.size());
                for(auto const &e:rejected)
                    LOG_INFO("IMPOSTOR eligibility reason=",e.first," instances=",e.second);
            }
            gpu_3do_instance const *candidate=nullptr;
            std::array<float,3> lo{},hi{};
            float diameter=0.0f;
            unsigned side=0;
            double best=-1.0;
            bool best_partial=false,best_whole=false;
            size_t chosen_count=0;
            for(auto const &pair:candidates) {
                auto const &c=pair.second;
                auto const &inst=*c.inst;
                std::array<float,3> low{},high{};
                if(!inst.geometry->cached_group_bounds(low,high)) {
                    impostor_capture_reject(inst.id,"bounds");continue;
                }
                float const d=std::sqrt(
                    (high[0]-low[0])*(high[0]-low[0])+
                    (high[1]-low[1])*(high[1]-low[1])+
                    (high[2]-low[2])*(high[2]-low[2]));
                unsigned const s=impostor_view_resolution(d,
                    the_config->impostor_standard_resolution,the_config->impostor_max_resolution);
                if(!s){impostor_capture_reject(inst.id,"resolution");continue;}
                uint64_t const bytes=impostor_atlas_bytes(s,axis,depth,surface,false,compact_color,compact_surface,six_view);
                bool const partial=impostor_atlases.find(inst.id)!=impostor_atlases.end();
                if(!partial && (bytes>budget || used>budget-bytes)) {
                    if(report)++rejected["memory_budget"];
                    continue;
                }
                double const score=double(c.count)*double(inst.geometry->indices.size()/3U-1U)/double(bytes);
                if(!candidate || (partial && !best_partial) ||
                   (partial==best_partial && ((c.whole && !best_whole) ||
                    (c.whole==best_whole && (score>best ||
                     (score==best && inst.id<candidate->id)))))) {
                    candidate=&inst;lo=low;hi=high;diameter=d;side=s;
                    best=score;best_partial=partial;best_whole=c.whole;chosen_count=c.count;
                }
            }
            if(report && rejected.count("memory_budget"))
                LOG_INFO("IMPOSTOR eligibility reason=memory_budget unique_meshes=",rejected["memory_budget"]);
            if(!candidate) {
                impostor_discovery_resume=gpu_3do_present_serial+30U;
                return;
            }
            auto const &inst=*candidate;
            // Validate all ranges before allocating or drawing, avoiding
            // partial/diagnostic-magenta captures. No live monitor feedback.
            struct range {gpu_3do_group const *group;gpu_3do_texture material;};
            std::vector<range> ranges;
            camera_to_mat_drawing=true;
            char const *material_rejection=nullptr;
            bool emission=false;
            for(auto const &group:inst.geometry->groups) {
                if(!group.count)continue;
                auto mat=group.solid_color?resolve_gpu_3do_solid_material(group,false):
                    resolve_gpu_3do_material(group);
                if(mat.special || mat.blend!=material_blend_mode::normal)
                    material_rejection="special_blend";
                else if(mat.emissive_only)material_rejection="emissive_only";
                else if(!std::isfinite(mat.opacity))material_rejection="invalid_opacity";
                else if(mat.albedo_transition!=0.0f)material_rejection="albedo_transition";
                else if(get<0>(mat.albedo_scroll)!=0.0f || get<1>(mat.albedo_scroll)!=0.0f)
                    material_rejection="scrolling_albedo";
                else if(mat.albedo_source!=2 && !(mat.albedo_source==1 && mat.has_image))
                    material_rejection="albedo_unavailable";
                if(material_rejection)break;
                if(mat.opacity<=0.0f)continue; // invisible group, not a mesh rejection
                // Allocate HDR emission only for sources that need it.
                if(surface && (mat.has_emission ||
                    get<0>(mat.emission_factor)>0.0f ||
                    get<1>(mat.emission_factor)>0.0f ||
                    get<2>(mat.emission_factor)>0.0f)) {
                    if(get<0>(mat.emissive_scroll)!=0.0f || get<1>(mat.emissive_scroll)!=0.0f) {
                        material_rejection="scrolling_emission";break;
                    }
                    emission=true;
                }
                ranges.push_back({&group,std::move(mat)});
            }
            camera_to_mat_drawing=false;
            if(material_rejection || ranges.empty()) {
                impostor_atlases.erase(inst.id);
                impostor_capture_reject(inst.id,material_rejection?material_rejection:"empty_materials");
                return;
            }
            auto found=impostor_atlases.find(inst.id);
            if(found==impostor_atlases.end()) {
                uint64_t const bytes=impostor_atlas_bytes(side,axis,depth,surface,emission,compact_color,compact_surface,six_view);
                if(bytes>budget || used>budget-bytes) {
                    impostor_capture_reject(inst.id,"emission_memory_budget");return;
                }
                impostor_atlas_entry entry{};
                entry.source=inst.geometry;entry.side=side;entry.axis=axis;entry.upper=upper;
                entry.six_view=six_view;
                entry.whole_model=whole_model;
                entry.bounds_min=lo;entry.bounds_max=hi;
                entry.runtime_revision=last_runtime_revision;
                entry.target=std::make_unique<reflection_probe_capture_target>();
                if(!entry.target->ensure(int(side),int(layers),true,
                                         the_config->enable_texture_filtering,depth,surface,emission,
                                         compact_color,compact_surface)) {
                    impostor_capture_reject(inst.id,"allocation");return;
                }
                entry.views.reserve(layers);
                found=impostor_atlases.emplace(inst.id,std::move(entry)).first;
                if(the_config->profile_renderer)
                    LOG_INFO("IMPOSTOR begin id=",inst.id," diameter=",diameter,
                             " side=",side," views=",layers," albedo_bytes=",uint64_t(side)*side*layers*(compact_color?2U:4U),
                             " compact_albedo=",compact_color," compact_surface=",compact_surface,
                             " depth_bytes=",depth?uint64_t(side)*side*layers:0ULL,
                             " surface_bytes=",surface?uint64_t(side)*side*layers*(compact_surface?3U:4U):0ULL,
                             " emission_bytes=",emission?impostor_rgba8_bytes(side,axis,six_view):0ULL," atlas_bytes=",bytes,
                             " instances=",chosen_count," source_triangles=",inst.geometry->indices.size()/3U,
                             " whole_model=",best_whole," six_view=",six_view," upper_hemisphere=",upper);
            }
            auto &entry=found->second;
            // An emissive factor may change while baking. Keep allocation
            // stable, but restart if a formerly nonemissive source needs HDR.
            if(emission && !entry.target->emission_texture()) {
                impostor_atlases.erase(found);return;
            }
            if(entry.side!=side || entry.axis!=axis ||
               entry.next_layer>=layers)return;
            unsigned const count=(std::min)(unsigned(the_config->impostor_captures_per_frame),
                                           layers-entry.next_layer);
            auto const begin=std::chrono::steady_clock::now();
            {
                offscreen_capture_gl_scope restore;
                if(!planar_capture_program)
                    planar_capture_program=std::make_unique<planar_reflection_capture_shader>(
                        the_config->data_path);
                auto &shader=*planar_capture_program;
                glBindFramebuffer(GL_FRAMEBUFFER,entry.target->framebuffer());
                glViewport(0,0,int(side),int(side));
                glDisable(GL_BLEND);glDisable(GL_SCISSOR_TEST);glDisable(GL_STENCIL_TEST);
                glDisable(GL_POLYGON_OFFSET_FILL);glDisable(GL_FRAMEBUFFER_SRGB);
                // Encoded alpha/light fields must not be altered by GL dithering.
                glDisable(GL_DITHER);
                glDisable(GL_CLIP_DISTANCE0);glDisable(GL_CLIP_DISTANCE1);glDisable(GL_CLIP_DISTANCE2);
                glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LESS);glDepthMask(GL_TRUE);
                glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
                glClearColor(0,0,0,0);
                shader.use_program();
                shader.set_capture_sky(0,world_cache_sky_info{},{{0,0,0}},engine_camera{},
                                       0.0f,int(side),int(side),{{0,0}});
                shader.set_world_surface_descriptors(0);
                shader.set_capture_unlit(true);
                shader.set_impostor_packing(compact_color,compact_surface);
                shader.set_clip({{0,0,0,0}},false);
                shader.set_fog(make_point(0.0f,0.0f,0.0f,0.0f),make_point(0.0f,0.0f,0.0f));
                shader.set_model_lighting(1.0f,0.0f,make_point(1.0f,1.0f,1.0f),
                                          make_point(0.0f,0.0f,0.0f));
                shader.set_emission(false,make_point(0.0f,0.0f,0.0f,0.0f),
                                    make_point(0.0f,0.0f),false);
                gl::set_active_texture_unit(1);
                gl::bind_texture(gl::texture_bind_target::texture_2d,gl::default_texture);
                auto mesh=gpu_3do_gl_cache.find(inst.id);
                if(mesh==gpu_3do_gl_cache.end()) {
                    if(gpu_3do_gl_cache.size()>=8192U)return;
                    mesh=gpu_3do_gl_cache.emplace(inst.id,
                        std::make_unique<gpu_3do_gl_mesh>(*inst.geometry)).first;
                }
                gl::bind_vertex_array(mesh->second->vao);
                gl::set_face_cull_mode(gl::face_mode::back);
                gl::set_front_face_raw(GL_CCW);
                std::unordered_map<unsigned int,bool> source_filters;
                for(unsigned view=0;view<count;++view) {
                    auto const capture=make_impostor_capture_view(
                        lo,hi,entry.next_layer,axis,side,entry.upper,entry.six_view);
                    if(!capture.valid)break;
                    auto const projection=make_offscreen_capture_projection(int(side),int(side),
                        0.0f,capture.span,capture.far_plane);
                    if(!projection.valid || !entry.target->select_layer(int(entry.next_layer)))break;
                    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
                    if(depth) {
                        GLfloat const background[4]={1.0f,1.0f,1.0f,1.0f};
                        glClearBufferfv(GL_COLOR,1,background);
                    }
                    shader.set_projection(projection);
                    if(depth)shader.set_impostor_depth_encoding(capture.far_plane/capture.span,
                        0.5f-capture.center_distance/capture.span);
                    shader.set_modelview(capture.matrix,true,mesh->second->vertex_format);
                    for(auto const &range:ranges) {
                        auto const &g=*range.group;auto const &mat=range.material;
                        bool const textured=!g.solid_color && mat.albedo_source==1 && mat.has_image;
                        gl::set_active_texture_unit(0);
                        gl::bind_texture(gl::texture_bind_target::texture_2d,
                                         textured?mat.texture:gl::default_texture);
                        if(textured && mat.texture.value()!=0U) {
                            auto result=source_filters.emplace(mat.texture.value(),mat.filtered);
                            if(result.second || result.first->second!=mat.filtered) {
                                result.first->second=mat.filtered;
                                gl::set_texture_mag_filter(gl::texture_bind_target::texture_2d,
                                    mat.filtered?gl::mag_filter::linear:gl::mag_filter::nearest);
                                gl::set_texture_min_filter(gl::texture_bind_target::texture_2d,
                                    mat.filtered?gl::min_filter::linear_mipmap_linear:
                                                 gl::min_filter::nearest_mipmap_nearest);
                                gl::set_texture_max_anisotropy(gl::texture_bind_target::texture_2d,
                                    mat.filtered?(std::max)(1.0f,the_config->max_anisotropy):1.0f);
                            }
                        }
                        if(entry.target->emission_texture()) {
                            gl::set_active_texture_unit(1);
                            gl::bind_texture(gl::texture_bind_target::texture_2d,
                                mat.has_emission?mat.emission:gl::default_texture);
                            shader.set_emission(mat.has_emission,mat.emission_factor,
                                                mat.emissive_scroll,false);
                            gl::set_active_texture_unit(0);
                        }
                        // Preserve source material coverage; opaque/masked
                        // surfaces have binary coverage in the baked atlas.
                        bool const fractional=mat.dithered || (!mat.masked && mat.alpha) ||
                            mat.opacity<0.999f || (g.face_type&2U)!=0U;
                        shader.set_material(mat.width,mat.height,mat.tint,
                            mat.albedo_scroll,textured,mat.masked?mat.alpha_cutoff:0.0f);
                        // Material opacity is already in material_tint.a.
                        shader.set_thing_fade((g.face_type&2U)?90.0f/255.0f:1.0f,fractional?3:4);
                        gl::set_cull_face_enabled(!(g.nonplanar || (g.face_type&1U)));
                        gl::draw_elements(gl::element_type::triangles,GLsizei(g.count),
                            mesh->second->gl_index_type(),
                            static_cast<ptrdiff_t>(mesh->second->index_offset(g.offset)));
                    }
                    entry.views.push_back(capture);
                    ++entry.next_layer;
                    ++impostor_capture_views;
                }
                shader.set_thing_fade(1.0f,0);
            }
            entry.cpu_us+=uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now()-begin).count());
            if(entry.next_layer==layers && the_config->profile_renderer)
                LOG_INFO("IMPOSTOR ready id=",inst.id," side=",side,
                         " views=",entry.next_layer," cpu_us=",entry.cpu_us,
                         " albedo_bytes=",uint64_t(side)*side*layers*(compact_color?2U:4U),
                         " atlas_bytes=",impostor_atlas_bytes(side,axis,depth,surface,
                             entry.target->emission_texture()!=0,compact_color,compact_surface,six_view));
        }

        bool can_use_early_impostor(gpu_3do_instance const &inst) override
        {
            if(mode!=renderer_mode::ingame || !the_config->impostor_early_model ||
               !impostor_debug_program || !ogs)return false;
            auto const camera=capture_gpu_preview_camera();
            if(!camera.valid || !camera.perspective)return false;
            auto const mv=gpu_3do_native_modelview(camera.native_view,inst.transform);
            std::array<float,3> lo{},hi{};
            if(!inst.geometry || !inst.geometry->cached_group_bounds(lo,hi) ||
               gpu_3do_batch_outside_frustum(camera.frustum,mv,lo,hi))return false;
            return queue_impostor_debug_draw(inst,mv,true,
                std::tan(camera.camera.fov*0.008726646259971648f),false);
        }
        bool queue_impostor_debug_draw(gpu_3do_instance const &inst,
            gpu_3do_matrix34 const &modelview,bool perspective,float tangent,bool enqueue=true)
        {
            if(!the_config->experimental_impostors ||
               the_config->experimental_auto_3do_lod || !perspective ||
               !impostor_debug_program || !(tangent>0.0f))return false;
            auto reject=[&](size_t reason) {
                if(enqueue && the_config->profile_renderer)++impostor_draw_rejects[reason];
                return false;
            };
            auto const found=impostor_atlases.find(inst.id);
            if(found==impostor_atlases.end())return reject(0);
            auto const &entry=found->second;
            if(entry.next_layer!=impostor_view_count(entry.axis,entry.six_view))return reject(1);
            if(entry.runtime_revision!=last_runtime_revision ||
               entry.whole_model!=the_config->impostor_whole_model ||
               entry.six_view!=the_config->impostor_six_view ||
               !entry.target || !entry.target->ready() ||
               entry.target->compact_color()!=the_config->impostor_compact_albedo ||
               entry.target->compact_surface()!=(the_config->impostor_shading && the_config->impostor_compact_surface) ||
               entry.source.lock()!=inst.geometry ||
               entry.views.size()!=impostor_view_count(entry.axis,entry.six_view))return reject(2);
            if(impostor_mesh_rejection(inst))return false;
            // Reject oversized instances before computing directions,
            // interpolation transforms or billboard geometry.
            if(!the_config->impostor_debug_mode) {
                float const px=impostor_projected_diameter(modelview,entry.bounds_min,
                    entry.bounds_max,get<x>(internal_scr_res_f)/(2.0f*tangent));
                if(px<0.0f)return reject(4);
                if(px>the_config->impostor_screen_size || px>float(entry.side))return reject(5);
            }
            auto b=make_impostor_billboard(modelview,entry.bounds_min,
                entry.bounds_max,entry.axis,entry.side,
                (entry.six_view || the_config->impostor_view_interpolation),entry.views.data(),
                entry.target->depth_texture()!=0 && (entry.six_view || the_config->impostor_depth_parallax),
                entry.upper,!entry.six_view && entry.target->depth_texture()!=0 &&
                    the_config->impostor_depth_weighting,
                entry.target->depth_texture()!=0 && the_config->impostor_fragment_depth,
                the_config->impostor_perspective_correction,
                !entry.six_view && enqueue && (the_config->impostor_parallax_validation ||
                            the_config->impostor_parallax_steps>0) ?
                    unsigned(the_config->impostor_parallax_fallback_views):0U,
                !entry.six_view && the_config->impostor_parallax_steps>0 && the_config->impostor_ray_depth_blending &&
                    the_config->impostor_parallax_fallback_views>0,
                entry.six_view);
            if(!b.valid)return reject(3);
            if(enqueue && entry.target->surface_texture()) {
                impostor_vec3 r{{modelview[0],modelview[1],modelview[2]}};
                impostor_vec3 f{{modelview[3],modelview[4],modelview[5]}};
                impostor_vec3 u{{modelview[6],modelview[7],modelview[8]}};
                auto a=impostor_cross(f,u),c=impostor_cross(r,f),d=impostor_cross(u,r);
                float const sign=impostor_dot(r,a)<0.0f?-1.0f:1.0f;
                for(unsigned k=0;k<3;++k) {
                    b.normal_basis[0][k]=sign*a[k];
                    b.normal_basis[1][k]=sign*d[k];
                    b.normal_basis[2][k]=sign*c[k];
                }
                b.light_ambient=inst.ambient;
                b.light_mode=inst.effective_light_mode;
                b.light_cmp=inst.colormap_tint;
                if(inst.sector_tint_valid)
                    b.depth_ray[2][3]=impostor_pack_sector_tint(inst.sector_tint);
            }
            if(enqueue)impostor_draw_jobs.push_back({b,entry.target->color_texture(),
                entry.target->depth_texture(),entry.target->surface_texture(),
                entry.target->emission_texture()});
            return true;
        }
        void draw_impostor_debug_jobs()
        {
            if(the_config->experimental_impostors && the_config->profile_renderer &&
               gpu_3do_present_serial%120U==0U) {
                auto const &x=impostor_draw_rejects;
                LOG_INFO("IMPOSTOR draw fallback window missing=",x[0],
                    " incomplete=",x[1]," stale=",x[2]," unsafe_billboard=",x[3],
                    " near_plane=",x[4]," screen_size=",x[5]);
                impostor_draw_rejects={};
            }
            if(the_config->experimental_impostors && the_config->profile_renderer &&
               gpu_3do_present_serial%120U==0U) {
                LOG_INFO("IMPOSTOR timing window queue_calls=",impostor_queue_calls,
                    " queue_cpu_us=",impostor_queue_ns/1000U,
                    " capture_cpu_us=",impostor_capture_ns/1000U,
                    " capture_views=",impostor_capture_views,
                    " capture_gpu_samples=",impostor_capture_gpu_samples,
                    " capture_gpu_views=",impostor_capture_gpu_views,
                    " capture_gpu_avg_us=",impostor_capture_gpu_samples?
                        impostor_capture_gpu_ns/1000U/impostor_capture_gpu_samples:0U,
                    " capture_gpu_view_avg_us=",impostor_capture_gpu_views?
                        impostor_capture_gpu_ns/1000U/impostor_capture_gpu_views:0U,
                    " capture_gpu_max_us=",impostor_capture_gpu_max_ns/1000U,
                    " draw_gpu_samples=",impostor_gpu_samples,
                    " draw_gpu_avg_us=",impostor_gpu_samples?
                        impostor_gpu_ns/1000U/impostor_gpu_samples:0U);
                impostor_queue_calls=impostor_queue_ns=impostor_capture_ns=0;
                impostor_gpu_samples=impostor_gpu_ns=0;
                impostor_capture_views=impostor_capture_gpu_views=0;
                impostor_capture_gpu_samples=impostor_capture_gpu_ns=impostor_capture_gpu_max_ns=0;
            }
            if(impostor_draw_jobs.empty() || !impostor_debug_program)return;
            basic_presentation_gpu_profile<1>::completed_sample completed{};
            bool const timing=the_config->profile_renderer && impostor_gpu_queries.begin(completed);
            if(completed.ready) {
                impostor_gpu_ns+=completed.nanoseconds[0];++impostor_gpu_samples;
            }
            if(timing)impostor_gpu_queries.timestamp(0U,true);
            auto const &camera=frame_gpu_3do_camera;
            auto &shader=*impostor_debug_program;
            auto const started=std::chrono::steady_clock::now();
            size_t draws=0,instances=0,uploaded_bytes=0;
            bool instanced=false;
            {
                offscreen_capture_gl_scope restore;
                gl::set_active_texture_unit(0);
                GLint previous_array=0;
                glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY,&previous_array);
                gl::set_active_texture_unit(1);
                GLint previous_depth_array=0;
                glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY,&previous_depth_array);
                gl::set_active_texture_unit(0);
                gl::set_active_texture_unit(2);
                GLint previous_surface_array=0;
                glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY,&previous_surface_array);
                gl::set_active_texture_unit(0);
                gl::set_active_texture_unit(3);
                GLint previous_emission_array=0;
                glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY,&previous_emission_array);
                gl::set_active_texture_unit(0);
                shader.set_packing(the_config->impostor_compact_albedo,
                    the_config->impostor_shading && the_config->impostor_compact_surface);
                auto bind_atlas=[&](GLuint color,GLuint depth_texture,GLuint surface_texture,GLuint emission_texture) {
                    gl::set_active_texture_unit(3);
                    gl::bind_texture_raw(GL_TEXTURE_2D_ARRAY,emission_texture);
                    shader.set_emission(emission_texture!=0);
                    gl::set_active_texture_unit(2);
                    gl::bind_texture_raw(GL_TEXTURE_2D_ARRAY,surface_texture);
                    shader.set_surface(surface_texture!=0,the_config->enable_baked_overbright);
                    gl::set_active_texture_unit(1);
                    gl::bind_texture_raw(GL_TEXTURE_2D_ARRAY,depth_texture);
                    shader.set_depth(depth_texture!=0);
                    gl::set_active_texture_unit(0);
                    gl::bind_texture_raw(GL_TEXTURE_2D_ARRAY,color);
                };
                glDisable(GL_BLEND);glDisable(GL_CULL_FACE);
                glDisable(GL_CLIP_DISTANCE0);glDisable(GL_CLIP_DISTANCE1);glDisable(GL_CLIP_DISTANCE2);
                glDisable(GL_POLYGON_OFFSET_FILL);
                glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LESS);glDepthMask(GL_TRUE);
                glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
                shader.use_program();
                shader.set_alpha_threshold(the_config->impostor_alpha_threshold);
                shader.set_six_view(the_config->impostor_six_view,
                    the_config->impostor_six_view_pixel_selection);
                shader.set_ray_search(the_config->impostor_six_view?0:the_config->impostor_parallax_steps,
                                      !the_config->impostor_six_view && the_config->impostor_ray_depth_blending,
                                      the_config->impostor_upper_hemisphere);
                shader.set_parallax_validation(the_config->impostor_parallax_validation,
                                               the_config->impostor_parallax_refinement,
                                               the_config->impostor_parallax_coverage_recovery);
                shader.setup(std::tan(camera.camera.fov*0.008726646259971648f),
                    get<x>(internal_scr_res_f)/get<y>(internal_scr_res_f),camera.far_plane);
                gl::bind_vertex_array(shader.vao);
                // One streaming upload per frame, one instanced draw per
                // atlas. Use core 3.3 vertex divisors so this also works
                // without the experimental SSBO backend.
                size_t const n=impostor_draw_jobs.size();
                GLint previous_buffer=0;
                glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&previous_buffer);
                GLint previous_fallback_texture=0;
                gl::set_active_texture_unit(4);
                glGetIntegerv(GL_TEXTURE_BINDING_BUFFER,&previous_fallback_texture);
                gl::set_active_texture_unit(0);
                bool const fallback_requested=!the_config->impostor_six_view &&
                    the_config->impostor_parallax_fallback_views>0 &&
                    (the_config->impostor_parallax_validation || the_config->impostor_parallax_steps>0) &&
                    the_config->impostor_depth_parallax;
                bool fallback_ready=false;
                auto &order=impostor_instance_order;
                if(fallback_requested) {
                    order.resize(n);
                    for(size_t k=0;k<n;++k)order[k]=k;
                    std::sort(order.begin(),order.end(),[&](size_t a,size_t b) {
                        GLuint const x=impostor_draw_jobs[a].texture,y=impostor_draw_jobs[b].texture;
                        return x!=y?x<y:a<b;
                    });
                    auto &records=impostor_fallback_records;
                    records.clear();records.reserve(n);
                    for(size_t k:order)
                        records.push_back(impostor_draw_jobs[k].billboard.fallback);
                    if(!impostor_fallback_buffer)glGenBuffers(1,&impostor_fallback_buffer);
                    if(!impostor_fallback_texture)glGenTextures(1,&impostor_fallback_texture);
                    if(impostor_fallback_buffer && impostor_fallback_texture && glTexBuffer &&
                       n<=size_t((std::numeric_limits<GLsizeiptr>::max)())/sizeof(records[0]) &&
                       n<=size_t((std::numeric_limits<GLint>::max)())/24U) {
                        modern_gl::instance_stream::clear_errors();
                        // Buffer storage is target-agnostic. Use ARRAY_BUFFER
                        // to preserve the known 3.3 binding restore path.
                        glBindBuffer(GL_ARRAY_BUFFER,impostor_fallback_buffer);
                        glBufferData(GL_ARRAY_BUFFER,GLsizeiptr(records.size()*sizeof(records[0])),
                                     records.data(),GL_STREAM_DRAW);
                        gl::set_active_texture_unit(4);
                        glBindTexture(GL_TEXTURE_BUFFER,impostor_fallback_texture);
                        glTexBuffer(GL_TEXTURE_BUFFER,GL_RGBA32F,impostor_fallback_buffer);
                        fallback_ready=glGetError()==GL_NO_ERROR;
                        gl::set_active_texture_unit(0);
                        if(fallback_ready)uploaded_bytes+=records.size()*sizeof(records[0]);
                    }
                    glBindBuffer(GL_ARRAY_BUFFER,GLuint(previous_buffer));
                }
                shader.set_fallback_limit(fallback_ready?
                    unsigned(the_config->impostor_parallax_fallback_views):0U);
                if(the_config->impostor_instancing && the_config->enable_gpu_instancing &&
                   n>1U && glDrawArraysInstanced && glVertexAttribDivisor &&
                   n<=size_t((std::numeric_limits<GLsizeiptr>::max)())/sizeof(impostor_instance_record) &&
                   n<=size_t((std::numeric_limits<GLsizei>::max)())) {
                    auto &records=impostor_instance_records;
                    if(!fallback_requested) {
                        order.resize(n);
                        for(size_t k=0;k<n;++k)order[k]=k;
                        std::sort(order.begin(),order.end(),[&](size_t a,size_t b) {
                            GLuint const x=impostor_draw_jobs[a].texture,y=impostor_draw_jobs[b].texture;
                            return x!=y?x<y:a<b;
                        });
                    }
                    records.clear();records.reserve(n);
                    for(auto k:order)records.push_back(impostor_instance_data(impostor_draw_jobs[k].billboard));
                    modern_gl::instance_stream::clear_errors();
                    if(!impostor_instance_buffer)glGenBuffers(1,&impostor_instance_buffer);
                    if(impostor_instance_buffer) {
                        glBindBuffer(GL_ARRAY_BUFFER,impostor_instance_buffer);
                        size_t const bytes=records.size()*sizeof(records[0]);
                        glBufferData(GL_ARRAY_BUFFER,static_cast<GLsizeiptr>(bytes),
                                     records.data(),GL_STREAM_DRAW);
                        instanced=glGetError()==GL_NO_ERROR;
                        if(instanced)uploaded_bytes+=bytes;
                    }
                    if(instanced) {
                        shader.set_instanced(true);
                        for(GLuint attr=0;attr<impostor_instance_record{}.size();++attr) {
                            glEnableVertexAttribArray(attr);
                            glVertexAttribDivisor(attr,1U);
                        }
                        for(size_t first=0;first<n;) {
                            GLuint const texture=impostor_draw_jobs[order[first]].texture;
                            size_t end=first+1U;
                            while(end<n && impostor_draw_jobs[order[end]].texture==texture)++end;
                            bind_atlas(texture,impostor_draw_jobs[order[first]].depth,
                                       impostor_draw_jobs[order[first]].surface,
                                       impostor_draw_jobs[order[first]].emission);
                            for(GLuint attr=0;attr<impostor_instance_record{}.size();++attr) {
                                uintptr_t const offset=first*sizeof(impostor_instance_record)+attr*16U;
                                glVertexAttribPointer(attr,4,GL_FLOAT,GL_FALSE,
                                    GLsizei(sizeof(impostor_instance_record)),
                                    reinterpret_cast<void const *>(offset));
                            }
                            shader.set_fallback_base(first);
                            glDrawArraysInstanced(GL_TRIANGLES,0,6,GLsizei(end-first));
                            ++draws;instances+=end-first;
                            first=end;
                        }
                        for(GLuint attr=0;attr<impostor_instance_record{}.size();++attr) {
                            glDisableVertexAttribArray(attr);
                            glVertexAttribDivisor(attr,0U);
                        }
                    }
                }
                if(!instanced) {
                    shader.set_instanced(false);
                    GLuint previous=0;
                    for(size_t k=0;k<n;++k) {
                        size_t const job_index=fallback_ready?order[k]:k;
                        auto const &job=impostor_draw_jobs[job_index];
                        shader.set_fallback_base(k);
                        if(job.texture!=previous) {
                            bind_atlas(job.texture,job.depth,job.surface,job.emission);
                            previous=job.texture;
                        }
                        shader.set_billboard(job.billboard);
                        glDrawArrays(GL_TRIANGLES,0,6);
                        ++draws;
                    }
                }
                glBindBuffer(GL_ARRAY_BUFFER,GLuint(previous_buffer));
                gl::set_active_texture_unit(4);
                glBindTexture(GL_TEXTURE_BUFFER,GLuint(previous_fallback_texture));
                gl::set_active_texture_unit(3);
                gl::bind_texture_raw(GL_TEXTURE_2D_ARRAY,GLuint(previous_emission_array));
                gl::set_active_texture_unit(2);
                gl::bind_texture_raw(GL_TEXTURE_2D_ARRAY,GLuint(previous_surface_array));
                gl::set_active_texture_unit(1);
                gl::bind_texture_raw(GL_TEXTURE_2D_ARRAY,GLuint(previous_depth_array));
                gl::set_active_texture_unit(0);
                gl::bind_texture_raw(GL_TEXTURE_2D_ARRAY,GLuint(previous_array));
            }
            if(timing) {
                impostor_gpu_queries.timestamp(0U,false);
                impostor_gpu_queries.end();
            }
            if(the_config->profile_renderer && gpu_3do_present_serial%120U==0U)
                LOG_INFO("IMPOSTOR draw meshes=",impostor_draw_jobs.size(),
                         " triangles=",impostor_draw_jobs.size()*2U,
                         " mode=",the_config->impostor_debug_mode,
                         " interpolation=",the_config->impostor_view_interpolation,
                         " upper_hemisphere=",the_config->impostor_upper_hemisphere,
                         " six_view=",the_config->impostor_six_view,
                         " six_view_pixel_selection=",the_config->impostor_six_view &&
                             the_config->impostor_six_view_pixel_selection,
                         " depth_parallax=",the_config->impostor_depth_parallax,
                         " parallax_validation=",the_config->impostor_parallax_validation &&
                                                  the_config->impostor_depth_parallax,
                         " parallax_refinement=",the_config->impostor_parallax_refinement &&
                                                  the_config->impostor_parallax_validation &&
                                                  the_config->impostor_depth_parallax,
                         " parallax_coverage_recovery=",the_config->impostor_parallax_coverage_recovery &&
                                                  the_config->impostor_parallax_validation &&
                                                  the_config->impostor_depth_parallax &&
                                                  the_config->impostor_view_interpolation,
                         " parallax_steps=",the_config->impostor_depth_parallax?
                             the_config->impostor_parallax_steps:0,
                         " ray_depth_blending=",the_config->impostor_ray_depth_blending &&
                             the_config->impostor_parallax_steps>0 &&
                             the_config->impostor_depth_parallax && the_config->impostor_view_interpolation,
                         " alpha_threshold=",the_config->impostor_alpha_threshold,
                         " fallback_views_requested=",the_config->impostor_parallax_fallback_views,
                         " expanded_ray_views=",the_config->impostor_parallax_steps>0 &&
                             the_config->impostor_depth_parallax && the_config->impostor_ray_depth_blending &&
                             the_config->impostor_parallax_fallback_views>0,
                         " perspective_correction=",the_config->impostor_perspective_correction &&
                                                   the_config->impostor_depth_parallax,
                         " depth_weighting=",the_config->impostor_depth_weighting &&
                                              the_config->impostor_view_interpolation,
                         " fragment_depth=",shader.writes_fragment_depth,
                         " shading=",the_config->impostor_shading,
                         " whole_models=",std::count(frame_impostor_model_decisions.begin(),
                             frame_impostor_model_decisions.end(),uint8_t(1)),
                         " draw_calls=",draws," instanced=",instanced?1:0,
                         " instanced_meshes=",instances," upload_bytes=",uploaded_bytes,
                         " submit_cpu_us=",std::chrono::duration_cast<std::chrono::microseconds>(
                             std::chrono::steady_clock::now()-started).count());
            impostor_draw_jobs.clear();
        }
