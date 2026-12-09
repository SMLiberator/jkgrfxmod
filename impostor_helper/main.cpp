#include "glad.h"
#include <GLFW/glfw3.h>
#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"
#include "backends/imgui_impl_glfw.h"
#include "backends/imgui_impl_opengl3.h"
#include "model.hpp"
#include "atlas_layout.hpp"
#include "impostor_preview.hpp"
#include "helper_config.hpp"
#include "billboard_bounds.hpp"
#include "editor_slider.hpp"
#include "native_mat.hpp"
#include <windows.h>
#include <commdlg.h>
#include <filesystem>
#include <fstream>
#include <map>
#include <cstddef>
#include <utility>
namespace fs=std::filesystem;
using namespace impostor_helper;
namespace {
std::string chooseFile(const wchar_t *filter,bool save=false){
    wchar_t path[32768]={};OPENFILENAMEW d{};d.lStructSize=sizeof(d);
    d.lpstrFilter=filter;d.lpstrFile=path;d.nMaxFile=DWORD(sizeof(path)/sizeof(path[0]));
    d.Flags=OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|(save?OFN_OVERWRITEPROMPT:OFN_FILEMUSTEXIST);
    if(save)d.lpstrDefExt=L"json";
    return (save?GetSaveFileNameW(&d):GetOpenFileNameW(&d))?fs::path(path).u8string():std::string{};
}
// Keep the same right-click reset and double-click numeric entry convention
// as the material editor. Defaults come from the actual settings structs.
template<class T>
bool resetLast(T &value,T fallback){
    bool const reset=ImGui::IsItemClicked(ImGuiMouseButton_Right);
    if(ImGui::IsItemHovered())ImGui::SetTooltip("Right-click to reset to default.");
    if(!reset||value==fallback)return false;
    value=fallback;return true;
}
void fieldLabel(char const *label){
    ImGui::TextUnformatted(label);
    ImGui::SetNextItemWidth(-1);
}
bool floatField(char const *label,float &value,float low,float high,float fallback,
                char const *format="%.2f",ImGuiSliderFlags flags=0,bool drag=false){
    ImGui::PushID(label);fieldLabel(label);
    bool changed=drag?ImGui::DragFloat("##value",&value,1.0f,low,high,format,flags|ImGuiSliderFlags_AlwaysClamp):
        editor_slider::sliderFloat("##value",&value,low,high,format,flags|ImGuiSliderFlags_AlwaysClamp);
    changed|=resetLast(value,fallback);ImGui::PopID();return changed;
}
bool intField(char const *label,int &value,int low,int high,int fallback,bool drag=false){
    ImGui::PushID(label);fieldLabel(label);
    bool changed=drag?ImGui::DragInt("##value",&value,4.0f,low,high,"%d",ImGuiSliderFlags_AlwaysClamp):
        ImGui::SliderInt("##value",&value,low,high,"%d",ImGuiSliderFlags_AlwaysClamp);
    changed|=resetLast(value,fallback);ImGui::PopID();return changed;
}
bool checkField(char const *label,bool &value,bool fallback){
    bool changed=ImGui::Checkbox(label,&value);
    changed|=resetLast(value,fallback);return changed;
}
bool comboField(char const *label,int &index,char const *const *items,int count,int fallback){
    ImGui::PushID(label);fieldLabel(label);
    bool changed=false;
    bool const open=ImGui::BeginCombo("##value",items[index]);
    // Query the combo itself before the popup changes the last item.
    bool const reset=ImGui::IsItemClicked(ImGuiMouseButton_Right);
    bool const hovered=ImGui::IsItemHovered();
    if(open){
        for(int k=0;k<count;++k){
            if(ImGui::Selectable(items[k],index==k)){index=k;changed=true;}
            if(index==k)ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    if(reset&&index!=fallback){index=fallback;changed=true;}
    if(hovered)ImGui::SetTooltip("Right-click to reset to %s.",items[fallback]);
    ImGui::PopID();return changed;
}
GLuint compile(GLenum type,const char *src){
    GLuint s=glCreateShader(type);glShaderSource(s,1,&src,nullptr);glCompileShader(s);
    GLint ok=0;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);
    if(!ok){char log[2048]={};glGetShaderInfoLog(s,sizeof(log),nullptr,log);glDeleteShader(s);throw std::runtime_error(log);}
    return s;
}
struct Draw {GLint first=0;GLsizei count=0;int material=-1;};
class Preview {
    GLuint program=0,vao=0,vbo=0,fbo=0,color=0,depth=0;
    int width=0,height=0;
    GLuint atlasFbo=0,atlasColor=0,atlasDepth=0;
    GLuint colorArray=0,depthArray=0,billboardProgram=0;
    int atlasSide=0,atlasPages=0;
    bool resident=false,depthInspector=false;
    Vec3 normalizedLo{},normalizedHi{};
    std::vector<Vec3> normalizedVertices;
    float boundsRatio=1.0f;bool boundsApplied=false;
    jkgm::impostor_view_blend displayedBlend{};
    bool displayedValid=false;
    GLuint timerQueries[4]{};bool timerPending[4]{};unsigned timerCursor=0;
    double gpuMs=-1.0;
    std::vector<Draw> draws;
    struct Mat {GLuint texture=0;int w=1,h=1;};
    std::vector<Mat> mats;
    Vec3 center{};float scale=1;
    void clearMaterials(){for(auto &m:mats)if(m.texture)glDeleteTextures(1,&m.texture);mats.clear();}
    void scalar(const char *n,float v){glUniform1f(glGetUniformLocation(program,n),v);}
    void vector(const char *n,Vec3 v){glUniform3fv(glGetUniformLocation(program,n),1,v.data());}
public:
    Preview(){
        const char *vs=R"(#version 330 core
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=2) in vec2 uv;
uniform vec3 center,eye,right,up,back;
uniform float model_scale,focal,aspect,ortho,distance,depth_span;
out vec3 N;out vec2 UV;
out float capture_h;
void main(){
    vec3 p=(position-center)*model_scale-eye;
    float z=-dot(p,back);
    float x=dot(p,right)*focal/aspect,y=dot(p,up)*focal;
    if(ortho>0.5)gl_Position=vec4(x/distance,y/distance,z/100.0,1.0);
    else gl_Position=vec4(x,y,1.0004*z-0.020004,z);
    N=normal;UV=uv;capture_h=dot((position-center)*model_scale,back)/max(depth_span,0.000001);
})";
        const char *frag=R"(#version 330 core
in vec3 N;in vec2 UV;in float capture_h;
uniform sampler2D albedo;
uniform float fade;
float threshold(){
    ivec2 p=ivec2(gl_FragCoord.xy)&ivec2(3);
    int lo=(((p.x^p.y)&1)<<1)|(p.y&1);
    int hi=((((p.x>>1)^(p.y>>1))&1)<<1)|((p.y>>1)&1);
    return (float(4*lo+hi)+0.5)/16.0;
}
uniform float textured;
uniform vec2 tex_size;
uniform vec3 tint;
layout(location=0) out vec4 color;
layout(location=1) out float capture_depth;
void main(){
    if(threshold()<fade)discard;
    vec4 a=textured>0.5?texture(albedo,UV/tex_size):vec4(tint,1.0);
    if(a.a<0.5)discard;
    float light=0.45+0.55*abs(dot(normalize(N),normalize(vec3(-0.3,-0.5,1.0))));
    color=vec4(a.rgb*light,1.0);
    capture_depth=clamp(0.5-capture_h,0.0,1.0)*(254.0/255.0);
})";
        GLuint a=compile(GL_VERTEX_SHADER,vs),b=compile(GL_FRAGMENT_SHADER,frag);
        program=glCreateProgram();glAttachShader(program,a);glAttachShader(program,b);glLinkProgram(program);glDeleteShader(a);glDeleteShader(b);
        GLint ok=0;glGetProgramiv(program,GL_LINK_STATUS,&ok);
        if(!ok){char log[2048]={};glGetProgramInfoLog(program,sizeof(log),nullptr,log);throw std::runtime_error(log);}
        glGenVertexArrays(1,&vao);glGenBuffers(1,&vbo);
        glBindVertexArray(vao);glBindBuffer(GL_ARRAY_BUFFER,vbo);
        glEnableVertexAttribArray(0);glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,sizeof(Vertex),(void*)offsetof(Vertex,position));
        glEnableVertexAttribArray(1);glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,sizeof(Vertex),(void*)offsetof(Vertex,normal));
        glEnableVertexAttribArray(2);glVertexAttribPointer(2,2,GL_FLOAT,GL_FALSE,sizeof(Vertex),(void*)offsetof(Vertex,uv));
        glBindVertexArray(0);
        glGenQueries(4,timerQueries);
        glGenFramebuffers(1,&fbo);glGenTextures(1,&color);glGenRenderbuffers(1,&depth);
        glGenFramebuffers(1,&atlasFbo);glGenTextures(1,&atlasColor);glGenRenderbuffers(1,&atlasDepth);
        a=compile(GL_VERTEX_SHADER,billboardVS);b=compile(GL_FRAGMENT_SHADER,billboardFS);
        billboardProgram=glCreateProgram();glAttachShader(billboardProgram,a);glAttachShader(billboardProgram,b);
        glLinkProgram(billboardProgram);glDeleteShader(a);glDeleteShader(b);glGetProgramiv(billboardProgram,GL_LINK_STATUS,&ok);
        if(!ok){char log[4096]={};glGetProgramInfoLog(billboardProgram,sizeof(log),nullptr,log);throw std::runtime_error(log);}
    }
    ~Preview(){glDeleteQueries(4,timerQueries);releaseAtlas();glDeleteProgram(billboardProgram);glDeleteFramebuffers(1,&atlasFbo);glDeleteTextures(1,&atlasColor);glDeleteRenderbuffers(1,&atlasDepth);clearMaterials();glDeleteRenderbuffers(1,&depth);glDeleteTextures(1,&color);glDeleteFramebuffers(1,&fbo);glDeleteBuffers(1,&vbo);glDeleteVertexArrays(1,&vao);glDeleteProgram(program);}
    void releaseAtlas(){
        resident=false;displayedValid=false;
        if(colorArray)glDeleteTextures(1,&colorArray);
        if(depthArray)glDeleteTextures(1,&depthArray);
        colorArray=depthArray=0;atlasPages=0;
    }
    bool atlasReady() const{return resident;}
    double gpuTime()const{return gpuMs;}
    float billboardAreaRatio()const{return boundsRatio;}
    bool tightBoundsApplied()const{return boundsApplied;}
    bool hasBlend() const{return displayedValid;}
    jkgm::impostor_view_blend const &blend()const{return displayedBlend;}
    void model(Model const &m){
        releaseAtlas();
        center=mul(add(m.lo,m.hi),0.5f);
        float radius=std::sqrt(dot(sub(m.hi,m.lo),sub(m.hi,m.lo)))*0.5f;
        scale=1.0f/std::max(radius,0.000001f);
        normalizedLo=mul(sub(m.lo,center),scale);normalizedHi=mul(sub(m.hi,center),scale);
        normalizedVertices.clear();
        for(auto const &t:m.triangles)for(auto const &v:t.vertices)
            normalizedVertices.push_back(mul(sub(v.position,center),scale));
        std::sort(normalizedVertices.begin(),normalizedVertices.end());
        normalizedVertices.erase(std::unique(normalizedVertices.begin(),normalizedVertices.end()),normalizedVertices.end());
        std::map<int,std::vector<Vertex>> groups;
        for(auto const &t:m.triangles){auto &v=groups[t.geometry==4?t.material:-1];v.insert(v.end(),t.vertices.begin(),t.vertices.end());}
        std::vector<Vertex> data;draws.clear();
        for(auto const &g:groups){draws.push_back({GLint(data.size()),GLsizei(g.second.size()),g.first});data.insert(data.end(),g.second.begin(),g.second.end());}
        glBindBuffer(GL_ARRAY_BUFFER,vbo);glBufferData(GL_ARRAY_BUFFER,GLsizeiptr(data.size()*sizeof(Vertex)),data.data(),GL_STATIC_DRAW);
    }
    size_t materials(Model const &m,NativeMatSource const &source){
        clearMaterials();mats.resize(m.materials.size());size_t loaded=0;
        for(size_t i=0;i<m.materials.size();++i){
            NativeMatImage image;std::string error;
            if(!source.load(m.materials[i],0,image,error)||image.width<=0||image.height<=0||image.rgba.empty())continue;
            auto &mat=mats[i];mat.w=image.width;mat.h=image.height;glGenTextures(1,&mat.texture);glBindTexture(GL_TEXTURE_2D,mat.texture);
            // Native MAT rows and texel V both run from top to bottom.
            glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,mat.w,mat.h,0,GL_RGBA,GL_UNSIGNED_BYTE,image.rgba.data());
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);++loaded;
        }return loaded;
    }
    GLuint draw(int w,int h,Camera const &cam,bool wire,bool textures,AtlasLayout const &layout,Reconstruction const &recon,int lockedView,bool pixelPreview,int targetPixels){
        w=std::clamp(w,1,4096);h=std::clamp(h,1,4096);
        // Downsample the actual viewport to simulate a small projected AABB.
        if(pixelPreview&&!draws.empty()){
            auto eye=add(cam.target,mul(cam.back(),cam.distance));
            auto right=cam.right(),up=cam.up(),forward=mul(cam.back(),-1);
            float focal=1.0f/std::tan(cam.fov*0.00872664626f);
            float minX=1e20f,minY=1e20f,maxX=-1e20f,maxY=-1e20f;bool safe=true;
            for(int k=0;k<8;++k){
                Vec3 p{(k&1)?normalizedHi[0]:normalizedLo[0],(k&2)?normalizedHi[1]:normalizedLo[1],(k&4)?normalizedHi[2]:normalizedLo[2]};
                p=sub(p,eye);float d=cam.orthographic?cam.distance:dot(p,forward);
                if(d<=.01f){safe=false;break;}
                float x=dot(p,right)*focal*h/(2*d),y=dot(p,up)*focal*h/(2*d);
                minX=std::min(minX,x);maxX=std::max(maxX,x);minY=std::min(minY,y);maxY=std::max(maxY,y);
            }
            if(safe){
                float diameter=std::max(maxX-minX,maxY-minY);
                if(diameter>0.0f){
                    float factor=std::min(1.0f,float(targetPixels)/diameter);
                    w=std::max(1,int(std::round(w*factor)));h=std::max(1,int(std::round(h*factor)));
                }
            }
        }
        unsigned slot=timerCursor++%4U;
        if(timerPending[slot]){
            GLint ready=0;glGetQueryObjectiv(timerQueries[slot],GL_QUERY_RESULT_AVAILABLE,&ready);
            if(ready){GLuint64 ns=0;glGetQueryObjectui64v(timerQueries[slot],GL_QUERY_RESULT,&ns);gpuMs=double(ns)*1e-6;timerPending[slot]=false;}
        }
        glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        if(w!=width||h!=height){
            width=w;height=h;glBindTexture(GL_TEXTURE_2D,color);
            glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,color,0);
            glBindRenderbuffer(GL_RENDERBUFFER,depth);glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT24,w,h);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,depth);
            if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE){glBindFramebuffer(GL_FRAMEBUFFER,0);throw std::runtime_error("Preview framebuffer incomplete");}
        }
        glBindTexture(GL_TEXTURE_2D,color);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,pixelPreview?GL_NEAREST:GL_LINEAR);
        bool const timing=!timerPending[slot]&&timerQueries[slot]!=0;
        if(timing)glBeginQuery(GL_TIME_ELAPSED,timerQueries[slot]);
        glViewport(0,0,w,h);glEnable(GL_DEPTH_TEST);glDepthMask(GL_TRUE);glDepthFunc(GL_LESS);glDisable(GL_BLEND);glDisable(GL_CULL_FACE);
        glClearColor(.12f,.14f,.17f,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        displayedValid=false;boundsRatio=1.0f;boundsApplied=false;
        float focal=1.0f/std::tan(cam.fov*0.00872664626f),aspect=float(w)/h;
        auto eye=add(cam.target,mul(cam.back(),cam.distance));
        jkgm::impostor_billboard b{};
        if(resident && layout.pages==atlasPages && recon.fade>0.0f){
            auto right=cam.right(),up=cam.up(),forward=mul(cam.back(),-1);
            auto buildMatrix=[&](Vec3 e){
                jkgm::gpu_3do_matrix34 mv{};
                for(int k=0;k<3;++k){mv[3*k]=right[k];mv[3*k+1]=forward[k];mv[3*k+2]=up[k];}
                mv[9]=-dot(right,e);mv[10]=-dot(forward,e);mv[11]=-dot(up,e);return mv;
            };
            auto mv=buildMatrix(eye);
            // For parallel projection the view direction is independent of
            // panning; build the same billboard at a virtual distant eye.
            auto selectMV=cam.orthographic?buildMatrix(mul(cam.back(),10000.0f)):mv;
            b=jkgm::make_impostor_billboard(selectMV,normalizedLo,normalizedHi,
                unsigned(layout.axis),unsigned(layout.side),recon.interpolate,nullptr,
                recon.parallax,layout.upper,recon.weighting,false,
                recon.perspective&&!cam.orthographic,recon.cutoff,
                recon.alignmentMin,recon.alignmentFade,recon.denomMin,lockedView,recon.foldAware);
            if(b.valid){
                if(cam.orthographic)b.center={mv[9],mv[10],mv[11]};
                float const originalArea=billboardArea(b.uv_bounds);
                if(recon.boundsMode!=0){
                    float const pad=recon.boundsPadding/float(layout.side);
                    if(recon.boundsMode==1)
                        boundsApplied=projectedBillboardBounds(b,mv,boxCorners(normalizedLo,normalizedHi),cam.orthographic,pad);
                    else
                        boundsApplied=projectedBillboardBounds(b,mv,normalizedVertices,cam.orthographic,pad);
                    if(boundsApplied&&originalArea>0.0f)boundsRatio=billboardArea(b.uv_bounds)/originalArea;
                }
                if(cam.orthographic){
                    float half=0;for(int k=0;k<3;++k)half+=0.5f*(normalizedHi[k]-normalizedLo[k])*std::abs(forward[k]);
                    b.center[1]+=recon.bias*half;
                }else jkgm::impostor_bias_raster_depth(b,mv,normalizedLo,normalizedHi,recon.bias);
                displayedBlend=b.blend;displayedValid=true;
            }
        }
        float fade=displayedValid?recon.fade:0.0f;
        if(fade<1.0f)renderGeometry(eye,cam.right(),cam.up(),cam.back(),
            focal,aspect,cam.orthographic,cam.distance,wire,textures,fade,1.0f);
        if(displayedValid)renderBillboard(b,layout,recon,focal,aspect,cam);
        if(timing){glEndQuery(GL_TIME_ELAPSED);timerPending[slot]=true;}
        glBindFramebuffer(GL_FRAMEBUFFER,0);
        return color;
    }
    // Bake every packed page into matching color and depth texture arrays.
    // Integer translated viewport preserves the uncropped pixel grid.
    void bakeAtlas(AtlasLayout const &layout,bool textures){
        releaseAtlas();
        if(layout.pages<=0)return;
        int s=layout.pageSide;
        GLint limit=0,layers=0;glGetIntegerv(GL_MAX_TEXTURE_SIZE,&limit);glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS,&layers);
        if(s>limit||layout.pages>layers||layout.allocatedPixels*5>384ull*1024*1024)
            throw std::runtime_error("Atlas exceeds GPU dimensions or 384 MiB helper budget");
        while(glGetError()!=GL_NO_ERROR){}
        auto allocate=[&](GLuint &tex,GLint format,GLenum external,GLint filter){
            glGenTextures(1,&tex);glBindTexture(GL_TEXTURE_2D_ARRAY,tex);
            glTexImage3D(GL_TEXTURE_2D_ARRAY,0,format,s,s,layout.pages,0,external,GL_UNSIGNED_BYTE,nullptr);
            glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MIN_FILTER,filter);
            glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MAG_FILTER,filter);
            glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        };
        glActiveTexture(GL_TEXTURE0);
        allocate(colorArray,GL_RGBA8,GL_RGBA,GL_LINEAR);allocate(depthArray,GL_R8,GL_RED,GL_NEAREST);
        if(glGetError()!=GL_NO_ERROR){releaseAtlas();throw std::runtime_error("Atlas allocation failed");}
        glBindFramebuffer(GL_FRAMEBUFFER,atlasFbo);
        glBindRenderbuffer(GL_RENDERBUFFER,atlasDepth);glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT24,s,s);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,atlasDepth);
        const GLenum buffers[]={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1};
        glDrawBuffers(2,buffers);
        glDisable(GL_SCISSOR_TEST);glEnable(GL_DEPTH_TEST);glDepthMask(GL_TRUE);glDepthFunc(GL_LESS);
        glDisable(GL_BLEND);glDisable(GL_CULL_FACE);
        constexpr float distance=3.0f;
        float const span=layout.span*scale,focal=2.0f*distance/span;
        const GLfloat clearColor[]={0,0,0,0},clearDepth[]={1,1,1,1};
        for(int p=0;p<layout.pages;++p){
            glFramebufferTextureLayer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,colorArray,0,p);
            glFramebufferTextureLayer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT1,depthArray,0,p);
            if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE){
                glDisable(GL_SCISSOR_TEST);glBindFramebuffer(GL_FRAMEBUFFER,0);releaseAtlas();
                throw std::runtime_error("Atlas framebuffer incomplete");
            }
            glDisable(GL_SCISSOR_TEST);glViewport(0,0,s,s);
            glClearBufferfv(GL_COLOR,0,clearColor);glClearBufferfv(GL_COLOR,1,clearDepth);glClear(GL_DEPTH_BUFFER_BIT);
            glEnable(GL_SCISSOR_TEST);
            for(auto const &v:layout.views)if(v.page==p){
                glViewport(v.packed.x-v.crop.x,v.packed.y-v.crop.y,layout.side,layout.side);
                glScissor(v.packed.x,v.packed.y,v.packed.w,v.packed.h);
                renderGeometry(mul(v.direction,distance),v.right,v.up,v.direction,
                    focal,1.0f,true,distance,false,textures,0.0f,span);
            }
        }
        glDisable(GL_SCISSOR_TEST);glBindFramebuffer(GL_FRAMEBUFFER,0);
        if(glGetError()!=GL_NO_ERROR){releaseAtlas();throw std::runtime_error("Atlas rendering failed");}
        atlasPages=layout.pages;resident=true;atlasSide=0;
    }
    GLuint drawAtlasPage(AtlasLayout const &layout,int page,bool showDepth){
        if(!resident||page<0||page>=atlasPages)return 0;
        int s=layout.pageSide;
        glBindFramebuffer(GL_FRAMEBUFFER,atlasFbo);
        glFramebufferTextureLayer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,colorArray,0,page);
        glFramebufferTextureLayer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT1,depthArray,0,page);
        glReadBuffer(showDepth?GL_COLOR_ATTACHMENT1:GL_COLOR_ATTACHMENT0);
        glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,atlasColor);
        if(s!=atlasSide||showDepth!=depthInspector){
            glTexImage2D(GL_TEXTURE_2D,0,showDepth?GL_R8:GL_RGBA8,s,s,0,showDepth?GL_RED:GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_R,GL_RED);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_G,showDepth?GL_RED:GL_GREEN);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_B,showDepth?GL_RED:GL_BLUE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_A,showDepth?GL_ONE:GL_ALPHA);
            atlasSide=s;depthInspector=showDepth;
        }
        glCopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,0,0,s,s);
        glBindFramebuffer(GL_FRAMEBUFFER,0);
        return atlasColor;
    }
private:
    void renderBillboard(jkgm::impostor_billboard const &b,AtlasLayout const &layout,
                         Reconstruction const &r,float focal,float aspect,Camera const &cam){
        glUseProgram(billboardProgram);glBindVertexArray(vao);
        auto loc=[&](char const *n){return glGetUniformLocation(billboardProgram,n);};
        auto f=[&](char const *n,float v){glUniform1f(loc(n),v);};
        auto i=[&](char const *n,int v){glUniform1i(loc(n),v);};
        glUniform3fv(loc("center"),1,b.center.data());glUniform3fv(loc("right"),1,b.right.data());glUniform3fv(loc("up"),1,b.up.data());
        glUniform4fv(loc("bounds"),1,b.uv_bounds.data());f("focal",focal);f("aspect",aspect);f("orthographic",cam.orthographic?1.0f:0.0f);f("distance",cam.distance);
        f("fade",r.fade);f("alpha_threshold",r.alpha);f("side",float(layout.side));f("page_side",float(layout.pageSide));
        f("eye_ratio",b.depth_ray[0][3]);i("parallax",r.parallax);i("perspective",r.parallax&&r.perspective&&!cam.orthographic);
        i("weighting",r.weighting&&r.interpolate);i("validate",r.validate);i("refine",r.refine);
        i("recover",r.recover);i("hole_mode",r.holeMode);i("debug_mode",r.debugMode);i("iterations",r.iterations);
        f("tolerance_texels",r.tolerance);f("denom_min",r.denomMin);
        f("conflict_start",r.conflictStart);f("conflict_end",r.conflictEnd);
        f("coverage_threshold",r.coverageThreshold);f("recovery_min",r.recoveryMin);
        f("hole_min",r.holeMin);f("hole_support",r.holeSupport);f("hole_radius",r.holeRadius);
        glUniform3fv(loc("weights"),1,b.blend.weights.data());
        std::array<std::array<float,4>,3> maps=b.uv_transforms,crops{};
        std::array<std::array<float,3>,3> placements{},rays{};
        std::array<std::array<float,2>,3> shifts{};
        for(int k=0;k<3;++k){
            auto const &v=layout.views[b.blend.layers[k]];
            crops[k]={float(v.crop.x),float(v.crop.y),float(v.crop.w),float(v.crop.h)};
            placements[k]={float(v.packed.x),float(v.packed.y),float(v.page)};
            rays[k]={b.depth_ray[k][0],b.depth_ray[k][1],b.depth_ray[k][2]};
            shifts[k]=k==2?std::array<float,2>{b.depth_shift2[0],b.depth_shift2[1]}:
                std::array<float,2>{b.depth_shift01[2*k],b.depth_shift01[2*k+1]};
        }
        glUniform4fv(loc("maps[0]"),3,maps[0].data());glUniform4fv(loc("crops[0]"),3,crops[0].data());
        glUniform3fv(loc("placements[0]"),3,placements[0].data());glUniform3fv(loc("rays[0]"),3,rays[0].data());
        glUniform2fv(loc("shifts[0]"),3,shifts[0].data());
        glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D_ARRAY,colorArray);i("atlas_color",0);
        glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_2D_ARRAY,depthArray);i("atlas_depth",1);
        GLint filter=r.depthFiltered?GL_LINEAR:GL_NEAREST;
        glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MIN_FILTER,filter);glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MAG_FILTER,filter);
        glDisable(GL_CULL_FACE);glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);glDrawArrays(GL_TRIANGLE_STRIP,0,4);
        glActiveTexture(GL_TEXTURE0);glBindVertexArray(0);
    }
    void renderGeometry(Vec3 eye,Vec3 right,Vec3 up,Vec3 back,float focal,
                        float aspect,bool ortho,float distance,bool wire,bool textures,float fade,float depthSpan){
        glUseProgram(program);glBindVertexArray(vao);
        vector("center",center);scalar("model_scale",scale);vector("eye",eye);
        vector("right",right);vector("up",up);vector("back",back);
        scalar("focal",focal);scalar("aspect",aspect);scalar("ortho",ortho?1.0f:0.0f);scalar("distance",distance);scalar("fade",fade);scalar("depth_span",depthSpan);
        glActiveTexture(GL_TEXTURE0);glUniform1i(glGetUniformLocation(program,"albedo"),0);
        glPolygonMode(GL_FRONT_AND_BACK,wire?GL_LINE:GL_FILL);
        for(auto const &d:draws){
            Mat mat{};if(textures&&d.material>=0&&d.material<int(mats.size()))mat=mats[d.material];
            glBindTexture(GL_TEXTURE_2D,mat.texture);scalar("textured",mat.texture?1.0f:0.0f);
            glUniform2f(glGetUniformLocation(program,"tex_size"),float(mat.w),float(mat.h));
            unsigned hash=unsigned(d.material+2)*2654435761u;
            vector("tint",{.45f+.35f*float(hash&255)/255,.45f+.35f*float((hash>>8)&255)/255,.45f+.35f*float((hash>>16)&255)/255});
            glDrawArrays(GL_TRIANGLES,d.first,d.count);
        }
        glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);glBindVertexArray(0);
    }
};
int run(){
    if(!glfwInit())return 1;
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR,3);glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR,3);glfwWindowHint(GLFW_OPENGL_PROFILE,GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow *window=glfwCreateWindow(1350,800,"JKGM Impostor Helper",nullptr,nullptr);
    if(!window){glfwTerminate();return 2;}glfwMakeContextCurrent(window);glfwSwapInterval(1);
    if(!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress)){glfwDestroyWindow(window);glfwTerminate();return 3;}
    IMGUI_CHECKVERSION();ImGui::CreateContext();ImGui::GetIO().IniFilename=nullptr;
    ImGui::StyleColorsDark();ImGui_ImplGlfw_InitForOpenGL(window,true);ImGui_ImplOpenGL3_Init("#version 330 core");
    int status=0;
    try{
        Preview preview;Model model;Camera cam;NativeMatSource source;
        std::string filename,root,palette,error;bool wire=false,textures=true;size_t loaded=0;
        AtlasOptions options;AtlasLayout atlas;Reconstruction recon;
        const AtlasOptions defaults{};const Reconstruction reconDefaults{};const Camera cameraDefaults{};
        bool atlasTab=false,atlasDirty=true,layoutDirty=true,residentDirty=false,showDepth=false;
        int page=0,selected=-1,lockedView=-1,targetPixels=64;bool pixelPreview=false;GLuint atlasTexture=0;
        bool pendingConfig=false;
        std::string configStatus;
        auto rebuild=[&](){auto next=makeLayout(model,options);preview.bakeAtlas(next,textures);atlas=std::move(next);
            page=0;selected=-1;lockedView=-1;layoutDirty=false;atlasDirty=true;residentDirty=false;recon.fade=1.0f;};
        auto reload=[&](){
            try{std::vector<std::string> roots;if(!root.empty())roots.push_back(root);
                if(!filename.empty()){auto dir=fs::u8path(filename).parent_path();roots.push_back(dir.u8string());}
                source.setRoots(roots);source.setPalette(palette);loaded=preview.materials(model,source);atlasDirty=true;residentDirty=atlas.pages>0;error.clear();
            }catch(std::exception const &e){error=e.what();}
        };
        auto snapshot=[&](){
            HelperConfig c;c.atlas=options;c.reconstruction=recon;c.camera=cam;
            c.lockedView=lockedView;c.targetPixels=targetPixels;c.pixelPreview=pixelPreview;
            c.wire=wire;c.textures=textures;return c;
        };
        auto applyConfig=[&](HelperConfig const &c){
            options=c.atlas;recon=c.reconstruction;cam=c.camera;
            lockedView=c.lockedView;targetPixels=c.targetPixels;pixelPreview=c.pixelPreview;
            wire=c.wire;textures=c.textures;
            page=0;selected=-1;atlasDirty=true;layoutDirty=true;residentDirty=false;
            // Rebuild for the currently loaded model, preserving the imported
            // crossfade and lock (normal interactive baking resets these).
            if(!model.triangles.empty()){
                auto next=makeLayout(model,options);preview.bakeAtlas(next,textures);
                atlas=std::move(next);layoutDirty=false;pendingConfig=false;
                atlasTab=false;
            }else pendingConfig=true;
        };
        auto loadConfig=[&](){
            auto p=chooseFile(L"JSON configuration (*.json)\0*.json\0All files\0*.*\0");
            if(p.empty())return;
            try{
                std::ifstream in(fs::u8path(p),std::ios::binary);
                if(!in)throw std::runtime_error("Cannot open configuration");
                auto j=ConfigJson::parse(in);
                // Native game files are partial patches; full Helper presets
                // start from defaults so newly added options have sane values.
                auto base=j.is_object()&&j.contains("impostor_helper")?HelperConfig{}:snapshot();
                auto next=importConfig(j,base);
                applyConfig(next);error.clear();
                configStatus="Imported "+fs::u8path(p).filename().u8string();
            }catch(std::exception const &e){error=e.what();configStatus.clear();}
        };
        auto saveConfig=[&](bool gameOnly){
            auto p=chooseFile(L"JSON configuration (*.json)\0*.json\0",true);
            if(p.empty())return;
            try{
                std::ofstream out(fs::u8path(p),std::ios::binary|std::ios::trunc);
                if(!out)throw std::runtime_error("Cannot write configuration");
                out<<exportConfig(snapshot(),gameOnly).dump(4)<<'\n';
                out.close();if(!out)throw std::runtime_error("Configuration write failed");
                error.clear();configStatus="Exported "+fs::u8path(p).filename().u8string();
            }catch(std::exception const &e){error=e.what();configStatus.clear();}
        };
        auto open=[&](){
            auto p=chooseFile(L"Jedi Knight models (*.3do)\0*.3do\0All files\0*.*\0");
            if(p.empty())return;
            try{std::ifstream input(fs::u8path(p));if(!input)throw std::runtime_error("Cannot open 3DO");
                auto next=load(input);
                auto saved=snapshot();bool restore=pendingConfig;
                preview.model(next);model=std::move(next);filename=p;cam=Camera{};atlas={};recon.fade=0.0f;page=0;selected=-1;lockedView=-1;layoutDirty=true;atlasDirty=true;residentDirty=false;reload();
                if(restore)applyConfig(saved);
            }catch(std::exception const &e){error=e.what();}
        };
        while(!glfwWindowShouldClose(window)){
            glfwPollEvents();ImGui_ImplOpenGL3_NewFrame();ImGui_ImplGlfw_NewFrame();ImGui::NewFrame();
            auto *vp=ImGui::GetMainViewport();ImGui::SetNextWindowPos(vp->WorkPos);ImGui::SetNextWindowSize(vp->WorkSize);
            ImGui::Begin("Impostor Helper",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_MenuBar);
            if(ImGui::BeginMenuBar()){
                if(ImGui::BeginMenu("File")){
                    if(ImGui::MenuItem("Open 3DO...","Ctrl+O"))open();
                    ImGui::Separator();
                    if(ImGui::MenuItem("Import configuration...","Ctrl+I"))loadConfig();
                    if(ImGui::MenuItem("Export Helper configuration...","Ctrl+S"))saveConfig(false);
                    if(ImGui::MenuItem("Export game-compatible settings..."))saveConfig(true);
                    ImGui::Separator();
                    if(ImGui::MenuItem("Exit"))glfwSetWindowShouldClose(window,1);
                    ImGui::EndMenu();
                }
                ImGui::EndMenuBar();
            }
            if(ImGui::GetIO().KeyCtrl&&!ImGui::GetIO().WantTextInput){
                if(ImGui::IsKeyPressed(ImGuiKey_O,false))open();
                if(ImGui::IsKeyPressed(ImGuiKey_I,false))loadConfig();
                if(ImGui::IsKeyPressed(ImGuiKey_S,false))saveConfig(false);
            }
            ImGui::BeginChild("controls",ImVec2(315,0),ImGuiChildFlags_Borders);
            ImGui::TextUnformatted("Static 3DO reference");ImGui::TextDisabled("Model preview / atlas laboratory");
            if(ImGui::Button("Open 3DO..."))open();
            if(!filename.empty())ImGui::TextWrapped("%s",fs::u8path(filename).filename().u8string().c_str());
            if(!error.empty())ImGui::TextColored(ImVec4(1,.5f,.4f,1),"%s",error.c_str());
            if(!configStatus.empty())ImGui::TextWrapped("%s",configStatus.c_str());
            ImGui::Separator();ImGui::Text("Meshes: %zu  Nodes: %zu",model.meshes.size(),model.nodes.size());
            ImGui::Text("Triangles: %zu",model.triangles.size());ImGui::Text("MATs loaded: %zu / %zu",loaded,model.materials.size());
            ImGui::Text("Bounds: %.4g x %.4g x %.4g",model.hi[0]-model.lo[0],model.hi[1]-model.lo[1],model.hi[2]-model.lo[2]);
            ImGui::Separator();ImGui::TextUnformatted("Game resources");
            ImGui::SetNextItemWidth(-1);ImGui::InputTextWithHint("##root","Asset folder (loose / GOB / GOO)",&root);
            ImGui::SetNextItemWidth(-1);ImGui::InputTextWithHint("##palette","CMP file or resource name",&palette);
            if(ImGui::Button("Choose CMP...")){auto p=chooseFile(L"Colormap (*.cmp)\0*.cmp\0");if(!p.empty())palette=p;}
            ImGui::SameLine();if(ImGui::Button("Reload MATs"))reload();
            if(checkField("Native MAT textures",textures,true)){atlasDirty=true;residentDirty=atlas.pages>0;}checkField("Wireframe",wire,false);
            ImGui::Separator();ImGui::TextUnformatted("Camera");
            if(ImGui::Button("Reset camera"))cam=Camera{};
            checkField("Orthographic",cam.orthographic,cameraDefaults.orthographic);
            checkField("Auto orbit",cam.autoRotate,cameraDefaults.autoRotate);
            if(cam.autoRotate)floatField("Orbit speed (deg/s)",cam.rotationSpeed,-180,180,cameraDefaults.rotationSpeed);
            checkField("Magnified pixel preview",pixelPreview,false);
            if(pixelPreview)intField("Target model pixels",targetPixels,8,256,64);
            float az=cam.yaw*57.2957795f,el=cam.pitch*57.2957795f;
            if(floatField("Azimuth",az,-360,360,cameraDefaults.yaw*57.2957795f,"%.2f deg",0,true))cam.yaw=az*.0174532925f;
            if(floatField("Elevation",el,-89,89,cameraDefaults.pitch*57.2957795f,"%.2f deg",0,true))cam.pitch=el*.0174532925f;
            floatField("FOV",cam.fov,15,100,cameraDefaults.fov,"%.0f deg");
            floatField("Distance",cam.distance,.15f,30,cameraDefaults.distance,"%.2f",ImGuiSliderFlags_Logarithmic);
            ImGui::TextWrapped("Left drag: orbit. Middle drag: pan. Wheel: zoom. Space: reset.");
            ImGui::Separator();ImGui::TextUnformatted("Atlas packing");
            layoutDirty|=intField("Grid axis",options.axis,2,16,defaults.axis);
            layoutDirty|=checkField("Upper hemisphere",options.upper,defaults.upper);
            layoutDirty|=checkField("Adaptive rectangles",options.adaptive,defaults.adaptive);
            layoutDirty|=checkField("Projected mesh vertices",options.vertices,defaults.vertices);
            layoutDirty|=intField("Crop padding (px)",options.padding,0,8,defaults.padding);
            layoutDirty|=intField("Standard resolution",options.density,1,4096,defaults.density,true);
            int maximumIndex=0;while((16<<maximumIndex)<options.maximum&&maximumIndex<5)++maximumIndex;
            const char *sizes[]={"16","32","64","128","256","512"};
            int maxDefault=0;while((16<<maxDefault)<defaults.maximum&&maxDefault<5)++maxDefault;
            if(comboField("Maximum resolution",maximumIndex,sizes,6,maxDefault)){options.maximum=16<<maximumIndex;layoutDirty=true;}
            int fixedIndex=0;if(options.fixed){fixedIndex=1;while((16<<(fixedIndex-1))<options.fixed&&fixedIndex<6)++fixedIndex;}
            const char *fixedSizes[]={"Automatic","16","32","64","128","256","512"};
            if(comboField("Fixed capture size",fixedIndex,fixedSizes,7,0)){options.fixed=fixedIndex?16<<(fixedIndex-1):0;layoutDirty=true;}
            ImGui::BeginDisabled(model.triangles.empty());
            if(ImGui::Button("Build / bake atlas")){try{rebuild();atlasTab=false;error.clear();}catch(std::exception const &e){error=e.what();recon.fade=0.0f;}}
            ImGui::EndDisabled();
            if(layoutDirty)ImGui::TextDisabled("Build to apply layout settings.");
            if(residentDirty){try{preview.bakeAtlas(atlas,textures);}catch(std::exception const &e){error=e.what();recon.fade=0.0f;}residentDirty=false;atlasDirty=true;}
            if(atlas.pages>0){
                double mib=1024.0*1024.0;
                ImGui::Text("%zu views, %d x %d reference",atlas.views.size(),atlas.side,atlas.side);
                ImGui::Text("%d page(s), %d x %d",atlas.pages,atlas.pageSide,atlas.pageSide);
                ImGui::Text("Area used: %.1f%%",100.0*atlas.occupiedPixels/atlas.allocatedPixels);
                ImGui::Text("Allocated texels saved: %.1f%%",100.0*(1.0-double(atlas.allocatedPixels)/atlas.baselinePixels));
                ImGui::Text("RGBA8 + R8: %.2f -> %.2f MiB",atlas.baselinePixels*5/mib,atlas.allocatedPixels*5/mib);
                ImGui::Text("Game compact estimate (6 B/px):");
                ImGui::Text("%.2f -> %.2f MiB",atlas.baselinePixels*6/mib,atlas.allocatedPixels*6/mib);
            }
            ImGui::Separator();ImGui::TextUnformatted("Reconstruction (live)");
            ImGui::BeginDisabled(!preview.atlasReady());
            ImGui::TextDisabled("Crossfade below model preview.");
            if(!atlas.views.empty()){
                intField("Locked view (-1 = auto)",lockedView,-1,int(atlas.views.size())-1,-1);
                if(lockedView>=0)ImGui::TextDisabled("One capture only; grazing safety remains active.");
            }
            checkField("View interpolation",recon.interpolate,reconDefaults.interpolate);
            checkField("Fold-aware triangulation",recon.foldAware,reconDefaults.foldAware);
            if(recon.foldAware && atlas.pages>0 && !atlas.upper)ImGui::TextDisabled("Upper hemisphere only.");
            floatField("Weight cutoff",recon.cutoff,0,.2f,reconDefaults.cutoff,"%.3f");
            checkField("Depth parallax",recon.parallax,reconDefaults.parallax);
            checkField("Perspective correction",recon.perspective,reconDefaults.perspective);
            checkField("Depth weighting",recon.weighting,reconDefaults.weighting);
            checkField("Parallax validation",recon.validate,reconDefaults.validate);
            checkField("Parallax refinement",recon.refine,reconDefaults.refine);
            checkField("Coverage recovery",recon.recover,reconDefaults.recover);
            const char *holeModes[]={"Off","Unwarped center","Rejected sample","Unwarped neighbors","Reconstructed neighbors"};
            comboField("Hole filling",recon.holeMode,holeModes,5,reconDefaults.holeMode);
            const char *debugModes[]={"Normal","Forced impostor (same preview)","Billboard outline","Coverage","Rejection reasons","Contributing views","Refinement effect","Hole filling effect"};
            comboField("Debug mode",recon.debugMode,debugModes,8,reconDefaults.debugMode);
            if(recon.debugMode==4)ImGui::TextWrapped("Green: pass, gray: transition, yellow: low coverage. Blue: seed; cyan: bounds; magenta: validation; orange: alpha; red: grazing; violet: depth.");
            if(recon.debugMode==5)ImGui::TextWrapped("Orange: one view; cyan: two; green: three.");
            if(recon.debugMode==6)ImGui::TextWrapped("Green: saved; red: lost; cyan/yellow: retry accepted; magenta: failed retry.");
            if(recon.debugMode==7)ImGui::TextWrapped("Gray: original coverage; green: filled; yellow: failed repair; magenta: insufficient reference confidence.");
            if(ImGui::CollapsingHeader("Advanced reconstruction constants")){
                floatField("Validation tolerance (texels)",recon.tolerance,0,8,reconDefaults.tolerance);
                intField("Refinement iterations",recon.iterations,0,4,reconDefaults.iterations);
                floatField("Minimum alignment dot",recon.alignmentMin,0.01f,0.9f,reconDefaults.alignmentMin,"%.3f");
                floatField("Alignment fade range",recon.alignmentFade,0.001f,0.9f,reconDefaults.alignmentFade,"%.3f");
                floatField("Perspective denominator minimum",recon.denomMin,0.01f,0.9f,reconDefaults.denomMin,"%.3f");
                floatField("Depth conflict onset",recon.conflictStart,0,0.25f,reconDefaults.conflictStart,"%.3f");
                floatField("Depth conflict full",recon.conflictEnd,0,0.5f,reconDefaults.conflictEnd,"%.3f");
                floatField("Depth weighting coverage",recon.coverageThreshold,0.001f,1,reconDefaults.coverageThreshold,"%.3f");
                floatField("Recovery minimum survivor alpha",recon.recoveryMin,0,1,reconDefaults.recoveryMin);
                floatField("Hole reference minimum alpha",recon.holeMin,0,1,reconDefaults.holeMin);
                floatField("Hole opposing support",recon.holeSupport,0,1,reconDefaults.holeSupport);
                floatField("Hole neighborhood radius (texels)",recon.holeRadius,0.25f,4,reconDefaults.holeRadius);
                if(ImGui::Button("Reset advanced constants")){
                    recon.tolerance=reconDefaults.tolerance;recon.iterations=reconDefaults.iterations;
                    recon.alignmentMin=reconDefaults.alignmentMin;recon.alignmentFade=reconDefaults.alignmentFade;
                    recon.denomMin=reconDefaults.denomMin;recon.conflictStart=reconDefaults.conflictStart;
                    recon.conflictEnd=reconDefaults.conflictEnd;recon.coverageThreshold=reconDefaults.coverageThreshold;
                    recon.recoveryMin=reconDefaults.recoveryMin;recon.holeMin=reconDefaults.holeMin;
                    recon.holeSupport=reconDefaults.holeSupport;recon.holeRadius=reconDefaults.holeRadius;
                }
            }
            checkField("Bilinear depth",recon.depthFiltered,reconDefaults.depthFiltered);
            floatField("Alpha threshold",recon.alpha,0.01f,1.0f,reconDefaults.alpha);
            floatField("Raster depth bias",recon.bias,-1,1,reconDefaults.bias);
            ImGui::Separator();ImGui::TextUnformatted("Billboard overdraw");
            const char *boundsModes[]={"Legacy bounds","Projected AABB corners","Projected mesh vertices"};
            comboField("Billboard bounds",recon.boundsMode,boundsModes,3,reconDefaults.boundsMode);
            if(recon.boundsMode!=0){
                floatField("Bounds padding (texels)",recon.boundsPadding,0,16,reconDefaults.boundsPadding);
                ImGui::TextWrapped("Experimental silhouette bounds; approximate reconstruction can extend beyond them.");
                if(preview.hasBlend()){
                    if(preview.tightBoundsApplied())ImGui::Text("Plane area: %.1f%% of legacy",100.0f*preview.billboardAreaRatio());
                    else ImGui::TextDisabled("Using legacy bounds (unsafe projection).");
                }
            }
            ImGui::EndDisabled();
            ImGui::EndChild();ImGui::SameLine();ImGui::BeginChild("viewport",ImVec2(0,0));
            if(ImGui::RadioButton("Model",!atlasTab))atlasTab=false;
            ImGui::SameLine();if(ImGui::RadioButton("Atlas pages",atlasTab))atlasTab=true;
            if(atlasTab){
                if(!preview.atlasReady()){ImGui::TextWrapped("Open a model and build / bake the atlas to inspect its packed captures.");}
                else{
                    if(intField("Page",page,0,atlas.pages-1,0)){atlasDirty=true;selected=-1;}
                    if(checkField("Depth channel",showDepth,false))atlasDirty=true;
                    if(atlasDirty){try{atlasTexture=preview.drawAtlasPage(atlas,page,showDepth);atlasDirty=false;}catch(std::exception const &e){error=e.what();atlasTexture=0;atlasDirty=false;}}
                    auto avail=ImGui::GetContentRegionAvail();
                    float sz=std::max(1.0f,std::min(avail.x,avail.y-45.0f));
                    ImVec2 origin=ImGui::GetCursorScreenPos();
                    ImGui::InvisibleButton("##atlas_page",ImVec2(sz,sz));
                    auto *dl=ImGui::GetWindowDrawList();
                    ImVec2 end(origin.x+sz,origin.y+sz);
                    dl->AddRectFilled(origin,end,IM_COL32(38,42,48,255));
                    if(atlasTexture)dl->AddImage(ImTextureRef((ImTextureID)atlasTexture),origin,end,ImVec2(0,1),ImVec2(1,0));
                    float k=sz/atlas.pageSide;
                    auto mouse=ImGui::GetIO().MousePos;
                    for(int i=0;i<int(atlas.views.size());++i){
                        auto const &v=atlas.views[i];if(v.page!=page)continue;
                        auto r=v.packed;
                        ImVec2 a(origin.x+r.x*k,origin.y+(atlas.pageSide-r.y-r.h)*k);
                        ImVec2 b(a.x+r.w*k,a.y+r.h*k);
                        bool hover=ImGui::IsItemHovered()&&mouse.x>=a.x&&mouse.x<b.x&&mouse.y>=a.y&&mouse.y<b.y;
                        if(hover){if(ImGui::IsMouseClicked(ImGuiMouseButton_Left))selected=i;
                            ImGui::SetTooltip("View %d: %d x %d\nCrop origin: %d, %d\nDirection: %.3f, %.3f, %.3f",i,r.w,r.h,v.crop.x,v.crop.y,v.direction[0],v.direction[1],v.direction[2]);}
                        dl->AddRect(a,b,(selected==i||hover)?IM_COL32(255,198,90,255):IM_COL32(90,170,240,180));
                        if(r.w*k>24&&r.h*k>17){auto label=std::to_string(i);dl->AddText(ImVec2(a.x+2,a.y+1),IM_COL32_WHITE,label.c_str());}
                    }
                    if(selected>=0){auto const &v=atlas.views[selected];ImGui::Text("View %d: %d x %d (reference origin %d, %d)",selected,v.crop.w,v.crop.h,v.crop.x,v.crop.y);
                        if(ImGui::Button("Orbit model to selected view")){cam.yaw=std::atan2(v.direction[0],-v.direction[1]);cam.pitch=std::asin(std::clamp(v.direction[2],-1.0f,1.0f));cam.pitch=std::clamp(cam.pitch,-1.55334f,1.55334f);cam.target={};atlasTab=false;}
                        ImGui::SameLine();if(ImGui::Button("Lock view")){lockedView=selected;recon.fade=1.0f;atlasTab=false;}}
                    else ImGui::TextDisabled("Click a rectangle to select its capture direction.");
                }
            }else{
            if(cam.autoRotate)cam.yaw=std::remainder(cam.yaw+cam.rotationSpeed*.0174532925f*ImGui::GetIO().DeltaTime,6.2831853f);
            if(preview.hasBlend()){
                auto const &b=preview.blend();
                ImGui::Text("Views: %u (%.2f) / %u (%.2f) / %u (%.2f)",b.layers[0],b.weights[0],b.layers[1],b.weights[1],b.layers[2],b.weights[2]);
            }else if(recon.fade>0)ImGui::TextDisabled("Native fallback: no safe billboard / atlas.");
            else ImGui::TextDisabled("Native reference");
            if(preview.gpuTime()>=0){ImGui::SameLine();ImGui::TextDisabled("GPU %.3f ms",preview.gpuTime());}
            // Reserve a fixed footer inside the viewport rather than hiding
            // the comparison control in the scrolling settings column.
            auto area=ImGui::GetContentRegionAvail();
            float const footer=ImGui::GetTextLineHeightWithSpacing()+ImGui::GetFrameHeightWithSpacing()+
                2.0f*ImGui::GetStyle().ItemSpacing.y+12.0f;
            area.x=std::max(area.x,1.0f);area.y=std::max(area.y-footer,1.0f);
            GLuint tex=preview.draw(int(area.x),int(area.y),cam,wire,textures,atlas,recon,lockedView,pixelPreview,targetPixels);
            auto pos=ImGui::GetCursorScreenPos();ImGui::InvisibleButton("##orbit",area,ImGuiButtonFlags_MouseButtonLeft|ImGuiButtonFlags_MouseButtonMiddle);
            ImGui::GetWindowDrawList()->AddImage(ImTextureRef((ImTextureID)tex),pos,ImVec2(pos.x+area.x,pos.y+area.y),ImVec2(0,1),ImVec2(1,0));
            auto &io=ImGui::GetIO();
            if(ImGui::IsItemHovered()){
                cam.distance=std::clamp(cam.distance*std::exp(-.15f*io.MouseWheel),.15f,30.0f);
                if(!io.WantTextInput&&ImGui::IsKeyPressed(ImGuiKey_Space,false))cam=Camera{};
            }
            if(ImGui::IsItemActive()){
                if(ImGui::IsMouseDragging(ImGuiMouseButton_Left,0)){
                    cam.yaw-=io.MouseDelta.x*.008f;cam.pitch=std::clamp(cam.pitch+io.MouseDelta.y*.008f,-1.55334f,1.55334f);
                }else if(ImGui::IsMouseDragging(ImGuiMouseButton_Middle,0)){
                    float units=2*cam.distance*std::tan(cam.fov*.00872664626f)/area.y;
                    cam.target=add(cam.target,add(mul(cam.right(),-io.MouseDelta.x*units),mul(cam.up(),io.MouseDelta.y*units)));
                }
            }
            if(model.triangles.empty())ImGui::GetWindowDrawList()->AddText(ImVec2(pos.x+18,pos.y+18),IM_COL32(220,220,220,255),"Open a Jedi Knight .3DO to begin");
            ImGui::Separator();
            ImGui::TextUnformatted("3DO / impostor comparison");
            ImGui::BeginDisabled(!preview.atlasReady());
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(8,ImGui::GetStyle().FramePadding.y+6));
            if(ImGui::Button("3DO"))recon.fade=0.0f;
            ImGui::SameLine();
            float const endWidth=ImGui::CalcTextSize("Impostor").x+2*ImGui::GetStyle().FramePadding.x;
            ImGui::SetNextItemWidth(std::max(20.0f,ImGui::GetContentRegionAvail().x-endWidth-ImGui::GetStyle().ItemSpacing.x));
            float percent=recon.fade*100.0f;
            bool changed=editor_slider::sliderFloat("##crossfade",&percent,0,100,"%.0f%% impostor",ImGuiSliderFlags_AlwaysClamp);
            if(ImGui::IsItemClicked(ImGuiMouseButton_Right)){percent=reconDefaults.fade*100.0f;changed=true;}
            if(ImGui::IsItemHovered())ImGui::SetTooltip("Drag to compare; double-click to enter a percentage; right-click for original 3DO.");
            if(changed)recon.fade=percent/100.0f;
            ImGui::SameLine();if(ImGui::Button("Impostor"))recon.fade=1.0f;
            ImGui::PopStyleVar();ImGui::EndDisabled();
            }
            ImGui::EndChild();ImGui::End();ImGui::Render();
            int w,h;glfwGetFramebufferSize(window,&w,&h);glBindFramebuffer(GL_FRAMEBUFFER,0);glViewport(0,0,w,h);glDisable(GL_DEPTH_TEST);glClearColor(.1f,.11f,.13f,1);glClear(GL_COLOR_BUFFER_BIT);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());glfwSwapBuffers(window);
        }
    }catch(std::exception const &e){MessageBoxA(nullptr,e.what(),"Impostor Helper",MB_ICONERROR);status=4;}
    ImGui_ImplOpenGL3_Shutdown();ImGui_ImplGlfw_Shutdown();ImGui::DestroyContext();glfwDestroyWindow(window);glfwTerminate();return status;
}
}
int WINAPI WinMain(HINSTANCE,HINSTANCE,LPSTR,int){return run();}
