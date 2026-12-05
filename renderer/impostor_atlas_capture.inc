        // Rigid mesh-local geometry is independent of the hierarchy pose
        // and owning Thing motion. Never bake procedural or faded geometry.
        bool impostor_mesh_eligible(gpu_3do_instance const &inst) const
        {
            if(!inst.geometry || !inst.id || !inst.shadow_owner || inst.shadow_only ||
               inst.camera_hud || inst.is_sprite_quad || inst.is_projected_decal ||
               inst.transient_procedural || inst.skybox_vertex_lighting ||
               inst.saber_trail_active || inst.world_lighting_exempt ||
               inst.effective_geometry_mode!=4U || inst.thing_opacity<0.999f ||
               inst.geometry->indices.size()/3U<
                   unsigned(the_config->impostor_min_mesh_triangles) ||
               !gpu_3do_orthonormal_basis(inst.transform,0.005f))return false;
            uintptr_t const owner=uintptr_t(uint32_t(inst.shadow_owner>>32U));
            uint32_t flags=0,signature=0,render_type=0,linked=0;
            auto read=[](uintptr_t a,void *b,size_t n) {
                return engine_material_debug::read_bytes(a,b,n);
            };
            return planar_reflection_valid_native_pointer(owner) &&
                read(owner,&flags,4U) && read(owner+0x74U,&signature,4U) &&
                read(owner+0xc4U,&render_type,4U) && read(owner+0x108U,&linked,4U) &&
                signature==uint32_t(inst.shadow_owner) && linked==owner &&
                render_type==1U && (flags&(0x2U|0x10U|0x20U|0x80000U))==0U;
        }
        void render_impostor_atlas_captures()
        {
            if(!the_config->experimental_impostors || !the_config->use_gpu_cache ||
               mode!=renderer_mode::ingame || the_config->experimental_auto_3do_lod ||
               !engine_material_debug::matches_tested_executable())return;
            unsigned const axis=unsigned(the_config->impostor_atlas_views);
            constexpr uint64_t budget=64ULL*1024ULL*1024ULL;
            uint64_t used=0;
            for(auto it=impostor_atlases.begin();it!=impostor_atlases.end();) {
                if(it->second.source.expired() ||
                   it->second.runtime_revision!=last_runtime_revision)
                    it=impostor_atlases.erase(it);
                else {used+=impostor_rgba8_bytes(it->second.side,it->second.axis);++it;}
            }
            gpu_3do_instance const *candidate=nullptr;
            // Rotate the search so an unsupported/oversized model cannot
            // starve all later candidates. Prefer an existing partial atlas.
            size_t const count=frame_gpu_3do_instances.size();
            if(!count)return;
            size_t chosen_index=0;
            for(size_t n=0;n<count;++n) {
                size_t const index=(impostor_capture_cursor+n)%count;
                auto const &inst=frame_gpu_3do_instances[index];
                if(!inst.geometry || !inst.id)continue;
                auto found=impostor_atlases.find(inst.id);
                if(found!=impostor_atlases.end() &&
                   found->second.next_layer>=found->second.axis*found->second.axis)continue;
                if(!impostor_mesh_eligible(inst))continue;
                if(!candidate || found!=impostor_atlases.end()) {
                    candidate=&inst;chosen_index=index;
                }
                if(found!=impostor_atlases.end())break;
            }
            if(!candidate)return;
            impostor_capture_cursor=(chosen_index+1U)%count;
            auto const &inst=*candidate;
            std::array<float,3> lo{},hi{};
            if(!inst.geometry->cached_group_bounds(lo,hi))return;
            float const diameter=std::sqrt(
                (hi[0]-lo[0])*(hi[0]-lo[0])+
                (hi[1]-lo[1])*(hi[1]-lo[1])+
                (hi[2]-lo[2])*(hi[2]-lo[2]));
            unsigned const side=impostor_view_resolution(diameter,
                the_config->impostor_standard_resolution,the_config->impostor_max_resolution);
            if(!side)return;
            // Validate all ranges before allocating or drawing, avoiding
            // partial/diagnostic-magenta captures. No live monitor feedback.
            struct range {gpu_3do_group const *group;gpu_3do_texture material;};
            std::vector<range> ranges;
            camera_to_mat_drawing=true;
            bool valid=true;
            for(auto const &group:inst.geometry->groups) {
                if(!group.count)continue;
                auto mat=group.solid_color?resolve_gpu_3do_solid_material(group,false):
                    resolve_gpu_3do_material(group);
                if(mat.special || mat.emissive_only || mat.blend!=material_blend_mode::normal ||
                   !std::isfinite(mat.opacity) || mat.opacity<=0.0f ||
                   mat.albedo_transition!=0.0f ||
                   get<0>(mat.albedo_scroll)!=0.0f || get<1>(mat.albedo_scroll)!=0.0f ||
                   (mat.albedo_source!=2 && !(mat.albedo_source==1 && mat.has_image))) {
                    valid=false;break;
                }
                ranges.push_back({&group,std::move(mat)});
            }
            camera_to_mat_drawing=false;
            if(!valid || ranges.empty()) {
                // Drop incomplete atlases when their source becomes unsupported.
                impostor_atlases.erase(inst.id);
                return;
            }
            auto found=impostor_atlases.find(inst.id);
            if(found==impostor_atlases.end()) {
                uint64_t const bytes=impostor_rgba8_bytes(side,axis);
                if(bytes>budget || used>budget-bytes)return;
                impostor_atlas_entry entry{};
                entry.source=inst.geometry;entry.side=side;entry.axis=axis;
                entry.bounds_min=lo;entry.bounds_max=hi;
                entry.runtime_revision=last_runtime_revision;
                entry.target=std::make_unique<reflection_probe_capture_target>();
                if(!entry.target->ensure(int(side),int(axis*axis),true))return;
                entry.views.reserve(axis*axis);
                found=impostor_atlases.emplace(inst.id,std::move(entry)).first;
                if(the_config->profile_renderer)
                    LOG_INFO("IMPOSTOR begin id=",inst.id," diameter=",diameter,
                             " side=",side," views=",axis*axis," rgba8_bytes=",bytes);
            }
            auto &entry=found->second;
            if(entry.side!=side || entry.axis!=axis ||
               entry.next_layer>=axis*axis)return;
            auto const capture=make_impostor_capture_view(lo,hi,entry.next_layer,axis,side);
            if(!capture.valid)return;
            auto const projection=make_offscreen_capture_projection(int(side),int(side),
                0.0f,capture.span,capture.far_plane);
            if(!projection.valid)return;
            auto const begin=std::chrono::steady_clock::now();
            {
                offscreen_capture_gl_scope restore;
                if(!planar_capture_program)
                    planar_capture_program=std::make_unique<planar_reflection_capture_shader>(
                        the_config->data_path);
                auto &shader=*planar_capture_program;
                glBindFramebuffer(GL_FRAMEBUFFER,entry.target->framebuffer());
                if(!entry.target->select_layer(int(entry.next_layer)))return;
                glViewport(0,0,int(side),int(side));
                glDisable(GL_BLEND);glDisable(GL_SCISSOR_TEST);glDisable(GL_STENCIL_TEST);
                glDisable(GL_POLYGON_OFFSET_FILL);glDisable(GL_FRAMEBUFFER_SRGB);
                glDisable(GL_CLIP_DISTANCE0);glDisable(GL_CLIP_DISTANCE1);glDisable(GL_CLIP_DISTANCE2);
                glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LESS);glDepthMask(GL_TRUE);
                glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
                glClearColor(0,0,0,0);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
                shader.use_program();
                shader.set_capture_sky(0,world_cache_sky_info{},{{0,0,0}},engine_camera{},
                                       0.0f,int(side),int(side),{{0,0}});
                shader.set_world_surface_descriptors(0);
                shader.set_projection(projection);shader.set_capture_unlit(true);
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
                shader.set_modelview(capture.matrix,true,mesh->second->vertex_format);
                gl::bind_vertex_array(mesh->second->vao);
                gl::set_face_cull_mode(gl::face_mode::back);
                gl::set_front_face_raw(GL_CCW);
                for(auto const &range:ranges) {
                    auto const &g=*range.group;auto const &mat=range.material;
                    bool const textured=!g.solid_color && mat.albedo_source==1 && mat.has_image;
                    gl::set_active_texture_unit(0);
                    gl::bind_texture(gl::texture_bind_target::texture_2d,
                                     textured?mat.texture:gl::default_texture);
                    // Preserve coverage for fractional alpha; hard masks
                    // retain binary silhouette. Reflective lighting is omitted.
                    bool const fractional=mat.dithered || (!mat.masked && mat.alpha) ||
                        mat.opacity<0.999f || (g.face_type&2U)!=0U;
                    shader.set_material(mat.width,mat.height,mat.tint,
                        mat.albedo_scroll,textured,mat.masked?mat.alpha_cutoff:0.0f);
                    // Material opacity is already in material_tint.a.
                    shader.set_thing_fade((g.face_type&2U)?0.5f:1.0f,fractional?3:0);
                    gl::set_cull_face_enabled(!(g.nonplanar || (g.face_type&1U)));
                    gl::draw_elements(gl::element_type::triangles,GLsizei(g.count),
                        mesh->second->gl_index_type(),
                        static_cast<ptrdiff_t>(mesh->second->index_offset(g.offset)));
                }
                shader.set_thing_fade(1.0f,0);
            }
            entry.views.push_back(capture);
            ++entry.next_layer;
            entry.cpu_us+=uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now()-begin).count());
            if(entry.next_layer==axis*axis && the_config->profile_renderer)
                LOG_INFO("IMPOSTOR ready id=",inst.id," side=",side,
                         " views=",entry.next_layer," cpu_us=",entry.cpu_us,
                         " rgba8_bytes=",impostor_rgba8_bytes(side,axis));
        }

        bool queue_impostor_debug_draw(gpu_3do_instance const &inst,
            gpu_3do_matrix34 const &modelview,bool perspective,float tangent)
        {
            if(!the_config->experimental_impostors || !the_config->impostor_debug_mode ||
               the_config->experimental_auto_3do_lod || !perspective ||
               !impostor_debug_program || !(tangent>0.0f))return false;
            auto const found=impostor_atlases.find(inst.id);
            if(found==impostor_atlases.end())return false;
            auto const &entry=found->second;
            if(entry.next_layer!=entry.axis*entry.axis ||
               entry.runtime_revision!=last_runtime_revision ||
               !entry.target || !entry.target->ready() ||
               entry.source.lock()!=inst.geometry || !impostor_mesh_eligible(inst))
                return false;
            auto const b=make_impostor_billboard(modelview,entry.bounds_min,
                entry.bounds_max,entry.axis,entry.side);
            if(!b.valid)return false;
            if(the_config->impostor_debug_mode==2) {
                float const diameter=std::sqrt(impostor_dot(b.right,b.right));
                float const depth=b.center[1]-diameter*0.5f;
                if(!(depth>0.01f))return false;
                float const px=diameter*get<x>(internal_scr_res_f)/(2.0f*tangent*depth);
                if(px>the_config->impostor_screen_size || px>float(entry.side))return false;
            }
            impostor_draw_jobs.push_back({b,entry.target->color_texture()});
            return true;
        }
        void draw_impostor_debug_jobs()
        {
            if(impostor_draw_jobs.empty() || !impostor_debug_program)return;
            auto const &camera=frame_gpu_3do_camera;
            auto &shader=*impostor_debug_program;
            {
                offscreen_capture_gl_scope restore;
                gl::set_active_texture_unit(0);
                GLint previous_array=0;
                glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY,&previous_array);
                glDisable(GL_BLEND);glDisable(GL_CULL_FACE);
                glDisable(GL_CLIP_DISTANCE0);glDisable(GL_CLIP_DISTANCE1);glDisable(GL_CLIP_DISTANCE2);
                glDisable(GL_POLYGON_OFFSET_FILL);
                glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LESS);glDepthMask(GL_TRUE);
                glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
                shader.use_program();
                shader.setup(std::tan(camera.camera.fov*0.008726646259971648f),
                    get<x>(internal_scr_res_f)/get<y>(internal_scr_res_f),camera.far_plane);
                gl::bind_vertex_array(shader.vao);
                GLuint previous=0;
                for(auto const &job:impostor_draw_jobs) {
                    if(job.texture!=previous) {
                        gl::bind_texture_raw(GL_TEXTURE_2D_ARRAY,job.texture);
                        previous=job.texture;
                    }
                    shader.set_billboard(job.billboard);
                    glDrawArrays(GL_TRIANGLES,0,6);
                }
                gl::bind_texture_raw(GL_TEXTURE_2D_ARRAY,GLuint(previous_array));
            }
            if(the_config->profile_renderer && gpu_3do_present_serial%120U==0U)
                LOG_INFO("IMPOSTOR draw meshes=",impostor_draw_jobs.size(),
                         " triangles=",impostor_draw_jobs.size()*2U,
                         " mode=",the_config->impostor_debug_mode);
            impostor_draw_jobs.clear();
        }
