#include "glad.h"
#include <GLFW/glfw3.h>
#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"
#include "backends/imgui_impl_glfw.h"
#include "backends/imgui_impl_opengl3.h"
#include "model.hpp"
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
std::string chooseFile(const wchar_t *filter){
    wchar_t path[32768]={};OPENFILENAMEW d{};d.lStructSize=sizeof(d);
    d.lpstrFilter=filter;d.lpstrFile=path;d.nMaxFile=DWORD(sizeof(path)/sizeof(path[0]));
    d.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&d)?fs::path(path).u8string():std::string{};
}
struct Camera {
    float yaw=0.5f,pitch=0.3f,distance=2.6f,fov=40;
    Vec3 target{};bool orthographic=false;
    Vec3 back()const{return {std::sin(yaw)*std::cos(pitch),-std::cos(yaw)*std::cos(pitch),std::sin(pitch)};}
    Vec3 right()const{return unit(cross(Vec3{0,0,1},back()));}
    Vec3 up()const{return cross(back(),right());}
};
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
uniform float model_scale,focal,aspect,ortho,distance;
out vec3 N;out vec2 UV;
void main(){
    vec3 p=(position-center)*model_scale-eye;
    float z=-dot(p,back);
    float x=dot(p,right)*focal/aspect,y=dot(p,up)*focal;
    if(ortho>0.5)gl_Position=vec4(x/distance,y/distance,z/100.0,1.0);
    else gl_Position=vec4(x,y,1.0004*z-0.020004,z);
    N=normal;UV=uv;
})";
        const char *frag=R"(#version 330 core
in vec3 N;in vec2 UV;
uniform sampler2D albedo;
uniform float textured;
uniform vec2 tex_size;
uniform vec3 tint;
out vec4 color;
void main(){
    vec4 a=textured>0.5?texture(albedo,UV/tex_size):vec4(tint,1.0);
    if(a.a<0.5)discard;
    float light=0.45+0.55*abs(dot(normalize(N),normalize(vec3(-0.3,-0.5,1.0))));
    color=vec4(a.rgb*light,1.0);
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
        glGenFramebuffers(1,&fbo);glGenTextures(1,&color);glGenRenderbuffers(1,&depth);
    }
    ~Preview(){clearMaterials();glDeleteRenderbuffers(1,&depth);glDeleteTextures(1,&color);glDeleteFramebuffers(1,&fbo);glDeleteBuffers(1,&vbo);glDeleteVertexArrays(1,&vao);glDeleteProgram(program);}
    void model(Model const &m){
        center=mul(add(m.lo,m.hi),0.5f);
        float radius=std::sqrt(dot(sub(m.hi,m.lo),sub(m.hi,m.lo)))*0.5f;
        scale=1.0f/std::max(radius,0.000001f);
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
    GLuint draw(int w,int h,Camera const &cam,bool wire,bool textures){
        w=std::clamp(w,1,4096);h=std::clamp(h,1,4096);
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
        glViewport(0,0,w,h);glEnable(GL_DEPTH_TEST);glDepthMask(GL_TRUE);glDepthFunc(GL_LESS);glDisable(GL_BLEND);glDisable(GL_CULL_FACE);
        glClearColor(.12f,.14f,.17f,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        glUseProgram(program);glBindVertexArray(vao);
        vector("center",center);scalar("model_scale",scale);vector("eye",add(cam.target,mul(cam.back(),cam.distance)));
        vector("right",cam.right());vector("up",cam.up());vector("back",cam.back());
        scalar("focal",1.0f/std::tan(cam.fov*0.00872664626f));scalar("aspect",float(w)/h);scalar("ortho",cam.orthographic?1.0f:0.0f);scalar("distance",cam.distance);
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
        glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);glBindVertexArray(0);glBindFramebuffer(GL_FRAMEBUFFER,0);
        return color;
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
        auto reload=[&](){
            try{std::vector<std::string> roots;if(!root.empty())roots.push_back(root);
                if(!filename.empty()){auto dir=fs::u8path(filename).parent_path();roots.push_back(dir.u8string());}
                source.setRoots(roots);source.setPalette(palette);loaded=preview.materials(model,source);error.clear();
            }catch(std::exception const &e){error=e.what();}
        };
        auto open=[&](){
            auto p=chooseFile(L"Jedi Knight models (*.3do)\0*.3do\0All files\0*.*\0");
            if(p.empty())return;
            try{std::ifstream input(fs::u8path(p));if(!input)throw std::runtime_error("Cannot open 3DO");
                auto next=load(input);preview.model(next);model=std::move(next);filename=p;cam=Camera{};reload();
            }catch(std::exception const &e){error=e.what();}
        };
        while(!glfwWindowShouldClose(window)){
            glfwPollEvents();ImGui_ImplOpenGL3_NewFrame();ImGui_ImplGlfw_NewFrame();ImGui::NewFrame();
            auto *vp=ImGui::GetMainViewport();ImGui::SetNextWindowPos(vp->WorkPos);ImGui::SetNextWindowSize(vp->WorkSize);
            ImGui::Begin("Impostor Helper",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_MenuBar);
            if(ImGui::BeginMenuBar()){
                if(ImGui::BeginMenu("File")){if(ImGui::MenuItem("Open 3DO...","Ctrl+O"))open();if(ImGui::MenuItem("Exit"))glfwSetWindowShouldClose(window,1);ImGui::EndMenu();}
                ImGui::EndMenuBar();
            }
            if(ImGui::GetIO().KeyCtrl&&ImGui::IsKeyPressed(ImGuiKey_O,false))open();
            ImGui::BeginChild("controls",ImVec2(315,0),ImGuiChildFlags_Borders);
            ImGui::TextUnformatted("Static 3DO reference");ImGui::TextDisabled("Phase 1 - native model preview");
            if(ImGui::Button("Open 3DO..."))open();
            if(!filename.empty())ImGui::TextWrapped("%s",fs::u8path(filename).filename().u8string().c_str());
            if(!error.empty())ImGui::TextColored(ImVec4(1,.5f,.4f,1),"%s",error.c_str());
            ImGui::Separator();ImGui::Text("Meshes: %zu  Nodes: %zu",model.meshes.size(),model.nodes.size());
            ImGui::Text("Triangles: %zu",model.triangles.size());ImGui::Text("MATs loaded: %zu / %zu",loaded,model.materials.size());
            ImGui::Text("Bounds: %.4g x %.4g x %.4g",model.hi[0]-model.lo[0],model.hi[1]-model.lo[1],model.hi[2]-model.lo[2]);
            ImGui::Separator();ImGui::TextUnformatted("Game resources");
            ImGui::SetNextItemWidth(-1);ImGui::InputTextWithHint("##root","Asset folder (loose / GOB / GOO)",&root);
            ImGui::SetNextItemWidth(-1);ImGui::InputTextWithHint("##palette","CMP file or resource name",&palette);
            if(ImGui::Button("Choose CMP...")){auto p=chooseFile(L"Colormap (*.cmp)\0*.cmp\0");if(!p.empty())palette=p;}
            ImGui::SameLine();if(ImGui::Button("Reload MATs"))reload();
            ImGui::Checkbox("Native MAT textures",&textures);ImGui::Checkbox("Wireframe",&wire);
            ImGui::Separator();ImGui::TextUnformatted("Camera");
            if(ImGui::Button("Reset camera"))cam=Camera{};
            ImGui::Checkbox("Orthographic",&cam.orthographic);
            float az=cam.yaw*57.2957795f,el=cam.pitch*57.2957795f;
            if(ImGui::DragFloat("Azimuth",&az,1,-360,360))cam.yaw=az*.0174532925f;
            if(ImGui::DragFloat("Elevation",&el,1,-89,89))cam.pitch=el*.0174532925f;
            ImGui::SliderFloat("FOV",&cam.fov,15,100,"%.0f deg");ImGui::SliderFloat("Distance",&cam.distance,.15f,30,"%.2f",ImGuiSliderFlags_Logarithmic);
            ImGui::TextWrapped("Left drag: orbit. Middle drag: pan. Wheel: zoom. Space: reset.");
            ImGui::EndChild();ImGui::SameLine();ImGui::BeginChild("viewport",ImVec2(0,0));
            auto area=ImGui::GetContentRegionAvail();area.x=std::max(area.x,1.0f);area.y=std::max(area.y,1.0f);
            GLuint tex=preview.draw(int(area.x),int(area.y),cam,wire,textures);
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
            ImGui::EndChild();ImGui::End();ImGui::Render();
            int w,h;glfwGetFramebufferSize(window,&w,&h);glBindFramebuffer(GL_FRAMEBUFFER,0);glViewport(0,0,w,h);glDisable(GL_DEPTH_TEST);glClearColor(.1f,.11f,.13f,1);glClear(GL_COLOR_BUFFER_BIT);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());glfwSwapBuffers(window);
        }
    }catch(std::exception const &e){MessageBoxA(nullptr,e.what(),"Impostor Helper",MB_ICONERROR);status=4;}
    ImGui_ImplOpenGL3_Shutdown();ImGui_ImplGlfw_Shutdown();ImGui::DestroyContext();glfwDestroyWindow(window);glfwTerminate();return status;
}
}
int WINAPI WinMain(HINSTANCE,HINSTANCE,LPSTR,int){return run();}
