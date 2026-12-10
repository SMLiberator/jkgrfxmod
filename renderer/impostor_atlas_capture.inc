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
            unsigned const layers=axis*axis;
            bool const upper=the_config->impostor_upper_hemisphere;
            bool const whole_model=the_config->impostor_whole_model;
            bool const surface=the_config->impostor_shading;
            bool const metallic=the_config->enable_reflections;
            bool const realtime_metallic=metallic && the_config->enable_reflection_capture;
            bool const compact_color=the_config->impostor_compact_albedo;
            bool const compact_surface=surface && the_config->impostor_compact_surface;
            uint64_t const budget=uint64_t(the_config->impostor_cache_budget_mib)*1024ULL*1024ULL;
            bool const depth=the_config->impostor_depth_parallax ||
                             the_config->impostor_fragment_depth ||
                             (the_config->impostor_depth_weighting &&
                              the_config->impostor_view_interpolation);
            bool const depth_filtered=depth && the_config->impostor_depth_interpolation;
            uint64_t used=0;
            for(auto it=impostor_atlases.begin();it!=impostor_atlases.end();) {
                if(it->second.source.expired() ||
                   it->second.runtime_revision!=last_runtime_revision ||
                   it->second.upper!=upper || it->second.axis!=axis ||
                   it->second.whole_model!=whole_model ||
                   it->second.metallic!=metallic ||
                   it->second.realtime_metallic!=realtime_metallic ||
                   (it->second.target->depth_texture()!=0)!=depth ||
                   (it->second.target->surface_texture()!=0)!=surface ||
                   it->second.target->compact_color()!=compact_color ||
                   it->second.target->compact_surface()!=compact_surface ||
                   it->second.target->depth_filtered()!=depth_filtered)
                    it=impostor_atlases.erase(it);
                else {used+=it->second.bytes;++it;}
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
                if(effective_lod_bias(inst.owning_thing_lod_bias,get_global_lod_bias())==0.0)return;
                auto const found=impostor_atlases.find(inst.id);
                if(found!=impostor_atlases.end() &&
                   found->second.next_layer>=found->second.axis*found->second.axis)return;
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
                uint64_t const bytes=impostor_atlas_bytes(s,axis,depth,surface,false,compact_color,compact_surface);
                bool const partial=impostor_atlases.find(inst.id)!=impostor_atlases.end();
                if(!partial && !the_config->impostor_adaptive_rectangles && (bytes>budget || used>budget-bytes)) {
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
            struct range {
                gpu_3do_group const *group;
                gpu_3do_texture material;
                bool fractional=false;
            };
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
                else if(mat.authored_primary_mode || mat.authored_secondary_mode)
                    material_rejection="authored_albedo_mapping";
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
                bool const fractional=mat.dithered || (!mat.masked && mat.alpha) ||
                    mat.opacity<0.999f || (group.face_type&2U)!=0U;
                ranges.push_back({&group,std::move(mat),fractional});
            }
            camera_to_mat_drawing=false;
            if(material_rejection || ranges.empty()) {
                impostor_atlases.erase(inst.id);
                impostor_capture_reject(inst.id,material_rejection?material_rejection:"empty_materials");
                return;
            }
            auto found=impostor_atlases.find(inst.id);
            if(found==impostor_atlases.end()) {
                impostor_atlas_entry entry{};
                entry.layout=std::make_unique<impostor_layout_gpu>();
                auto &layout=entry.layout->layout;
                std::vector<impostor_rect> crops;
                crops.reserve(layers);
                if(the_config->impostor_adaptive_rectangles) {
                    for(unsigned k=0;k<layers;++k) {
                        auto const view=make_impostor_capture_view(lo,hi,k,axis,side,upper);
                        if(!view.valid){impostor_capture_reject(inst.id,"bounds");return;}
                        float xmin=1e20f,ymin=1e20f,xmax=-1e20f,ymax=-1e20f;
                        for(auto const &v:inst.geometry->vertices) {
                            auto const p=gpu_3do_native_transform_point(view.matrix,{{v.x,v.y,v.z}});
                            float const x=(0.5f+p[0]/view.span)*side;
                            float const y=(0.5f+p[2]/view.span)*side;
                            if(!std::isfinite(x)||!std::isfinite(y)){
                                impostor_capture_reject(inst.id,"bounds");return;
                            }
                            xmin=(std::min)(xmin,x);ymin=(std::min)(ymin,y);
                            xmax=(std::max)(xmax,x);ymax=(std::max)(ymax,y);
                        }
                        crops.push_back(impostor_crop_rect(xmin,ymin,xmax,ymax,int(side),
                            the_config->impostor_crop_padding));
                    }
                    GLint maximum=0;glGetIntegerv(GL_MAX_TEXTURE_SIZE,&maximum);
                    layout=impostor_choose_layout(crops,int(side),(std::min)(maximum,2048));
                    entry.layout->packed=layout.side!=int(side) || layout.pages!=int(layers);
                } else {
                    layout.side=int(side);layout.pages=int(layers);
                }
                uint64_t const bytes=layout.pixels()*
                    ((compact_color?2U:4U)+(depth?1U:0U)+
                     (surface?(compact_surface?3U:4U):0U)+(emission?4U:0U));
                if(bytes>budget || used>budget-bytes) {
                    impostor_capture_reject(inst.id,"memory_budget");return;
                }
                entry.bytes=bytes;
                if(!entry.layout->upload(int(side))){
                    impostor_capture_reject(inst.id,"layout_buffer");return;
                }
                entry.source=inst.geometry;entry.side=side;entry.axis=axis;entry.upper=upper;
                entry.whole_model=whole_model;
                entry.metallic=metallic;
                entry.realtime_metallic=realtime_metallic;
                entry.bounds_min=lo;entry.bounds_max=hi;
                entry.runtime_revision=last_runtime_revision;
                entry.shadow_generation=++impostor_shadow_generation;
                entry.target=std::make_unique<reflection_probe_capture_target>();
                if(!entry.target->ensure(layout.side,layout.pages,true,
                                         the_config->enable_texture_filtering,depth,surface,emission,
                                         compact_color,compact_surface,depth_filtered)) {
                    impostor_capture_reject(inst.id,"allocation");return;
                }
                entry.views.reserve(layers);
                found=impostor_atlases.emplace(inst.id,std::move(entry)).first;
                if(the_config->profile_renderer)
                    LOG_INFO("IMPOSTOR begin id=",inst.id," diameter=",diameter,
                             " side=",side," views=",layers," albedo_bytes=",found->second.layout->layout.pixels()*(compact_color?2U:4U),
                             " compact_albedo=",compact_color," compact_surface=",compact_surface,
                             " depth_bytes=",depth?found->second.layout->layout.pixels():0ULL,
                             " depth_interpolation=",depth_filtered,
                             " surface_bytes=",surface?found->second.layout->layout.pixels()*(compact_surface?3U:4U):0ULL,
                             " emission_bytes=",emission?found->second.layout->layout.pixels()*4ULL:0ULL," atlas_bytes=",bytes,
                             " instances=",chosen_count," source_triangles=",inst.geometry->indices.size()/3U,
                             " whole_model=",best_whole," upper_hemisphere=",upper,
                             " packed=",found->second.layout->packed,
                             " page_side=",found->second.layout->layout.side,
                             " pages=",found->second.layout->layout.pages);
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
            std::vector<size_t> binary_ranges,fractional_ranges;
            for(size_t i=0;i<ranges.size();++i)
                (ranges[i].fractional?fractional_ranges:binary_ranges).push_back(i);
            bool const composite=!fractional_ranges.empty();
            entry.binary_alpha=entry.binary_alpha && !composite;
            auto const begin=std::chrono::steady_clock::now();
            {

                offscreen_capture_gl_scope restore;
                // Preserve units 2..4 (metallic surface map and resolve)
                // even when the atlas has only opaque/binary ranges.
                impostor_composite_gl_scope composite_restore;
                auto *bake_target=entry.target.get();
                bool const packed=entry.layout->packed;
                if(packed) {
                    if(!impostor_packed_bake_target.ensure(int(side),1,true,
                            the_config->enable_texture_filtering,depth,surface,emission,
                            compact_color,compact_surface,depth_filtered)) {
                        impostor_atlases.erase(inst.id);
                        impostor_capture_reject(inst.id,"packed_scratch");return;
                    }
                    bake_target=&impostor_packed_bake_target;
                }
                if(composite) {
                    if(!impostor_composite_scratch)
                        impostor_composite_scratch=std::make_unique<impostor_composite_target>();
                    if(!impostor_composite_scratch->ensure(int(side))) {
                        impostor_atlases.erase(inst.id);
                        impostor_capture_reject(inst.id,"composite_allocation");return;
                    }
                    if(!impostor_composite_program)
                        impostor_composite_program=std::make_unique<impostor_composite_resolve_shader>(
                            the_config->data_path);
                }
                if(!planar_capture_program)
                    planar_capture_program=std::make_unique<planar_reflection_capture_shader>(
                        the_config->data_path);
                auto &shader=*planar_capture_program;
                glBindFramebuffer(GL_FRAMEBUFFER,bake_target->framebuffer());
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
                auto draw_range=[&](range const &range,int mode) {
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
                        // Respect the same reflection enable/strength gates
                        // as the real material. For a shared atlas, configured
                        // realtime capture availability is approximated, not
                        // tied to a particular Thing's transient probe.
                        int const reflection=effective_capture_reflection_mode(mat.reflection_mode);
                        bool const realtime=reflection==6 || reflection==7;
                        float const env_weight=realtime?1.0f:std::clamp(
                            (mat.has_environment?1.0f:0.0f)*(1.0f-mat.environment_transition)+
                            (mat.has_environment2?1.0f:0.0f)*mat.environment_transition,0.0f,1.0f);
                        float const metal=metallic && mat.reflection_strength>0.0f &&
                            !mat.solid_fullbright?std::clamp(mat.metalness,0.0f,1.0f)*env_weight:0.0f;
                        bool const mapped=metal>0.0f && mat.has_surface;
                        gl::set_active_texture_unit(2);
                        gl::bind_texture(gl::texture_bind_target::texture_2d,
                            mapped?mat.surface:gl::default_texture);
                        gl::set_active_texture_unit(0);
                        shader.set_impostor_metal(metal,mat.reflection_strength,mapped);
                        shader.set_material(mat.width,mat.height,mat.tint,
                            mat.albedo_scroll,textured,mat.masked?mat.alpha_cutoff:0.0f);
                        // Material opacity is already in material_tint.a.
                        shader.set_thing_fade((g.face_type&2U)?90.0f/255.0f:1.0f,mode);
                        gl::set_cull_face_enabled(!(g.nonplanar || (g.face_type&1U)));
                        gl::draw_elements(gl::element_type::triangles,GLsizei(g.count),
                            mesh->second->gl_index_type(),
                            static_cast<ptrdiff_t>(mesh->second->index_offset(g.offset)));
                };
                GLfloat const background[4]={1.0f,1.0f,1.0f,1.0f};
                GLenum const atlas_draws[4]={GL_COLOR_ATTACHMENT0,
                    depth?GL_COLOR_ATTACHMENT1:GL_NONE,
                    surface?GL_COLOR_ATTACHMENT2:GL_NONE,
                    entry.target->emission_texture()?GL_COLOR_ATTACHMENT3:GL_NONE};
                GLenum const scratch_clear[5]={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1,
                    GL_COLOR_ATTACHMENT2,GL_COLOR_ATTACHMENT3,GL_COLOR_ATTACHMENT4};
                GLenum const binary_draws[4]={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT4,
                    GL_NONE,GL_COLOR_ATTACHMENT3};
                GLenum const fractional_draws[4]={GL_COLOR_ATTACHMENT0,GL_NONE,
                    GL_NONE,GL_COLOR_ATTACHMENT3};
                GLenum const metadata_draws[3]={GL_NONE,GL_COLOR_ATTACHMENT1,GL_COLOR_ATTACHMENT2};
                std::vector<float> sort_depths(ranges.size());
                for(unsigned view=0;view<count;++view) {
                    auto const capture=make_impostor_capture_view(
                        lo,hi,entry.next_layer,axis,side,entry.upper);
                    if(!capture.valid)break;
                    auto const projection=make_offscreen_capture_projection(int(side),int(side),
                        0.0f,capture.span,capture.far_plane);
                    glBindFramebuffer(GL_FRAMEBUFFER,bake_target->framebuffer());
                    if(!projection.valid || !bake_target->select_layer(packed?0:int(entry.next_layer)))break;
                    shader.use_program();
                    gl::bind_vertex_array(mesh->second->vao);
                    // Resolve leaves scratch textures on units 0..4. In
                    // particular, never leave an attached scratch image
                    // bound to the capture emission sampler.
                    if(composite) {
                        gl::set_active_texture_unit(1);
                        gl::bind_texture(gl::texture_bind_target::texture_2d,gl::default_texture);
                    }
                    glDisable(GL_BLEND);
                    glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LESS);glDepthMask(GL_TRUE);
                    // Projection resets the shared capture shader's optional
                    // impostor state, so restore those flags AFTER projection.
                    shader.set_projection(projection);
                    shader.set_capture_unlit(true);
                    shader.set_impostor_packing(compact_color,compact_surface);
                    shader.set_modelview(capture.matrix,true,mesh->second->vertex_format);
                    if(depth)shader.set_impostor_depth_encoding(capture.far_plane/capture.span,
                        0.5f-capture.center_distance/capture.span);
                    if(!composite) {
                        glDrawBuffers(4,atlas_draws);
                        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
                        if(depth)glClearBufferfv(GL_COLOR,1,background);
                        for(auto const &r:ranges)draw_range(r,4);
                    } else {
                        // Opaque depth and a marker for binary coverage.
                        auto &scratch=*impostor_composite_scratch;
                        glBindFramebuffer(GL_FRAMEBUFFER,scratch.framebuffer());
                        glDrawBuffers(5,scratch_clear);
                        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
                        glClearBufferfv(GL_COLOR,1,background);
                        glClearBufferfv(GL_COLOR,4,background);
                        glDrawBuffers(4,binary_draws);
                        for(size_t i:binary_ranges)draw_range(ranges[i],4);

                        // Blend premultiplied pigment AND emission against
                        // opaque depth without writing fractional depth.
                        for(size_t i:fractional_ranges) {
                            float const z=impostor_capture_sort_depth(capture.matrix,
                                ranges[i].group->centroid);
                            sort_depths[i]=std::isfinite(z)?z:0.0f;
                        }
                        std::sort(fractional_ranges.begin(),fractional_ranges.end(),
                            [&](size_t a,size_t b) {
                                if(sort_depths[a]==sort_depths[b])return a<b;
                                return sort_depths[a]>sort_depths[b];
                            });
                        glDrawBuffers(4,fractional_draws);
                        glEnable(GL_BLEND);glDepthMask(GL_FALSE);
                        glBlendEquation(GL_FUNC_ADD);
                        glBlendFuncSeparate(GL_ONE,GL_ONE_MINUS_SRC_ALPHA,
                                            GL_ONE,GL_ONE_MINUS_SRC_ALPHA);
                        for(size_t i:fractional_ranges)draw_range(ranges[i],5);

                        // Keep one nearest surface/depth. Never blend the
                        // encoded normals, light mode or depth.
                        if(depth || surface) {
                            glDisable(GL_BLEND);glDepthMask(GL_TRUE);
                            glDrawBuffers(3,metadata_draws);
                            glClear(GL_DEPTH_BUFFER_BIT);
                            for(size_t i:binary_ranges)draw_range(ranges[i],4);
                            for(size_t i:fractional_ranges)draw_range(ranges[i],5);
                        }

                        // Quantize once; preserve reserved alpha codes.
                        glBindFramebuffer(GL_FRAMEBUFFER,bake_target->framebuffer());
                        glDrawBuffers(4,atlas_draws);
                        glDisable(GL_BLEND);glDisable(GL_DEPTH_TEST);
                        glDisable(GL_CULL_FACE);glDepthMask(GL_FALSE);
                        auto &resolve=*impostor_composite_program;
                        resolve.use_program();resolve.setup(compact_color);
                        for(unsigned i=0;i<5;++i) {
                            glActiveTexture(GL_TEXTURE0+i);
                            glBindTexture(GL_TEXTURE_2D,scratch.texture(i));
                        }
                        glDrawArrays(GL_TRIANGLES,0,3);
                        gl::invalidate_cached_state();
                    }
                    if(packed) {
                        // Bake on the original pixel grid, then copy only
                        // the crop. This also preserves composite resolve
                        // gl_FragCoord addressing and exact attachment codes.
                        auto const &v=entry.layout->layout.views[entry.next_layer];
                        glBindFramebuffer(GL_FRAMEBUFFER,entry.target->framebuffer());
                        if(!entry.target->select_layer(v.page)){
                            impostor_atlases.erase(inst.id);
                            impostor_capture_reject(inst.id,"packed_page");return;
                        }
                        glBindFramebuffer(GL_READ_FRAMEBUFFER,bake_target->framebuffer());
                        for(unsigned attachment=0;attachment<4;++attachment) {
                            if(atlas_draws[attachment]==GL_NONE)continue;
                            GLenum const slot=GL_COLOR_ATTACHMENT0+attachment;
                            glReadBuffer(slot);glDrawBuffer(slot);
                            glBlitFramebuffer(v.crop.x,v.crop.y,v.crop.x+v.crop.w,v.crop.y+v.crop.h,
                                v.placed.x,v.placed.y,v.placed.x+v.placed.w,v.placed.y+v.placed.h,
                                GL_COLOR_BUFFER_BIT,GL_NEAREST);
                            if(glGetError()!=GL_NO_ERROR){
                                gl::invalidate_cached_state();
                                impostor_atlases.erase(inst.id);
                                impostor_capture_reject(inst.id,"packed_copy");return;
                            }
                        }
                        gl::invalidate_cached_state();
                    }
                    entry.views.push_back(capture);
                    ++entry.next_layer;
                    ++impostor_capture_views;
                }
                shader.use_program();
                shader.set_thing_fade(1.0f,0);
                shader.set_impostor_metal(0.0f,0.0f,false);
            }
            entry.cpu_us+=uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now()-begin).count());
            if(entry.next_layer==layers && the_config->profile_renderer)
                LOG_INFO("IMPOSTOR ready id=",inst.id," side=",side,
                         " views=",entry.next_layer," cpu_us=",entry.cpu_us,
                         " albedo_bytes=",uint64_t(side)*side*layers*(compact_color?2U:4U),
                         " atlas_bytes=",entry.bytes);
        }

        bool impostor_source_rejected(gpu_3do_instance const &inst) override
        {
            if(impostor_mesh_rejection(inst))return true;
            auto const retry=impostor_retry_after.find(inst.id);
            return retry!=impostor_retry_after.end() &&
                   retry->second>gpu_3do_present_serial;
        }

        bool can_use_early_geometry(gpu_3do_instance const &inst,bool require_size) override
        {
            if(mode!=renderer_mode::ingame || !ogs || !inst.geometry)return false;
            auto const camera=capture_gpu_preview_camera();
            if(!camera.valid)return false;
            if(!require_size)return true;
            if(!camera.perspective)return false;
            std::array<float,3> lo{},hi{};
            if(!inst.geometry->cached_group_bounds(lo,hi))return false;
            auto const mv=gpu_3do_native_modelview(camera.native_view,inst.transform);
            float const tangent=std::tan(camera.camera.fov*0.008726646259971648f);
            if(!(tangent>0.0f))return false;
            float const px=impostor_projected_diameter(mv,lo,hi,
                get<x>(internal_scr_res_f)/(2.0f*tangent));
            return impostor_screen_size_accepts(px,the_config->experimental_skip_3do_size);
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
            auto const state=impostor_transitions.find(inst.shadow_owner);
            // Keep ordinary mesh acquisition during both fade directions.
            // Only a fully completed handoff may bypass native posing.
            if(the_config->impostor_transition_time>0.0f &&
               (state==impostor_transitions.end() ||
                state->second.source!=inst.id ||
                state->second.blend<0.999f))return false;
            // The completed fade may remain active in the hysteresis band.
            // Use the same extended validity check as the presentation path,
            // otherwise the native early skip and the fade state disagree.
            if(the_config->impostor_transition_time>0.0f &&
               state!=impostor_transitions.end() && !state->second.wanted)
                return false;
            // Acquire original geometry BEFORE entering the 2D->3D fade.
            // The billboard remains fully visible until the 110% exit
            // threshold, but native posing is prewarmed above 90% so it
            // cannot appear abruptly in the first reverse-transition frame.
            // Once the handoff completes, faraway models still use early
            // whole-model skipping exactly as before.
            return queue_impostor_debug_draw(inst,mv,true,
                std::tan(camera.camera.fov*0.008726646259971648f),false,
                false,the_config->impostor_transition_time>0.0f?0.90f:1.0f);
        }
        bool queue_impostor_debug_draw(gpu_3do_instance const &inst,
            gpu_3do_matrix34 const &modelview,bool perspective,float tangent,
            bool enqueue=true,bool transition_oversize=false,
            float screen_limit_multiplier=1.0f,bool transition_selection=false)
        {
            bool const profile_selection=transition_selection && the_config->profile_renderer;
            auto reject=[&](size_t reason) {
                if(enqueue && the_config->profile_renderer && reason<impostor_draw_rejects.size())
                    ++impostor_draw_rejects[reason];
                if(profile_selection)++impostor_transition_rejects[reason];
                return false;
            };
            if(!the_config->experimental_impostors ||
               the_config->experimental_auto_3do_lod || !perspective ||
               !impostor_debug_program || !(tangent>0.0f))return reject(6);
            auto const found=impostor_atlases.find(inst.id);
            if(found==impostor_atlases.end())return reject(0);
            auto const &entry=found->second;
            if(entry.next_layer!=entry.axis*entry.axis)return reject(1);
            if(entry.runtime_revision!=last_runtime_revision ||
               entry.whole_model!=the_config->impostor_whole_model ||
               entry.metallic!=the_config->enable_reflections ||
               entry.realtime_metallic!=(the_config->enable_reflections && the_config->enable_reflection_capture) ||
               entry.axis!=unsigned(the_config->impostor_atlas_views) ||
               entry.upper!=the_config->impostor_upper_hemisphere ||
               !entry.target || !entry.target->ready() ||
               entry.target->compact_color()!=the_config->impostor_compact_albedo ||
               entry.target->compact_surface()!=(the_config->impostor_shading && the_config->impostor_compact_surface) ||
               entry.source.lock()!=inst.geometry ||
               entry.views.size()!=entry.axis*entry.axis)return reject(2);
            if(impostor_mesh_rejection(inst))return reject(7);
            double const bias=effective_lod_bias(inst.owning_thing_lod_bias,get_global_lod_bias());
            if(bias==0.0)return reject(5);
            bool const interpolate=the_config->impostor_view_interpolation;
            bool const depth=entry.target->depth_texture()!=0;
            bool const parallax=depth && the_config->impostor_depth_parallax;
            bool const weighting=depth && the_config->impostor_depth_weighting;
            bool const fragment_depth=depth && the_config->impostor_fragment_depth;
            bool const correction=the_config->impostor_perspective_correction;
            float const cutoff=the_config->impostor_view_weight_cutoff;
            impostor_preparation_entry *prepared=nullptr;
            // Only whole-model proxies have an unambiguous Thing owner.
            // Direct-map collisions are harmless misses, not shared results.
            if(the_config->impostor_reuse_billboard_preparation &&
               entry.whole_model && inst.shadow_owner) {
                constexpr size_t slots=4096U;
                if(impostor_preparation_cache.empty())impostor_preparation_cache.resize(slots);
                uint64_t const owner=inst.shadow_owner;
                uint64_t hash=owner;
                hash^=hash>>33U;hash*=0xff51afd7ed558ccdULL;hash^=hash>>33U;
                prepared=&impostor_preparation_cache[size_t(hash)&(slots-1U)];
                unsigned const flags=(interpolate?1U:0U)|(parallax?2U:0U)|
                    (weighting?4U:0U)|(fragment_depth?8U:0U)|(correction?16U:0U)|
                    (the_config->impostor_fold_aware?32U:0U)|(the_config->impostor_projected_aabb_bounds?64U:0U);
                prepared->select({impostor_preparation_epoch,owner,inst.id,
                    entry.shadow_generation,modelview,flags,cutoff,the_config->impostor_billboard_padding});
            }
            // Reject oversized instances before computing directions,
            // interpolation transforms or billboard geometry.
            if(!the_config->impostor_debug_mode) {
                float const pixels_per_tangent=get<x>(internal_scr_res_f)/(2.0f*tangent);
                float px;
                if(prepared && prepared->diameter_ready &&
                   prepared->pixels_per_tangent==pixels_per_tangent) {
                    px=prepared->diameter;
                    if(the_config->profile_renderer)++impostor_diameter_hits;
                } else {
                    px=impostor_projected_diameter(modelview,entry.bounds_min,
                        entry.bounds_max,pixels_per_tangent);
                    if(the_config->profile_renderer)++impostor_diameter_misses;
                    if(prepared) {
                        prepared->pixels_per_tangent=pixels_per_tangent;
                        prepared->diameter=px;prepared->diameter_ready=true;
                    }
                }
                if(px<0.0f)return reject(4);
                float const multiplier=transition_oversize?2.0f:screen_limit_multiplier;
                // Atlas resolution controls image quality and memory, not
                // replacement distance. All selection paths use the same
                // explicit projected screen-size policy.
                if(!impostor_screen_size_accepts(px,the_config->impostor_screen_size,multiplier,bias)) {
                    if(profile_selection && px>impostor_transition_rejected_px) {
                        impostor_transition_rejected_px=px;
                        impostor_transition_rejected_limit=float(multiplier*the_config->impostor_screen_size*bias);
                        impostor_transition_rejected_side=entry.side;
                        impostor_transition_rejected_source=inst.id;
                    }
                    return reject(5);
                }
            }
            impostor_billboard b{};
            if(prepared && prepared->billboard_ready) {
                if(the_config->profile_renderer)++impostor_preparation_hits;
                if(!prepared->billboard.valid)return reject(3);
                if(enqueue)b=prepared->billboard;
            } else {
                if(the_config->profile_renderer)++impostor_preparation_misses;
                b=make_impostor_billboard(modelview,entry.bounds_min,
                    entry.bounds_max,entry.axis,entry.side,interpolate,entry.views.data(),
                    parallax,entry.upper,weighting,fragment_depth,correction,cutoff,
                    the_config->impostor_fold_aware,the_config->impostor_projected_aabb_bounds,
                    the_config->impostor_billboard_padding);
                if(prepared) {
                    prepared->billboard=b;prepared->billboard_ready=true;
                }
                if(!b.valid)return reject(3);
            }
            if(profile_selection)++impostor_transition_accepted;
            if(!enqueue)return true;
            // Never mutate the cached geometry with live per-draw state.
            if(entry.target->surface_texture()) {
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
                // Same sector-tint ownership rule as cached 3DOs. This
                // is owning-sector tint only, never crossing lighting.
                if(inst.sector_tint_valid && the_config->enable_sector_crossing_lighting &&
                   native_sector_palette_mode().load(std::memory_order_relaxed)==2)
                    b.depth_ray[2][3]=impostor_pack_sector_tint(inst.sector_tint);
            }
            if(enqueue && inst.shadow_owner) {
                auto const state=impostor_transitions.find(inst.shadow_owner);
                if(state!=impostor_transitions.end() && state->second.source==inst.id)
                    b.transition=state->second.blend;
            }
            if(enqueue && !the_config->impostor_fragment_depth)
                impostor_bias_raster_depth(b,modelview,entry.bounds_min,entry.bounds_max,the_config->impostor_depth_bias);
            if(enqueue)impostor_draw_jobs.push_back({b,entry.target->color_texture(),
                entry.target->depth_texture(),entry.target->surface_texture(),
                entry.target->emission_texture(),entry.binary_alpha,
                entry.target->depth_texture()!=0 && !entry.target->depth_filtered(),entry.layout->buffer});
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
                auto const &s=impostor_transition_rejects;
                if(impostor_transition_accepted || s[0] || s[1] || s[2] || s[3] ||
                   s[4] || s[5] || s[6] || s[7]) {
                    LOG_INFO("IMPOSTOR transition selection window accepted=",impostor_transition_accepted,
                        " missing=",s[0]," incomplete=",s[1]," stale=",s[2],
                        " unsafe_billboard=",s[3]," near_plane=",s[4],
                        " screen_size=",s[5]," unavailable=",s[6]," mesh_rejected=",s[7],
                        " max_rejected_px=",impostor_transition_rejected_px,
                        " effective_limit_px=",impostor_transition_rejected_limit,
                        " atlas_side=",impostor_transition_rejected_side,
                        " source=",impostor_transition_rejected_source);
                }
                impostor_transition_rejects={};
                impostor_transition_accepted=0;
                impostor_transition_rejected_px=impostor_transition_rejected_limit=0.0f;
                impostor_transition_rejected_side=0;
                impostor_transition_rejected_source=0;
            }
            if(the_config->experimental_impostors && the_config->profile_renderer &&
               gpu_3do_present_serial%120U==0U) {
                LOG_INFO("IMPOSTOR timing window queue_calls=",impostor_queue_calls,
                    " queue_cpu_us=",impostor_queue_ns/1000U,
                    " preparation_hits=",impostor_preparation_hits,
                    " preparation_misses=",impostor_preparation_misses,
                    " diameter_hits=",impostor_diameter_hits,
                    " diameter_misses=",impostor_diameter_misses,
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
                impostor_preparation_hits=impostor_preparation_misses=0;
                impostor_diameter_hits=impostor_diameter_misses=0;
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
                // At most three extra production programs, no new draw batches.
                auto variant_index=[&](impostor_draw_job const &job) -> unsigned {
                    if(shader.specialization_key<0)return 0;
                    return (the_config->impostor_binary_alpha_specialization && job.binary_alpha?1U:0U)|
                        (the_config->impostor_nonemissive_specialization && !job.emission?2U:0U);
                };
                for(auto const &job:impostor_draw_jobs) {
                    unsigned const v=variant_index(job);
                    if(v && !impostor_atlas_programs[v])
                        impostor_atlas_programs[v]=std::make_unique<impostor_debug_shader>(
                            the_config->data_path,shader.writes_fragment_depth,
                            shader.specialization_key|((v&1U)?32768:0)|((v&2U)?65536:0));
                }
                impostor_debug_shader *active=nullptr;
                std::array<bool,4> configured{};
                size_t binary_batches=0,nonemissive_batches=0;
                auto configure=[&](impostor_debug_shader &program) {
                    program.set_packing(the_config->impostor_compact_albedo,
                        the_config->impostor_shading && the_config->impostor_compact_surface);
                    program.set_alpha_threshold(the_config->impostor_alpha_threshold);
                    program.set_debug_mode(the_config->impostor_debug_mode);
                    program.set_color_effects(read_native_jk_hardware_color_effects(),
                                             the_config->enable_baked_overbright);
                    program.set_normal_reprojection(the_config->impostor_atlas_views,
                        the_config->impostor_upper_hemisphere,
                        the_config->impostor_normal_reprojection && the_config->impostor_depth_parallax &&
                        the_config->impostor_shading);
                    program.set_hole_filling(the_config->impostor_depth_parallax
                        ?the_config->impostor_parallax_hole_filling:0);
                    program.set_parallax_validation(the_config->impostor_parallax_validation,
                        the_config->impostor_parallax_refinement,the_config->impostor_parallax_coverage_recovery);
                    program.set_validation_constants(the_config->impostor_validation_tolerance,
                        the_config->impostor_refinement_iterations);
                    program.setup(std::tan(camera.camera.fov*0.008726646259971648f),
                        get<x>(internal_scr_res_f)/get<y>(internal_scr_res_f),camera.far_plane);
                };
                impostor_layout_binding_scope layout_restore;
                auto bind_atlas=[&](impostor_draw_job const &job,bool use_instances) {
                    glBindBufferBase(GL_UNIFORM_BUFFER,0,job.layout_buffer);
                    unsigned const v=variant_index(job);
                    auto *program=v?impostor_atlas_programs[v].get():&shader;
                    if(active!=program) {
                        active=program;active->use_program();
                        if(!configured[v]) {configure(*active);configured[v]=true;}
                        active->set_instanced(use_instances);
                    }
                    if(v&1U)++binary_batches;
                    if(v&2U)++nonemissive_batches;
                    GLuint const color=job.texture,depth_texture=job.depth,
                        surface_texture=job.surface,emission_texture=job.emission;
                    gl::set_active_texture_unit(3);
                    gl::bind_texture_raw(GL_TEXTURE_2D_ARRAY,emission_texture);
                    active->set_emission(emission_texture!=0);
                    gl::set_active_texture_unit(2);
                    gl::bind_texture_raw(GL_TEXTURE_2D_ARRAY,surface_texture);
                    active->set_surface(surface_texture!=0,the_config->enable_baked_overbright);
                    gl::set_active_texture_unit(1);
                    gl::bind_texture_raw(GL_TEXTURE_2D_ARRAY,depth_texture);
                    active->set_depth(depth_texture!=0,job.depth_nearest);
                    gl::set_active_texture_unit(0);
                    gl::bind_texture_raw(GL_TEXTURE_2D_ARRAY,color);
                };
                glDisable(GL_BLEND);glDisable(GL_CULL_FACE);
                glDisable(GL_CLIP_DISTANCE0);glDisable(GL_CLIP_DISTANCE1);glDisable(GL_CLIP_DISTANCE2);
                glDisable(GL_POLYGON_OFFSET_FILL);
                glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LESS);glDepthMask(GL_TRUE);
                glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
                // All variants use the identical vertex source and instance ABI.
                gl::bind_vertex_array(shader.vao);
                // One streaming upload per frame, one instanced draw per
                // atlas. Use core 3.3 vertex divisors so this also works
                // without the experimental SSBO backend.
                size_t const n=impostor_draw_jobs.size();
                GLint previous_buffer=0;
                glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&previous_buffer);
                // Preserve atlas batching, optionally order each batch by
                // increasing view-forward center depth, with stable index ties.
                auto &order=impostor_instance_order;
                auto prepare_order=[&]() {
                    order.resize(n);
                    for(size_t k=0;k<n;++k)order[k]=k;
                    bool const depth_sort=the_config->impostor_depth_sorting;
                    std::sort(order.begin(),order.end(),[&](size_t a,size_t b) {
                        auto const &x=impostor_draw_jobs[a],&y=impostor_draw_jobs[b];
                        if(x.texture!=y.texture)return x.texture<y.texture;
                        if(depth_sort && x.billboard.center[1]!=y.billboard.center[1])
                            return x.billboard.center[1]<y.billboard.center[1];
                        return a<b;
                    });
                };
                bool order_ready=false;
                if(the_config->impostor_instancing && the_config->enable_gpu_instancing &&
                   n>1U && glDrawArraysInstanced && glVertexAttribDivisor &&
                   n<=size_t((std::numeric_limits<GLsizeiptr>::max)())/sizeof(impostor_instance_record) &&
                   n<=size_t((std::numeric_limits<GLsizei>::max)())) {
                    auto &records=impostor_instance_records;
                    prepare_order();order_ready=true;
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
                        for(GLuint attr=0;attr<impostor_instance_record{}.size();++attr) {
                            glEnableVertexAttribArray(attr);
                            glVertexAttribDivisor(attr,1U);
                        }
                        bool const base_instance=the_config->experimental_impostor_base_instance &&
                            modern_gl::api.draw_arrays_instanced_base_instance!=nullptr;
                        if(base_instance) {
                            for(GLuint attr=0;attr<impostor_instance_record{}.size();++attr)
                                glVertexAttribPointer(attr,4,GL_FLOAT,GL_FALSE,
                                    GLsizei(sizeof(impostor_instance_record)),
                                    reinterpret_cast<void const *>(uintptr_t(attr)*16U));
                        }
                        for(size_t first=0;first<n;) {
                            GLuint const texture=impostor_draw_jobs[order[first]].texture;
                            size_t end=first+1U;
                            while(end<n && impostor_draw_jobs[order[end]].texture==texture)++end;
                            bind_atlas(impostor_draw_jobs[order[first]],true);
                            if(base_instance) {
                                modern_gl::api.draw_arrays_instanced_base_instance(GL_TRIANGLE_STRIP,0,4,
                                    GLsizei(end-first),GLuint(first));
                            } else {
                                for(GLuint attr=0;attr<impostor_instance_record{}.size();++attr) {
                                    uintptr_t const offset=first*sizeof(impostor_instance_record)+attr*16U;
                                    glVertexAttribPointer(attr,4,GL_FLOAT,GL_FALSE,
                                        GLsizei(sizeof(impostor_instance_record)),
                                        reinterpret_cast<void const *>(offset));
                                }
                                glDrawArraysInstanced(GL_TRIANGLE_STRIP,0,4,GLsizei(end-first));
                            }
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
                    bool const sorted=the_config->impostor_depth_sorting;
                    if(sorted && !order_ready)prepare_order();
                    GLuint previous=0;
                    for(size_t k=0;k<n;++k) {
                        auto const &job=impostor_draw_jobs[sorted?order[k]:k];
                        if(job.texture!=previous) {
                            bind_atlas(job,false);
                            previous=job.texture;
                        }
                        active->set_billboard(job.billboard);
                        glDrawArrays(GL_TRIANGLE_STRIP,0,4);
                        ++draws;
                    }
                }
                if(the_config->profile_renderer && gpu_3do_present_serial%120U==0U)
                    LOG_INFO("IMPOSTOR atlas specialization binary_batches=",binary_batches,
                        " nonemissive_batches=",nonemissive_batches,
                        " reuse_depth_samples=",the_config->impostor_reuse_depth_samples);
                glBindBuffer(GL_ARRAY_BUFFER,GLuint(previous_buffer));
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
                         " view_weight_cutoff=",the_config->impostor_view_weight_cutoff,
                         " depth_sorting=",the_config->impostor_depth_sorting,
                         " raster_depth_bias=",the_config->impostor_fragment_depth?0.0f:the_config->impostor_depth_bias,
                         " experimental_shader=",the_config->experimental_impostor_shader,
                         " shader_key=",shader.specialization_key,
                         " base_instance=",the_config->experimental_impostor_base_instance &&
                             modern_gl::api.draw_arrays_instanced_base_instance!=nullptr,
                         " interpolation=",the_config->impostor_view_interpolation,
                         " upper_hemisphere=",the_config->impostor_upper_hemisphere,
                         " depth_parallax=",the_config->impostor_depth_parallax,
                         " normal_reprojection=",the_config->impostor_normal_reprojection &&
                                                  the_config->impostor_depth_parallax &&
                                                  the_config->impostor_shading,
                         " parallax_validation=",the_config->impostor_parallax_validation &&
                                                  the_config->impostor_depth_parallax,
                         " parallax_refinement=",the_config->impostor_parallax_refinement &&
                                                  the_config->impostor_parallax_validation &&
                                                  the_config->impostor_depth_parallax,
                         " hole_filling=",the_config->impostor_depth_parallax
                                                  ?the_config->impostor_parallax_hole_filling:0,
                         " parallax_coverage_recovery=",the_config->impostor_parallax_coverage_recovery &&
                                                  the_config->impostor_parallax_validation &&
                                                  the_config->impostor_depth_parallax &&
                                                  the_config->impostor_view_interpolation,
                         " alpha_threshold=",the_config->impostor_alpha_threshold,
                         " perspective_correction=",the_config->impostor_perspective_correction &&
                                                   the_config->impostor_depth_parallax,
                         " depth_weighting=",the_config->impostor_depth_weighting &&
                                              the_config->impostor_view_interpolation,
                         " fragment_depth=",shader.writes_fragment_depth,
                         " shading=",the_config->impostor_shading,
                         " transition_active=",std::count_if(frame_impostor_blends.begin(),
                             frame_impostor_blends.end(),[](float f){return f>0.0f && f<1.0f;}),
                         " whole_models=",std::count(frame_impostor_model_decisions.begin(),
                             frame_impostor_model_decisions.end(),uint8_t(1)),
                         " draw_calls=",draws," instanced=",instanced?1:0,
                         " instanced_meshes=",instances," upload_bytes=",uploaded_bytes,
                         " submit_cpu_us=",std::chrono::duration_cast<std::chrono::microseconds>(
                             std::chrono::steady_clock::now()-started).count());
            impostor_draw_jobs.clear();
        }
