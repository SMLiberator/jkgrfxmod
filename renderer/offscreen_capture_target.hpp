#pragma once
// Reusable non-MSAA HDR color/depth target for offscreen cameras.
// Uses no native rdCamera, no G-buffer and no main framebuffer attachments.
#include "glad/glad.h"
#include "glutil/gl.hpp"
#include <algorithm>

namespace jkgm {
// Native/temporary GL state edits must never leave an old cached binding.
struct offscreen_capture_state_invalidator {
    ~offscreen_capture_state_invalidator() {gl::invalidate_cached_state();}
};
class offscreen_capture_target {
    GLuint fbo_=0,color_=0,depth_=0;
    int width_=0,height_=0;
    bool failed_=false;
    bool repeat_wrap_=false;
public:
    offscreen_capture_target()=default;
    offscreen_capture_target(offscreen_capture_target const &)=delete;
    offscreen_capture_target &
        operator=(offscreen_capture_target const &)=delete;
    ~offscreen_capture_target(){release();}
    void release() {
        offscreen_capture_state_invalidator invalidate_on_return;
        if(depth_)glDeleteRenderbuffers(1,&depth_);
        if(color_)glDeleteTextures(1,&color_);
        if(fbo_)glDeleteFramebuffers(1,&fbo_);
        depth_=color_=fbo_=0;
        width_=height_=0;
        repeat_wrap_=false;
    }
    // Ordinary reflection captures clamp at the border. CameraToMat
    // replaces a tiled JK MAT, so its sampled image must repeat instead.
    bool ensure(int width,int height,bool repeat_wrap=false) {
        offscreen_capture_state_invalidator invalidate_on_return;
        if(width<=0 || height<=0 || width>16384 || height>16384)
            return false;
        if(failed_ && width==width_ && height==height_ &&
           repeat_wrap_==repeat_wrap)return false;
        if(fbo_ && width_==width && height_==height &&
           repeat_wrap_==repeat_wrap)return true;
        GLint max_size=0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE,&max_size);
        if(width>max_size || height>max_size)return false;
        GLint old_draw=0,old_read=0,old_active=0,old_tex=0,old_rb=0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&old_draw);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&old_read);
        glGetIntegerv(GL_ACTIVE_TEXTURE,&old_active);
        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D,&old_tex);
        glGetIntegerv(GL_RENDERBUFFER_BINDING,&old_rb);
        release();
        width_=width;height_=height;failed_=false;
        repeat_wrap_=repeat_wrap;
        glGenFramebuffers(1,&fbo_);
        glGenTextures(1,&color_);
        glGenRenderbuffers(1,&depth_);
        glBindFramebuffer(GL_FRAMEBUFFER,fbo_);
        glBindTexture(GL_TEXTURE_2D,color_);
        // Capture scene-linear HDR emission without clipping window/light
        // intensities to 8-bit RGB before Fresnel and post-exposure.
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA16F,width,height,0,
                     GL_RGBA,GL_HALF_FLOAT,nullptr);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,
                        repeat_wrap?GL_REPEAT:GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,
                        repeat_wrap?GL_REPEAT:GL_CLAMP_TO_EDGE);
        // Allocate the mip chain so the texture is complete before the first
        // capture; subsequent frames refresh it once after drawing.
        glGenerateMipmap(GL_TEXTURE_2D);
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,
                               GL_TEXTURE_2D,color_,0);
        glBindRenderbuffer(GL_RENDERBUFFER,depth_);
        glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT24,width,height);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,
                                  GL_RENDERBUFFER,depth_);
        GLenum const draw=GL_COLOR_ATTACHMENT0;
        glDrawBuffers(1,&draw);
        glReadBuffer(GL_COLOR_ATTACHMENT0);
        GLenum const status=glCheckFramebufferStatus(GL_FRAMEBUFFER);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,GLuint(old_draw));
        glBindFramebuffer(GL_READ_FRAMEBUFFER,GLuint(old_read));
        glBindRenderbuffer(GL_RENDERBUFFER,GLuint(old_rb));
        glBindTexture(GL_TEXTURE_2D,GLuint(old_tex));
        glActiveTexture(GLenum(old_active));
        if(status!=GL_FRAMEBUFFER_COMPLETE) {
            release();width_=width;height_=height;failed_=true;
            repeat_wrap_=repeat_wrap;
            return false;
        }
        return true;
    }
    GLuint framebuffer()const{return fbo_;}
    GLuint color_texture()const{return color_;}
    int width()const{return width_;}
    int height()const{return height_;}
    uint64_t logical_payload_bytes() const {
        if(!ready())return 0;
        uint64_t pixels=0;
        for(int w=width_,h=height_;;w=w>1?w/2:1,h=h>1?h/2:1) {
            pixels+=uint64_t(w)*uint64_t(h);
            if(w==1 && h==1)break;
        }
        return pixels*8U+uint64_t(width_)*height_*4U;
    }
    bool ready()const{return fbo_!=0 && color_!=0 && depth_!=0;}
};



// Independent mipmaps for each probe face avoid the cross-face bleeding of a
// tiled 2D atlas. The same object can allocate one layer for hemi or six for
// cube, without consuming more fragment texture units. OpenGL 3.3 compatible.
class reflection_probe_capture_target {
    GLuint fbo_=0,color_=0,depth_=0,depth_array_=0,surface_array_=0,emission_array_=0;
    int side_=0,layers_=0;
    bool impostor_=false,compact_color_=false,compact_surface_=false;
    bool depth_filtered_=false;
public:
    reflection_probe_capture_target()=default;
    reflection_probe_capture_target(reflection_probe_capture_target const &)=delete;
    reflection_probe_capture_target &operator=(
        reflection_probe_capture_target const &)=delete;
    ~reflection_probe_capture_target(){release();}
    void release() {
        offscreen_capture_state_invalidator invalidate_on_return;
        if(depth_)glDeleteRenderbuffers(1,&depth_);
        if(depth_array_)glDeleteTextures(1,&depth_array_);
        if(surface_array_)glDeleteTextures(1,&surface_array_);
        if(emission_array_)glDeleteTextures(1,&emission_array_);
        if(color_)glDeleteTextures(1,&color_);
        if(fbo_)glDeleteFramebuffers(1,&fbo_);
        depth_=depth_array_=surface_array_=emission_array_=color_=fbo_=0;side_=layers_=0;
    }
    bool ensure(int side,int layers,bool impostor=false,bool filtered=true,
                bool retain_depth=false,bool retain_surface=false,bool retain_emission=false,
                bool compact_color=false,bool compact_surface=false,
                bool depth_filtered=false) {
        offscreen_capture_state_invalidator invalidate_on_return;
        if(side<1 || layers<1 || layers>(impostor?256:6))return false;
        retain_depth=impostor && retain_depth;
        depth_filtered=retain_depth && depth_filtered;
        retain_surface=impostor && retain_surface;
        retain_emission=impostor && retain_emission;
        compact_color=impostor && compact_color;
        compact_surface=retain_surface && compact_surface;
        if(ready() && side==side_ && layers==layers_ && impostor==impostor_ &&
           (depth_array_!=0)==retain_depth &&
           (surface_array_!=0)==retain_surface &&
           (emission_array_!=0)==retain_emission &&
           compact_color_==compact_color && compact_surface_==compact_surface &&
           depth_filtered_==depth_filtered)return true;
        GLint max_size=0,max_layers=0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE,&max_size);
        glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS,&max_layers);
        if(side>max_size || layers>max_layers)return false;
        GLint old_draw=0,old_read=0,old_active=0,old_array=0,old_rb=0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&old_draw);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&old_read);
        glGetIntegerv(GL_ACTIVE_TEXTURE,&old_active);
        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY,&old_array);
        glGetIntegerv(GL_RENDERBUFFER_BINDING,&old_rb);
        release();
        glGenFramebuffers(1,&fbo_);
        glGenTextures(1,&color_);
        glGenRenderbuffers(1,&depth_);
        glBindFramebuffer(GL_FRAMEBUFFER,fbo_);
        glBindTexture(GL_TEXTURE_2D_ARRAY,color_);
        glTexImage3D(GL_TEXTURE_2D_ARRAY,0,impostor?(compact_color?GL_RGBA4:GL_RGBA8):GL_RGBA16F,
                     side,side,layers,0,GL_RGBA,
                     impostor?GL_UNSIGNED_BYTE:GL_HALF_FLOAT,nullptr);
        glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MIN_FILTER,
                        impostor?(filtered?GL_LINEAR:GL_NEAREST):GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MAG_FILTER,
                        impostor && !filtered?GL_NEAREST:GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        if(!impostor)glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
        glFramebufferTextureLayer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,
                                  color_,0,0);
        glBindRenderbuffer(GL_RENDERBUFFER,depth_);
        glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT24,side,side);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,
                                  GL_RENDERBUFFER,depth_);
        if(retain_depth) {
            glGenTextures(1,&depth_array_);
            glBindTexture(GL_TEXTURE_2D_ARRAY,depth_array_);
            glTexImage3D(GL_TEXTURE_2D_ARRAY,0,GL_R8,side,side,layers,0,
                         GL_RED,GL_UNSIGNED_BYTE,nullptr);
            // Experimental raw depth interpolation. Surface metadata and
            // scratch resolve remain nearest; no atlas format changes.
            glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MIN_FILTER,depth_filtered?GL_LINEAR:GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MAG_FILTER,depth_filtered?GL_LINEAR:GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            glFramebufferTextureLayer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT1,depth_array_,0,0);
        }
        if(retain_surface) {
            glGenTextures(1,&surface_array_);
            glBindTexture(GL_TEXTURE_2D_ARRAY,surface_array_);
            glTexImage3D(GL_TEXTURE_2D_ARRAY,0,compact_surface?GL_RGB8:GL_RGBA8,side,side,layers,0,
                         compact_surface?GL_RGB:GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
            glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            glFramebufferTextureLayer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT2,surface_array_,0,0);
        }
        if(retain_emission) {
            glGenTextures(1,&emission_array_);
            glBindTexture(GL_TEXTURE_2D_ARRAY,emission_array_);
            glTexImage3D(GL_TEXTURE_2D_ARRAY,0,GL_R11F_G11F_B10F,side,side,layers,0,
                         GL_RGB,GL_FLOAT,nullptr);
            glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MIN_FILTER,filtered?GL_LINEAR:GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MAG_FILTER,filtered?GL_LINEAR:GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            glFramebufferTextureLayer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT3,emission_array_,0,0);
        }
        GLenum const draws[4]={GL_COLOR_ATTACHMENT0,
            retain_depth?GL_COLOR_ATTACHMENT1:GL_NONE,
            retain_surface?GL_COLOR_ATTACHMENT2:GL_NONE,
            retain_emission?GL_COLOR_ATTACHMENT3:GL_NONE};
        glDrawBuffers(retain_emission?4:(retain_surface?3:(retain_depth?2:1)),draws);
        glReadBuffer(GL_COLOR_ATTACHMENT0);
        GLenum const status=glCheckFramebufferStatus(GL_FRAMEBUFFER);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,GLuint(old_draw));
        glBindFramebuffer(GL_READ_FRAMEBUFFER,GLuint(old_read));
        glBindRenderbuffer(GL_RENDERBUFFER,GLuint(old_rb));
        glBindTexture(GL_TEXTURE_2D_ARRAY,GLuint(old_array));
        glActiveTexture(GLenum(old_active));
        if(status!=GL_FRAMEBUFFER_COMPLETE) {release();return false;}
        side_=side;layers_=layers;impostor_=impostor;
        compact_color_=compact_color;compact_surface_=compact_surface;
        depth_filtered_=depth_filtered;
        return true;
    }
    // Call with this framebuffer already bound; depth is cleared by caller.
    bool select_layer(int layer)const {
        if(!ready() || layer<0 || layer>=layers_)return false;
        glFramebufferTextureLayer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,
                                  color_,0,layer);
        if(depth_array_)
            glFramebufferTextureLayer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT1,depth_array_,0,layer);
        if(surface_array_)
            glFramebufferTextureLayer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT2,surface_array_,0,layer);
        if(emission_array_)
            glFramebufferTextureLayer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT3,emission_array_,0,layer);
        return glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
    }
    GLuint framebuffer()const{return fbo_;}
    GLuint color_texture()const{return color_;}
    GLuint depth_texture()const{return depth_array_;}
    GLuint surface_texture()const{return surface_array_;}
    GLuint emission_texture()const{return emission_array_;}
    bool compact_color()const{return compact_color_;}
    bool compact_surface()const{return compact_surface_;}
    bool depth_filtered()const{return depth_filtered_;}
    int width()const{return side_;}
    int height()const{return side_;}
    int layers()const{return layers_;}
    uint64_t logical_payload_bytes() const {
        if(!ready())return 0;
        uint64_t const face=uint64_t(side_)*side_;
        uint64_t const texels=face*layers_;
        uint64_t color_texels=texels;
        if(!impostor_)
            for(int side=side_/2;side>0;side/=2)
                color_texels+=uint64_t(side)*side*layers_;
        return color_texels*(impostor_?(compact_color_?2U:4U):8U)+face*4U+
            texels*((depth_array_?1U:0U)+(surface_array_?(compact_surface_?3U:4U):0U)+
                    (emission_array_?4U:0U));
    }
    bool ready()const{return fbo_!=0 && color_!=0 && depth_!=0;}
};

// One reusable, single-view bake target. Floating point accumulation avoids
// repeated RGBA4/RGBA8 quantization. Binary marker and nearest-surface
// metadata are written separately, never blended.
class impostor_composite_target {
    GLuint fbo_=0,depth_=0;
    GLuint textures_[5]{}; // color, encoded depth, surface, emission, binary marker
    int side_=0;
public:
    impostor_composite_target()=default;
    impostor_composite_target(impostor_composite_target const &)=delete;
    impostor_composite_target &operator=(impostor_composite_target const &)=delete;
    ~impostor_composite_target(){release();}
    void release() {
        offscreen_capture_state_invalidator invalidate;
        if(fbo_)glDeleteFramebuffers(1,&fbo_);
        if(depth_)glDeleteRenderbuffers(1,&depth_);
        glDeleteTextures(5,textures_);
        for(auto &t:textures_)t=0;
        fbo_=depth_=0;side_=0;
    }
    bool ensure(int side) {
        if(side_==side && fbo_)return true;
        if(side<=0 || side>512)return false;
        release();
        offscreen_capture_state_invalidator invalidate;
        GLint old_rb=0;
        glGetIntegerv(GL_RENDERBUFFER_BINDING,&old_rb);
        glGenFramebuffers(1,&fbo_);
        glGenRenderbuffers(1,&depth_);
        glGenTextures(5,textures_);
        glBindFramebuffer(GL_FRAMEBUFFER,fbo_);
        glActiveTexture(GL_TEXTURE0);
        GLenum const formats[5]={GL_RGBA16F,GL_R8,GL_RGBA8,GL_RGBA16F,GL_R8};
        for(unsigned i=0;i<5;++i) {
            glBindTexture(GL_TEXTURE_2D,textures_[i]);
            bool const red=i==1 || i==4;
            glTexImage2D(GL_TEXTURE_2D,0,formats[i],side,side,0,
                red?GL_RED:GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0+i,
                                   GL_TEXTURE_2D,textures_[i],0);
        }
        glBindRenderbuffer(GL_RENDERBUFFER,depth_);
        glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT24,side,side);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,
                                  GL_RENDERBUFFER,depth_);
        glBindRenderbuffer(GL_RENDERBUFFER,GLuint(old_rb));
        GLenum const draws[4]={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1,
                              GL_COLOR_ATTACHMENT2,GL_COLOR_ATTACHMENT3};
        glDrawBuffers(4,draws);
        if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) {
            release();return false;
        }
        side_=side;return true;
    }
    GLuint framebuffer()const{return fbo_;}
    GLuint texture(unsigned i)const{return textures_[i];}
};

// Additional state touched only by the atlas composite/resolve path.
// Ordinary reflection captures retain their existing state scope.
class impostor_composite_gl_scope {
    GLint textures_[3]{},active_=0,equation_rgb_=GL_FUNC_ADD,equation_alpha_=GL_FUNC_ADD;
public:
    impostor_composite_gl_scope() {
        glGetIntegerv(GL_ACTIVE_TEXTURE,&active_);
        for(unsigned i=0;i<3;++i) {
            glActiveTexture(GL_TEXTURE2+i);
            glGetIntegerv(GL_TEXTURE_BINDING_2D,&textures_[i]);
        }
        glActiveTexture(GLenum(active_));
        glGetIntegerv(GL_BLEND_EQUATION_RGB,&equation_rgb_);
        glGetIntegerv(GL_BLEND_EQUATION_ALPHA,&equation_alpha_);
    }
    ~impostor_composite_gl_scope() {
        for(unsigned i=0;i<3;++i) {
            glActiveTexture(GL_TEXTURE2+i);
            glBindTexture(GL_TEXTURE_2D,GLuint(textures_[i]));
        }
        glActiveTexture(GLenum(active_));
        glBlendEquationSeparate(GLenum(equation_rgb_),GLenum(equation_alpha_));
        gl::invalidate_cached_state();
    }
};

// Scoped GL state for the experimental pass. The legacy renderer expects
// very particular program/texture/VAO/blend/depth state after its draws.
class offscreen_capture_gl_scope {
    GLint draw_=0,read_=0,viewport_[4]{},program_=0,vao_=0;
    GLint active_=0,texture0_=0,texture1_=0,front_=GL_CCW,cull_=GL_BACK;
    GLint depth_func_=GL_LESS,blend_src_rgb_=GL_ONE,blend_dst_rgb_=GL_ZERO;
    GLint blend_src_alpha_=GL_ONE,blend_dst_alpha_=GL_ZERO;
    GLboolean depth_mask_=GL_TRUE,color_mask_[4]{};
    GLfloat clear_color_[4]{};
    GLboolean blend_=GL_FALSE,depth_test_=GL_FALSE,cull_test_=GL_FALSE;
    GLboolean scissor_=GL_FALSE,stencil_=GL_FALSE;
    GLboolean framebuffer_srgb_=GL_FALSE,dither_=GL_FALSE;
    GLboolean polygon_offset_=GL_FALSE;
    GLboolean clip_distance_[3]{GL_FALSE,GL_FALSE,GL_FALSE};
public:
    offscreen_capture_gl_scope() {
        offscreen_capture_state_invalidator invalidate_on_return;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&draw_);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read_);
        glGetIntegerv(GL_VIEWPORT,viewport_);
        glGetIntegerv(GL_CURRENT_PROGRAM,&program_);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&vao_);
        glGetIntegerv(GL_ACTIVE_TEXTURE,&active_);
        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D,&texture0_);
        glActiveTexture(GL_TEXTURE1);
        glGetIntegerv(GL_TEXTURE_BINDING_2D,&texture1_);
        glActiveTexture(GLenum(active_));
        glGetIntegerv(GL_FRONT_FACE,&front_);
        glGetIntegerv(GL_CULL_FACE_MODE,&cull_);
        glGetIntegerv(GL_DEPTH_FUNC,&depth_func_);
        glGetIntegerv(GL_BLEND_SRC_RGB,&blend_src_rgb_);
        glGetIntegerv(GL_BLEND_DST_RGB,&blend_dst_rgb_);
        glGetIntegerv(GL_BLEND_SRC_ALPHA,&blend_src_alpha_);
        glGetIntegerv(GL_BLEND_DST_ALPHA,&blend_dst_alpha_);
        glGetBooleanv(GL_DEPTH_WRITEMASK,&depth_mask_);
        glGetBooleanv(GL_COLOR_WRITEMASK,color_mask_);
        glGetFloatv(GL_COLOR_CLEAR_VALUE,clear_color_);
        blend_=glIsEnabled(GL_BLEND);
        depth_test_=glIsEnabled(GL_DEPTH_TEST);
        cull_test_=glIsEnabled(GL_CULL_FACE);
        scissor_=glIsEnabled(GL_SCISSOR_TEST);
        stencil_=glIsEnabled(GL_STENCIL_TEST);
        framebuffer_srgb_=glIsEnabled(GL_FRAMEBUFFER_SRGB);
        dither_=glIsEnabled(GL_DITHER);
        polygon_offset_=glIsEnabled(GL_POLYGON_OFFSET_FILL);
        clip_distance_[0]=glIsEnabled(GL_CLIP_DISTANCE0);
        clip_distance_[1]=glIsEnabled(GL_CLIP_DISTANCE1);
        clip_distance_[2]=glIsEnabled(GL_CLIP_DISTANCE2);
    }
    offscreen_capture_gl_scope(offscreen_capture_gl_scope const &)=delete;
    offscreen_capture_gl_scope &
        operator=(offscreen_capture_gl_scope const &)=delete;
    ~offscreen_capture_gl_scope(){
        offscreen_capture_state_invalidator invalidate_on_return;
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,GLuint(draw_));
        glBindFramebuffer(GL_READ_FRAMEBUFFER,GLuint(read_));
        glViewport(viewport_[0],viewport_[1],viewport_[2],viewport_[3]);
        glUseProgram(GLuint(program_));
        glBindVertexArray(GLuint(vao_));
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D,GLuint(texture0_));
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D,GLuint(texture1_));
        glActiveTexture(GLenum(active_));
        glFrontFace(GLenum(front_));
        glCullFace(GLenum(cull_));
        glDepthFunc(GLenum(depth_func_));
        glBlendFuncSeparate(GLenum(blend_src_rgb_),GLenum(blend_dst_rgb_),
                            GLenum(blend_src_alpha_),GLenum(blend_dst_alpha_));
        glDepthMask(depth_mask_);
        glClearColor(clear_color_[0],clear_color_[1],
                     clear_color_[2],clear_color_[3]);
        glColorMask(color_mask_[0],color_mask_[1],
                    color_mask_[2],color_mask_[3]);
        auto restore=[](GLenum capability,GLboolean enabled) {
            if(enabled)glEnable(capability);else glDisable(capability);
        };
        restore(GL_BLEND,blend_);
        restore(GL_DEPTH_TEST,depth_test_);
        restore(GL_CULL_FACE,cull_test_);
        restore(GL_SCISSOR_TEST,scissor_);
        restore(GL_STENCIL_TEST,stencil_);
        restore(GL_FRAMEBUFFER_SRGB,framebuffer_srgb_);
        restore(GL_DITHER,dither_);
        restore(GL_POLYGON_OFFSET_FILL,polygon_offset_);
        restore(GL_CLIP_DISTANCE0,clip_distance_[0]);
        restore(GL_CLIP_DISTANCE1,clip_distance_[1]);
        restore(GL_CLIP_DISTANCE2,clip_distance_[2]);
    }
};
} // namespace jkgm
