#pragma once
// Opt-in hardware-depth hierarchy. No visibility consumer yet.
// Each view has its own history; the depth-copy scratch may be reused.
#include "modern_gl.hpp"
#include "presentation_gpu_profile.hpp"
#include "base/log.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <vector>

namespace jkgm::modern_gl {
inline constexpr char hiz_compute_source[]=R"glsl(#version 430 core
layout(local_size_x=8,local_size_y=8) in;
layout(binding=0) uniform sampler2D source_depth;
layout(r32f,binding=0) writeonly uniform image2D destination_depth;
uniform int source_level;
void main() {
    ivec2 p=ivec2(gl_GlobalInvocationID.xy);
    ivec2 dst=imageSize(destination_depth);
    if(any(greaterThanEqual(p,dst)))return;
    ivec2 src=textureSize(source_depth,source_level);
    ivec2 lo=p*src/dst;
    ivec2 hi=((p+1)*src+dst-1)/dst;
    float farthest=0.0;
    for(int y=lo.y;y<hi.y;++y)
        for(int x=lo.x;x<hi.x;++x) {
            float d=texelFetch(source_depth,ivec2(x,y),source_level).r;
            // Unknown samples cannot occlude; far clear value is 1.
            if(isnan(d) || isinf(d) || d<0.0 || d>1.0)d=1.0;
            farthest=max(farthest,d);
        }
    imageStore(destination_depth,p,vec4(farthest));
}
)glsl";

// Raw GL calls restore the exact previous state so the renderer's cached
// graphics bindings stay valid. The image binding is reserved only during
// this scope. Texture uploads must not inherit a pixel-unpack buffer.
class hiz_gl_scope {
    GLint program_=0,active_=0,texture_=0,sampler_=0,unpack_=0;
    GLint read_=0,draw_=0,renderbuffer_=0;
    GLint image_=0,level_=0,layered_=0,layer_=0,access_=0,format_=0;
    GLboolean scissor_=GL_FALSE;
public:
    hiz_gl_scope() {
        glGetIntegerv(GL_CURRENT_PROGRAM,&program_);
        glGetIntegerv(GL_ACTIVE_TEXTURE,&active_);
        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D,&texture_);
        glGetIntegerv(GL_SAMPLER_BINDING,&sampler_);
        glBindSampler(0,0);
        glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&unpack_);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read_);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&draw_);
        glGetIntegerv(GL_RENDERBUFFER_BINDING,&renderbuffer_);
        scissor_=glIsEnabled(GL_SCISSOR_TEST);
        glGetIntegeri_v(0x8F3A,0,&image_); // GL_IMAGE_BINDING_NAME
        if(image_) {
            glGetIntegeri_v(0x8F3B,0,&level_);
            glGetIntegeri_v(0x8F3C,0,&layered_);
            glGetIntegeri_v(0x8F3D,0,&layer_);
            glGetIntegeri_v(0x8F3E,0,&access_);
            glGetIntegeri_v(0x906E,0,&format_);
        }
    }
    void restore_framebuffers() const {
        glBindFramebuffer(GL_READ_FRAMEBUFFER,GLuint(read_));
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,GLuint(draw_));
        if(scissor_)glEnable(GL_SCISSOR_TEST);
        else glDisable(GL_SCISSOR_TEST);
    }
    ~hiz_gl_scope() {
        restore_framebuffers();
        glBindRenderbuffer(GL_RENDERBUFFER,GLuint(renderbuffer_));
        api.bind_image_texture(0,GLuint(image_),image_?level_:0,
            image_?GLboolean(layered_):GL_FALSE,image_?layer_:0,
            image_?GLenum(access_):GLenum(0x88B9), // GL_WRITE_ONLY
            image_?GLenum(format_):GL_R32F);
        glUseProgram(GLuint(program_));
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D,GLuint(texture_));
        glBindSampler(0,GLuint(sampler_));
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER,GLuint(unpack_));
        glActiveTexture(GLenum(active_));
    }
    hiz_gl_scope(hiz_gl_scope const&)=delete;
    hiz_gl_scope& operator=(hiz_gl_scope const&)=delete;
};
struct hiz_image {
    GLuint texture=0;
    int width=0,height=0,levels=0;
    uint64_t serial=0;
    bool valid=false;
    void release(bool current=true) {
        if(texture && current)glDeleteTextures(1,&texture);
        *this={};
    }
    bool ensure(int w,int h) {
        valid=false;
        if(texture && width==w && height==h)return true;
        release();
        levels=hiz_level_count(w,h);
        if(!levels)return false;
        glGenTextures(1,&texture);
        if(!texture)return false;
        glBindTexture(GL_TEXTURE_2D,texture);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST_MIPMAP_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,levels-1);
        int x=w,y=h;
        for(int i=0;i<levels;++i) {
            glTexImage2D(GL_TEXTURE_2D,i,GL_R32F,x,y,0,GL_RED,GL_FLOAT,nullptr);
            x=hiz_next_size(x);y=hiz_next_size(y);
        }
        if(glGetError()!=GL_NO_ERROR){release();return false;}
        width=w;height=h;return true;
    }
};
struct hiz_depth_copy {
    GLuint texture=0,fbo=0;
    int width=0,height=0;
    GLenum format=0;
    void release(bool current=true) {
        if(current) {
            if(texture)glDeleteTextures(1,&texture);
            if(fbo)glDeleteFramebuffers(1,&fbo);
        }
        *this={};
    }
    bool ensure(int w,int h,GLenum fmt) {
        if(texture && fbo && width==w && height==h && format==fmt)return true;
        release();
        glGenTextures(1,&texture);
        glGenFramebuffers(1,&fbo);
        if(!texture || !fbo){release();return false;}
        glBindTexture(GL_TEXTURE_2D,texture);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_COMPARE_MODE,GL_NONE);
        glTexImage2D(GL_TEXTURE_2D,0,fmt,w,h,0,GL_DEPTH_COMPONENT,
            fmt==GL_DEPTH_COMPONENT32F?GL_FLOAT:GL_UNSIGNED_INT,nullptr);
        glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,texture,0);
        glDrawBuffer(GL_NONE);glReadBuffer(GL_NONE);
        bool const ok=glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
        if(!ok || glGetError()!=GL_NO_ERROR){release();return false;}
        width=w;height=h;format=fmt;return true;
    }
};
class hiz_depth_pyramid {
    compute_program program_;
    GLint source_level_=-1;
    std::array<GLuint,3> limits_{};
    bool ready_=false;
    std::array<hiz_image,8> views_{};
    std::array<hiz_depth_copy,3> scratch_{};
    struct counters {
        uint64_t builds=0,failures=0,dispatches=0,cpu_us=0,gpu_ns=0,gpu_samples=0,gpu_skipped=0;
    };
    std::array<counters,3> stats_{};
    std::array<basic_presentation_gpu_profile<1>,8> timers_{};
    static constexpr size_t group(size_t view){return view<2?view:2U;}
    bool generate(GLuint source,hiz_image& target,int w,int h,int divisor=1) {
        if(divisor!=1 && divisor!=2 && divisor!=4)return false;
        // Reduce directly from the full-resolution depth copy into the
        // smaller base. The shader's overlapping footprints cover ALL
        // input texels, even for odd dimensions; never subsample depth.
        int x=(std::max)(1,w/divisor),y=(std::max)(1,h/divisor);
        if(!target.ensure(x,y))return false;
        glUseProgram(program_.id());
        for(int level=0;level<target.levels;++level) {
            glBindTexture(GL_TEXTURE_2D,level?target.texture:source);
            glUniform1i(source_level_,level?level-1:0);
            api.bind_image_texture(0,target.texture,level,GL_FALSE,0,0x88B9,GL_R32F);
            if(!dispatch_groups({GLuint((x+7)/8),GLuint((y+7)/8),1},limits_,
                shader_image_access_barrier_bit|texture_fetch_barrier_bit))return false;
            x=hiz_next_size(x);y=hiz_next_size(y);
        }
        return glGetError()==GL_NO_ERROR;
    }
    // The source is the real depth attachment, not the R16F linear-depth
    // G-buffer. Resolve only a single-sample, depth-only renderbuffer with
    // matching storage format. Never average multisample depth.
    static GLenum depth_format(GLuint source,int w,int h) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER,source);
        GLint type=0,name=0;
        glGetFramebufferAttachmentParameteriv(GL_READ_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,
            GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE,&type);
        if(type!=GL_RENDERBUFFER)return 0;
        glGetFramebufferAttachmentParameteriv(GL_READ_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,
            GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME,&name);
        glBindRenderbuffer(GL_RENDERBUFFER,GLuint(name));
        GLint samples=0,width=0,height=0,fmt=0,bits=0,stencil=0;
        glGetRenderbufferParameteriv(GL_RENDERBUFFER,GL_RENDERBUFFER_SAMPLES,&samples);
        glGetRenderbufferParameteriv(GL_RENDERBUFFER,GL_RENDERBUFFER_WIDTH,&width);
        glGetRenderbufferParameteriv(GL_RENDERBUFFER,GL_RENDERBUFFER_HEIGHT,&height);
        glGetRenderbufferParameteriv(GL_RENDERBUFFER,GL_RENDERBUFFER_INTERNAL_FORMAT,&fmt);
        glGetRenderbufferParameteriv(GL_RENDERBUFFER,GL_RENDERBUFFER_DEPTH_SIZE,&bits);
        glGetRenderbufferParameteriv(GL_RENDERBUFFER,GL_RENDERBUFFER_STENCIL_SIZE,&stencil);
        if(samples || stencil || width!=w || height!=h)return 0;
        if(fmt==GL_DEPTH_COMPONENT16 || fmt==GL_DEPTH_COMPONENT24 ||
           fmt==GL_DEPTH_COMPONENT32 || fmt==GL_DEPTH_COMPONENT32F)return GLenum(fmt);
        if(fmt!=GL_DEPTH_COMPONENT)return 0;
        GLint component=0;
        glGetFramebufferAttachmentParameteriv(GL_READ_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,
            GL_FRAMEBUFFER_ATTACHMENT_COMPONENT_TYPE,&component);
        if(component==GL_FLOAT && bits==32)return GL_DEPTH_COMPONENT32F;
        if(component!=GL_UNSIGNED_NORMALIZED)return 0;
        if(bits==16)return GL_DEPTH_COMPONENT16;
        if(bits==24)return GL_DEPTH_COMPONENT24;
        if(bits==32)return GL_DEPTH_COMPONENT32;
        return 0;
    }
    bool probe() {
        hiz_gl_scope scope;
        GLuint source=0;
        glGenTextures(1,&source);
        if(!source)return false;
        glBindTexture(GL_TEXTURE_2D,source);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);
        // Odd 5x3 dimensions, with a far/background sample at the last edge.
        std::vector<float> expected{.1f,.2f,.3f,.4f,.5f,
            .6f,.2f,.1f,.2f,.3f,.1f,.2f,.7f,.8f,1.f};
        glTexImage2D(GL_TEXTURE_2D,0,GL_R32F,5,3,0,GL_RED,GL_FLOAT,expected.data());
        bool ok=glGetError()==GL_NO_ERROR;
        // Verify all base-resolution choices against independent CPU
        // reductions. Restore the original source between the tests.
        for(int divisor:{1,2,4}) {
            if(!ok)break;
            hiz_image output;
            ok=generate(source,output,5,3,divisor);
            if(ok) {
                api.memory_barrier(0x00000100); // GL_TEXTURE_UPDATE_BARRIER_BIT (readback)
                glBindTexture(GL_TEXTURE_2D,output.texture);
                int w=5,h=3;
                auto reference=expected;
                for(int level=0;level<output.levels && ok;++level) {
                    int nw=level?hiz_next_size(w):(std::max)(1,w/divisor);
                    int nh=level?hiz_next_size(h):(std::max)(1,h/divisor);
                    std::vector<float> next(size_t(nw)*size_t(nh),0.f);
                    for(int y=0;y<nh;++y)for(int x=0;x<nw;++x) {
                        auto a=hiz_footprint(x,w,nw),b=hiz_footprint(y,h,nh);
                        for(int j=b[0];j<b[1];++j)for(int i=a[0];i<a[1];++i)
                            next[size_t(y)*nw+x]=(std::max)(next[size_t(y)*nw+x],
                                reference[size_t(j)*w+i]);
                    }
                    std::vector<float> actual(next.size());
                    glGetTexImage(GL_TEXTURE_2D,level,GL_RED,GL_FLOAT,actual.data());
                    if(glGetError()!=GL_NO_ERROR || actual!=next){ok=false;break;}
                    reference.swap(next);w=nw;h=nh;
                }
            }
            output.release();
        }
        glDeleteTextures(1,&source);
        return ok;
    }
public:
    static constexpr size_t main_view=0,planar_view=1,first_cube_view=2;
    bool initialize() {
        if(!api.caps.compute || !api.caps.image_load_store ||
           !glGetIntegeri_v || !glBindSampler || !glGetTexImage) {
            LOG_INFO("GL_HIZ unsupported: compute/image load-store unavailable");
            return false;
        }
        limits_=compute_group_limits();
        std::string error;
        if(!program_.build(hiz_compute_source,error)) {
            LOG_WARNING("GL_HIZ failed: ",error);return false;
        }
        source_level_=glGetUniformLocation(program_.id(),"source_level");
        // Startup is the ONLY synchronous readback. Every gameplay build
        // uses GPU commands and delayed timestamp queries only.
        GLint pack=0;
        glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&pack);
        if(source_level_<0 || pack || !probe()) {
            LOG_WARNING("GL_HIZ failed: odd-size reduction probe");return false;
        }
        ready_=true;
        LOG_INFO("GL_HIZ passed: 5x3 source; divisors 1/2/4; all levels verified; max depth");
        return true;
    }
    bool ready() const {return ready_;}
    hiz_image const& view(size_t i) const {return views_[i];}
    void invalidate() {for(auto& v:views_)v.valid=false;}
    void release(bool current=true) {
        ready_=false;
        for(auto& v:views_)v.release(current);
        for(auto& s:scratch_)s.release(current);
        if(current)for(auto& t:timers_)t.release();
        program_.release(current);
    }
    bool build(size_t view_index,GLuint source,int w,int h,uint64_t serial,bool profile,
               int divisor=1) {
        if(!ready_ || view_index>=views_.size())return false;
        auto& target=views_[view_index];
        target.valid=false;
        auto& stats=stats_[group(view_index)];
        if(!source || w<1 || h<1) {++stats.failures;return false;}
        auto const started=std::chrono::steady_clock::now();
        auto& timer=timers_[view_index];
        basic_presentation_gpu_profile<1>::completed_sample sample{};
        bool const timing=profile && timer.begin(sample);
        if(sample.ready){stats.gpu_ns+=sample.nanoseconds[0];++stats.gpu_samples;}
        if(sample.skipped)++stats.gpu_skipped;
        if(timing)timer.timestamp(0,true);
        bool ok=false;
        {
            hiz_gl_scope scope;
            instance_stream::clear_errors();
            GLenum const fmt=depth_format(source,w,h);
            auto& scratch=scratch_[group(view_index)];
            if(fmt && scratch.ensure(w,h,fmt)) {
                glBindFramebuffer(GL_READ_FRAMEBUFFER,source);
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER,scratch.fbo);
                glDisable(GL_SCISSOR_TEST);
                glBlitFramebuffer(0,0,w,h,0,0,w,h,GL_DEPTH_BUFFER_BIT,GL_NEAREST);
                scope.restore_framebuffers();
                if(glGetError()==GL_NO_ERROR)
                    ok=generate(scratch.texture,target,w,h,divisor);
            }
        }
        if(timing){timer.timestamp(0,false);timer.end();}
        if(ok) {
            target.valid=true;target.serial=serial;++stats.builds;
            stats.dispatches+=target.levels;
        } else ++stats.failures;
        stats.cpu_us+=uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now()-started).count());
        if(!ok && stats.failures==1)
            LOG_WARNING("GL_HIZ depth copy/build unavailable: view=",view_index,
                " size=",w,"x",h,"; visibility unchanged");
        return ok;
    }
    void log_profile() const {
        static constexpr char const* names[]={"main","planar","shared_face"};
        for(size_t i=0;i<stats_.size();++i) {
            auto const& s=stats_[i];
            if(!s.builds && !s.failures)continue;
            auto const& v=views_[i==2?first_cube_view:i];
            LOG_INFO("PERF hiz_depth view=",names[i]," builds=",s.builds,
                " failures=",s.failures," dispatches=",s.dispatches,
                " size=",v.width,"x",v.height," levels=",v.levels,
                " cpu_us_per_attempt=",s.cpu_us/(s.builds+s.failures),
                " gpu_us_per_sample=",s.gpu_samples?s.gpu_ns/s.gpu_samples/1000U:0U,
                " gpu_samples=",s.gpu_samples," ring_busy_skips=",s.gpu_skipped,
                " NOTE=cumulative;shared_is_per_face;includes_depth_copy;no_culling");
        }
    }
};
} // namespace jkgm::modern_gl
