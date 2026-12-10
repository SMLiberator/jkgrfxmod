#include "glad.h"
#include <GLFW/glfw3.h>
#include "imgui.h"
#include "backends/imgui_impl_glfw.h"
#include "backends/imgui_impl_opengl3.h"
#include "editor_slider.hpp"
#include "png_write.hpp"
#include "history.hpp"
#include "editor_ini_settings.hpp"
#include "shared_ini.hpp"
#include <iomanip>
#include <sstream>
#include <iterator>
#include <windows.h>
#include <commdlg.h>
#include <shlobj.h>
#include <filesystem>
#include <fstream>
#include <optional>
#include <memory>
#include <cctype>
#include <string>

namespace fs=std::filesystem;
using namespace grading;
namespace {
fs::path pickFile(const wchar_t* filter,bool save=false,fs::path initial={}){
    wchar_t path[32768]{};
    OPENFILENAMEW d{};d.lStructSize=sizeof(d);d.lpstrFilter=filter;
    d.lpstrFile=path;d.nMaxFile=32768;
    d.lpstrInitialDir=initial.empty()?nullptr:initial.c_str();
    d.Flags=OFN_EXPLORER|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|(save?OFN_OVERWRITEPROMPT:OFN_FILEMUSTEXIST);
    if(save)d.lpstrDefExt=L"lut";
    return (save?GetSaveFileNameW(&d):GetOpenFileNameW(&d))?fs::path(path):fs::path{};
}
fs::path pickFolder(){
    BROWSEINFOW b{};b.lpszTitle=L"Choose LUT working directory";
    b.ulFlags=BIF_RETURNONLYFSDIRS|BIF_NEWDIALOGSTYLE;
    auto id=SHBrowseForFolderW(&b);
    if(!id)return {};
    wchar_t path[MAX_PATH]{};
    bool ok=SHGetPathFromIDListW(id,path)!=FALSE;
    CoTaskMemFree(id);return ok?fs::path(path):fs::path{};
}
Bytes readBytes(fs::path const& path,size_t limit){
    std::ifstream file(path,std::ios::binary|std::ios::ate);
    if(!file)throw std::runtime_error("Cannot open file.");
    auto length=file.tellg();
    if(length<=0||length>std::streamoff(limit))throw std::runtime_error("Empty or oversized file.");
    Bytes bytes(static_cast<size_t>(length));file.seekg(0);
    if(!file.read(reinterpret_cast<char*>(bytes.data()),std::streamsize(bytes.size())))throw std::runtime_error("Cannot read file.");
    return bytes;
}
void writeAtomic(fs::path const& path,Bytes const& data){
    fs::path tmp=path;tmp+=L".tmp."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(GetTickCount64());
    try{
        std::ofstream f(tmp,std::ios::binary|std::ios::trunc);
        if(!f||!f.write(reinterpret_cast<char const*>(data.data()),std::streamsize(data.size())))throw std::runtime_error("Cannot write LUT.");
        f.close();if(!f)throw std::runtime_error("Cannot finish LUT write.");
        if(!MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw std::runtime_error("Cannot replace destination LUT.");
    }catch(...){std::error_code ec;fs::remove(tmp,ec);throw;}
}
std::string lower(std::string s){for(char& c:s)c=char(std::tolower(static_cast<unsigned char>(c)));return s;}
bool samePath(fs::path const& a,fs::path const& b){
    if(a.empty()||b.empty())return false;
    std::error_code ec;
    if(fs::equivalent(a,b,ec)&&!ec)return true;
    return lower(a.lexically_normal().u8string())==lower(b.lexically_normal().u8string());
}
bool lutFile(fs::path const& p){auto ext=lower(p.extension().u8string());return ext==".lut"||ext==".png";}
Document loadDoc(fs::path const& p){
    auto bytes=readBytes(p,32U*1024U*1024U);
    Document d;
    if(!jkgm::decode_color_lut(bytes,d.base))throw std::runtime_error("Expected an RGB(A), 8/16-bit PNG LUT strip (width = height squared).");
    d.savedBits=bytes[24];d.revert();return d;
}
struct Entry{
    fs::path path;
    std::string title;
    std::optional<Document> doc;
    uint64_t id=0;
    bool deleted=false;
    fs::path deletedBackup;
    fs::file_time_type deletedTime{};
    uintmax_t deletedSize=0;
};
struct Preview{
    GLuint original=0,graded=0;
    int w=0,h=0;
    Bytes pixels,output;
    std::array<std::array<unsigned,64>,3> hist{};
    Preview(){glGenTextures(1,&original);glGenTextures(1,&graded);}
    ~Preview(){glDeleteTextures(1,&original);glDeleteTextures(1,&graded);}
    static void upload(GLuint tex,int w,int h,Bytes const& data){
        glBindTexture(GL_TEXTURE_2D,tex);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glPixelStorei(GL_UNPACK_ALIGNMENT,1);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,data.data());
        glPixelStorei(GL_UNPACK_ALIGNMENT,4);
    }
    void load(fs::path const& p){
        auto data=readBytes(p,128U*1024U*1024U);
        int sw=0,sh=0,c=0;
        if(!stbi_info_from_memory(data.data(),int(data.size()),&sw,&sh,&c)||sw<=0||sh<=0||uint64_t(sw)*sh>64000000)
            throw std::runtime_error("Invalid or oversized preview image.");
        stbi_set_flip_vertically_on_load(0);
        std::unique_ptr<stbi_uc,decltype(&stbi_image_free)> src(stbi_load_from_memory(data.data(),int(data.size()),&sw,&sh,&c,4),&stbi_image_free);
        if(!src)throw std::runtime_error("Cannot decode screenshot.");
        // Bound interactive CPU preview cost; full LUT export is unaffected.
        float scale=std::min(1.f,960.f/std::max(sw,sh));
        int nw=std::max(1,int(sw*scale)),nh=std::max(1,int(sh*scale));
        Bytes next(size_t(nw)*nh*4);
        for(int y=0;y<nh;++y)for(int x=0;x<nw;++x){
            size_t from=(size_t(y)*sh/nh*sw+size_t(x)*sw/nw)*4,to=(size_t(y)*nw+x)*4;
            for(int k=0;k<3;++k)next[to+k]=src.get()[from+k];
            next[to+3]=255;
        }
        w=nw;h=nh;pixels=std::move(next);upload(original,w,h,pixels);
    }
    void refresh(jkgm::color_lut_data const* lut,float strength){
        if(pixels.empty())return;
        output=pixels;hist={};
        for(size_t i=0;i<pixels.size();i+=4){
            RGB c{pixels[i]/255.f,pixels[i+1]/255.f,pixels[i+2]/255.f};
            RGB v=lut?sample(*lut,c):c;
            for(int k=0;k<3;++k){
                auto b=uint8_t(std::lround(unit(mix(c[k],v[k],strength))*255.f));
                output[i+k]=b;++hist[k][b/4];
            }
        }
        upload(graded,w,h,output);
    }
};
bool field(char const* label,float& value,float lo,float hi,float def){
    ImGui::PushID(label);ImGui::TextUnformatted(label);ImGui::SetNextItemWidth(-1);
    bool changed=editor_slider::sliderFloat("##v",&value,lo,hi,"%.2f",ImGuiSliderFlags_AlwaysClamp);
    if(ImGui::IsItemClicked(ImGuiMouseButton_Right)&&value!=def){value=def;changed=true;}
    if(ImGui::IsItemHovered())ImGui::SetTooltip("Double-click for numeric entry; right-click to reset.");
    ImGui::PopID();return changed;
}
bool curveWidget(Curve& points,int channel,int& drag){
    float w=std::max(100.f,ImGui::GetContentRegionAvail().x),h=180;
    ImVec2 p=ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##curve",ImVec2(w,h));
    auto* draw=ImGui::GetWindowDrawList();
    auto xy=[&](auto v){return ImVec2(p.x+v[0]*w,p.y+(1-v[1])*h);};
    auto m=ImGui::GetIO().MousePos;
    std::array<float,2> val{unit((m.x-p.x)/w),unit(1-(m.y-p.y)/h)};
    int nearestPoint=-1;float best=100;
    for(int i=0;i<int(points.size());++i){auto q=xy(points[i]);float d=(q.x-m.x)*(q.x-m.x)+(q.y-m.y)*(q.y-m.y);if(d<best){best=d;nearestPoint=i;}}
    bool changed=false;
    if(ImGui::IsItemHovered()&&ImGui::IsMouseClicked(ImGuiMouseButton_Left)){
        drag=nearestPoint;
        if(drag<0&&points.size()<32&&val[0]>.005f&&val[0]<.995f){
            auto it=std::lower_bound(points.begin(),points.end(),val,[](auto a,auto b){return a[0]<b[0];});
            if(it!=points.begin()&&it!=points.end()&&val[0]-(it-1)->at(0)>.005f&&it->at(0)-val[0]>.005f){
                drag=int(it-points.begin());points.insert(it,val);changed=true;
            }
        }
    }
    if(ImGui::IsItemHovered()&&ImGui::IsMouseClicked(ImGuiMouseButton_Right)&&nearestPoint>0&&nearestPoint<int(points.size())-1){points.erase(points.begin()+nearestPoint);drag=-1;changed=true;}
    if(!ImGui::IsMouseDown(ImGuiMouseButton_Left))drag=-1;
    if(ImGui::IsItemActive()&&drag>=0&&drag<int(points.size())){
        auto v=val;
        if(drag==0)v[0]=0;else if(drag==int(points.size())-1)v[0]=1;
        else v[0]=std::clamp(v[0],points[drag-1][0]+.002f,points[drag+1][0]-.002f);
        if(v!=points[drag]){points[drag]=v;changed=true;}
    }
    draw->AddRectFilled(p,ImVec2(p.x+w,p.y+h),IM_COL32(25,27,31,255));
    for(int i=0;i<=4;++i){
        float t=i/4.f;
        draw->AddLine(ImVec2(p.x+t*w,p.y),ImVec2(p.x+t*w,p.y+h),IM_COL32(85,88,94,100));
        draw->AddLine(ImVec2(p.x,p.y+t*h),ImVec2(p.x+w,p.y+t*h),IM_COL32(85,88,94,100));
    }
    draw->AddLine(ImVec2(p.x,p.y+h),ImVec2(p.x+w,p.y),IM_COL32(120,120,120,150));
    ImU32 colors[]={IM_COL32(230,230,230,255),IM_COL32(235,80,80,255),IM_COL32(80,215,110,255),IM_COL32(90,145,250,255)};
    for(size_t i=1;i<points.size();++i)draw->AddLine(xy(points[i-1]),xy(points[i]),colors[channel],2);
    for(auto v:points)draw->AddCircleFilled(xy(v),4,colors[channel]);
    return changed;
}
class App{
    fs::path folder,shotPath,previewFolder;
    std::vector<fs::path> shots;
    struct Recent {fs::path folder,preview;};
    std::vector<Recent> recent;
    std::vector<Entry> entries;
    History history;
    uint64_t nextId=1,gestureId=0;
    int selected=-1,untitled=0,channel=0,drag=-1,compare=1;
    float split=.5f,strength=1;
    bool bakePending=true,previewPending=true;
    std::optional<jkgm::color_lut_data> currentBake;
    Preview preview;
    std::string error;
    static constexpr wchar_t lutFilter[]=L"LUT / PNG (*.lut;*.png)\0*.lut;*.png\0All files\0*.*\0\0";
    void invalidate(){bakePending=previewPending=true;drag=-1;gestureId=0;}
    void append(Entry e){e.id=nextId++;entries.push_back(std::move(e));}
    int findId(uint64_t id){for(int i=0;i<int(entries.size());++i)if(entries[i].id==id)return i;return -1;}
    Document* doc(){return selected>=0&&!entries[selected].deleted&&entries[selected].doc?&*entries[selected].doc:nullptr;}
    int find(fs::path const& p){for(int i=0;i<int(entries.size());++i)if(samePath(entries[i].path,p))return i;return -1;}
    void select(int i){
        if(entries[i].deleted)return;
        if(i==selected&&entries[i].doc)return;
        if(!entries[i].doc)entries[i].doc=loadDoc(entries[i].path);
        selected=i;invalidate();
    }
    void scan(){
        if(folder.empty())return;
        std::vector<fs::path> paths;
        for(auto const& item:fs::directory_iterator(folder))if(item.is_regular_file()&&lutFile(item.path()))paths.push_back(item.path());
        std::sort(paths.begin(),paths.end(),[](auto const& a,auto const& b){return lower(a.filename().u8string())<lower(b.filename().u8string());});
        // Loaded documents, especially dirty ones, are never dropped by scan.
        for(int i=int(entries.size())-1;i>=0;--i)if(!entries[i].doc&&!entries[i].deleted){entries.erase(entries.begin()+i);if(selected>i)--selected;}
        for(auto const& p:paths)if(find(p)<0)append({p,p.filename().u8string(),{}});
    }
    void newLut(){
        Document d;d.base=identity(32);d.dirty=true;
        append({{},"Untitled "+std::to_string(++untitled),std::move(d)});
        selected=int(entries.size())-1;invalidate();
    }
    static fs::path executableFolder(){
        wchar_t exe[32768]{};
        DWORD n=GetModuleFileNameW(nullptr,exe,DWORD(std::size(exe)));
        if(!n||n>=std::size(exe))return fs::current_path();
        return fs::path(exe).parent_path();
    }
    void persistRecent(){
        const auto directory=executableFolder();
        std::ostringstream out;
        out<<"[JkGfxModColorGradingEditor][Config]\n";
        for(auto const& r:recent)
            out<<"Recent="<<std::quoted(editor_ini::encodePath(directory,r.folder.u8string()))
               <<' '<<std::quoted(editor_ini::encodePath(directory,r.preview.u8string()))<<'\n';
        out<<'\n';
        shared_ini::save(directory/L"imgui.ini",out.str(),shared_ini::gradingOwns);
    }
    void appendRecent(std::string const& a,std::string const& b,bool encoded){
        if(a.empty()||recent.size()>=10)return;
        auto directory=executableFolder();
        auto root=fs::u8path(encoded?editor_ini::decodePath(directory,a):a);
        auto previews=fs::u8path(encoded?editor_ini::decodePath(directory,b):b);
        if(std::none_of(recent.begin(),recent.end(),[&](Recent const& r){return samePath(r.folder,root);}))
            recent.push_back({std::move(root),std::move(previews)});
    }
    void readRecent(){
        const auto directory=executableFolder();
        auto own=shared_ini::filter(shared_ini::read(directory/L"imgui.ini"),shared_ini::gradingOwns,true);
        std::string a,b;
        if(!own.empty()){
            std::istringstream in(own);std::string line;
            while(std::getline(in,line)&&recent.size()<10){
                if(line.rfind("Recent=",0)!=0)continue;
                std::istringstream row(line.substr(7));
                if(row>>std::quoted(a)>>std::quoted(b))appendRecent(a,b,true);
            }
            return;
        }
        // Import the former sidecar once. Keep it untouched as a backup.
        std::ifstream old(directory/L"color-grading-editor-recent.txt",std::ios::binary);
        if(!old)return;
        while(recent.size()<10&&old>>std::quoted(a)>>std::quoted(b))
            appendRecent(a,b,false);
        try{persistRecent();}catch(std::exception const& e){error=e.what();}
    }
    void remember(){
        if(folder.empty())return;
        recent.erase(std::remove_if(recent.begin(),recent.end(),[&](Recent const& r){return samePath(r.folder,folder);}),recent.end());
        recent.insert(recent.begin(),{folder,previewFolder});
        if(recent.size()>10)recent.resize(10);
        persistRecent();
    }
    void scanShots(){
        std::vector<fs::path> next;
        if(!previewFolder.empty()&&fs::is_directory(previewFolder)){
            for(auto const& item:fs::directory_iterator(previewFolder)){
                if(!item.is_regular_file())continue;
                auto ext=lower(item.path().extension().u8string());
                if(ext==".png"||ext==".jpg"||ext==".jpeg"||ext==".bmp"||ext==".tga")
                    next.push_back(item.path());
            }
        }
        std::sort(next.begin(),next.end(),[](auto const& a,auto const& b){return lower(a.filename().u8string())<lower(b.filename().u8string());});
        shots=std::move(next);
        if(!shotPath.empty()&&std::none_of(shots.begin(),shots.end(),[&](auto const& p){return samePath(p,shotPath);})){
            shotPath.clear();preview.pixels.clear();preview.output.clear();previewPending=true;
        }
    }
    void setFolder(fs::path p){
        if(p.empty())return;
        if(!fs::is_directory(p))throw std::runtime_error("Working directory is unavailable.");
        fs::path previews=p/L"preview";
        for(auto const& r:recent)if(samePath(r.folder,p)&&!r.preview.empty()){previews=r.preview;break;}
        folder=std::move(p);previewFolder=std::move(previews);
        scan();scanShots();remember();
    }
    void chooseFolder(){setFolder(pickFolder());}
    void choosePreview(){
        auto p=pickFolder();if(p.empty())return;
        previewFolder=p;scanShots();remember();
    }
    void loadShot(fs::path const& p){
        if(samePath(p,shotPath))return;
        preview.load(p);shotPath=p;previewPending=true;
    }
    void record(EditState before,Document const& d,uint64_t id,bool coalesce=false){
        history.push({Action::Kind::edit,id,std::move(before),d.state()},coalesce);
    }
    void applyDeletion(Entry& e,bool remove){
        if(e.deleted==remove)return;
        if(!e.path.empty()){
            if(remove){
                if(!fs::is_regular_file(e.path))throw std::runtime_error("LUT file no longer exists.");
                if(e.deletedBackup.empty()){
                    e.deletedTime=fs::last_write_time(e.path);
                    e.deletedSize=fs::file_size(e.path);
                    e.deletedBackup=e.path;
                    e.deletedBackup+=L".deleted."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(GetTickCount64())+L"."+std::to_wstring(e.id);
                }else if(fs::last_write_time(e.path)!=e.deletedTime||fs::file_size(e.path)!=e.deletedSize)
                    throw std::runtime_error("LUT changed on disk since deletion; redo refused.");
                if(!MoveFileExW(e.path.c_str(),e.deletedBackup.c_str(),MOVEFILE_WRITE_THROUGH))
                    throw std::runtime_error("Cannot move LUT to its recovery backup.");
            }else{
                if(fs::exists(e.path))throw std::runtime_error("A file now occupies the original LUT name; undo refused.");
                if(!MoveFileExW(e.deletedBackup.c_str(),e.path.c_str(),MOVEFILE_WRITE_THROUGH))
                    throw std::runtime_error("Cannot restore the LUT recovery backup.");
            }
        }
        e.deleted=remove;
    }
    void deleteSelected(){
        if(!doc())return;
        auto& e=entries[selected];
        if(MessageBoxW(nullptr,L"Delete the selected LUT? Undo can restore it and its unsaved edits.",L"Color Grading Editor",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES)return;
        // A new explicit deletion starts a new recovery transaction. An
        // earlier undone deletion is on the redo branch and will be dropped.
        e.deletedBackup.clear();
        applyDeletion(e,true);
        history.push({Action::Kind::deletion,e.id,{},{}});
        selected=-1;invalidate();
    }
    void undoRedo(bool redo){
        if(redo?!history.canRedo():!history.canUndo())return;
        Action a=redo?history.redoAction():history.undoAction();
        int i=findId(a.id);if(i<0)throw std::runtime_error("History entry is no longer available.");
        auto& e=entries[i];
        if(a.kind==Action::Kind::deletion){
            applyDeletion(e,redo);
            selected=redo?-1:i;
        }else{
            if(e.deleted||!e.doc)throw std::runtime_error("Cannot edit a deleted LUT.");
            e.doc->restore(redo?a.after:a.before);selected=i;
        }
        if(redo)history.didRedo();else history.didUndo();
        invalidate();
    }
    void save(bool as){
        auto* d=doc();if(!d)return;
        auto dest=entries[selected].path;
        if(as||dest.empty())dest=pickFile(lutFilter,true,folder);
        if(dest.empty())return;
        if(dest.extension().empty())dest+=L".lut";
        if(!lutFile(dest))throw std::runtime_error("Use a .lut or .png filename.");
        int existing=find(dest);
        if(existing>=0&&existing!=selected&&(entries[existing].doc||entries[existing].deleted))throw std::runtime_error("That LUT is already open or reserved for undo. Choose another filename.");
        auto value=d->baked();writeAtomic(dest,png(value,d->bits));
        if(as&&!entries[selected].path.empty()&&!samePath(dest,entries[selected].path)){
            // Save As creates a clean copy; original working edits survive.
            Document copy=*d;copy.accept(std::move(value));
            if(existing<0){append({dest,dest.filename().u8string(),std::move(copy)});selected=int(entries.size())-1;}
            else {entries[existing].doc=std::move(copy);selected=existing;}
        }else{
            history.forget(entries[selected].id);
            entries[selected].deletedBackup.clear();
            d->accept(std::move(value));entries[selected].path=dest;entries[selected].title=dest.filename().u8string();
            if(existing>=0&&existing!=selected){entries.erase(entries.begin()+existing);if(existing<selected)--selected;}
        }
        invalidate();
    }
    void discard(bool reload){
        auto* d=doc();if(!d)return;
        if(d->dirty&&MessageBoxW(nullptr,L"Discard the selected LUT's unsaved edits?",L"Color Grading Editor",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)!=IDYES)return;
        auto id=entries[selected].id;
        if(reload&&!entries[selected].path.empty()){auto next=loadDoc(entries[selected].path);history.forget(id);*d=std::move(next);}
        else {auto before=d->state();d->revert();if(entries[selected].path.empty())d->dirty=true;record(std::move(before),*d,id); }
        invalidate();
    }
    template<class F> void attempt(F f){try{f();error.clear();}catch(std::exception const& e){error=e.what();}}
    void menu(GLFWwindow* window){
        if(ImGui::BeginMenuBar()){
            if(ImGui::BeginMenu("File")){
                if(ImGui::MenuItem("Open working directory...","Ctrl+O"))attempt([&]{chooseFolder();});
                if(ImGui::BeginMenu("Open Recent",!recent.empty())){
                    for(size_t i=0;i<recent.size();++i){auto p=recent[i].folder;ImGui::PushID(int(i));bool chosen=ImGui::MenuItem(p.u8string().c_str());ImGui::PopID();if(chosen){attempt([&]{setFolder(p);});break;}}
                    ImGui::Separator();if(ImGui::MenuItem("Clear recent"))attempt([&]{recent.clear();persistRecent();});
                    ImGui::EndMenu();
                }
                if(ImGui::MenuItem("Refresh directory",nullptr,false,!folder.empty()))attempt([&]{scan();scanShots();});
                ImGui::Separator();
                if(ImGui::MenuItem("New LUT","Ctrl+N"))attempt([&]{newLut();});
                if(ImGui::MenuItem("Save","Ctrl+S",false,doc()!=nullptr))attempt([&]{save(false);});
                if(ImGui::MenuItem("Save As...","Ctrl+Shift+S",false,doc()!=nullptr))attempt([&]{save(true);});
                if(ImGui::MenuItem("Revert from disk",nullptr,false,doc()&&!entries[selected].path.empty()))attempt([&]{discard(true);});
                if(ImGui::MenuItem("Discard adjustments",nullptr,false,doc()!=nullptr))attempt([&]{discard(false);});
                if(ImGui::MenuItem("Delete LUT",nullptr,false,doc()!=nullptr))attempt([&]{deleteSelected();});
                ImGui::Separator();
                if(ImGui::MenuItem("Export identity LUT..."))attempt([&]{auto p=pickFile(lutFilter,true,folder);if(!p.empty()){if(find(p)>=0)throw std::runtime_error("Choose a filename not already in the working set.");auto* d=doc();writeAtomic(p,png(identity(d?d->resolution:32),d?d->bits:16));scan();}});
                if(ImGui::MenuItem("Exit"))glfwSetWindowShouldClose(window,1);
                ImGui::EndMenu();
            }
            if(ImGui::BeginMenu("Edit")){
                if(ImGui::MenuItem("Undo","Ctrl+Z",false,history.canUndo()))attempt([&]{undoRedo(false);});
                if(ImGui::MenuItem("Redo","Ctrl+Y / Ctrl+Shift+Z",false,history.canRedo()))attempt([&]{undoRedo(true);});
                ImGui::EndMenu();
            }
            if(ImGui::BeginMenu("Preview")){
                if(ImGui::MenuItem("Choose preview folder..."))attempt([&]{choosePreview();});
                if(ImGui::MenuItem("Refresh screenshots"))attempt([&]{scanShots();});
                ImGui::EndMenu();
            }
            ImGui::EndMenuBar();
        }
        auto& io=ImGui::GetIO();
        if(io.KeyCtrl&&!io.WantTextInput){
            if(ImGui::IsKeyPressed(ImGuiKey_N,false))attempt([&]{newLut();});
            if(ImGui::IsKeyPressed(ImGuiKey_O,false))attempt([&]{chooseFolder();});
            if(ImGui::IsKeyPressed(ImGuiKey_Z,false))attempt([&]{undoRedo(io.KeyShift);});
            if(ImGui::IsKeyPressed(ImGuiKey_Y,false))attempt([&]{undoRedo(true);});
            if(ImGui::IsKeyPressed(ImGuiKey_S,false))attempt([&]{save(io.KeyShift);});
        }
    }
    void list(){
        if(ImGui::BeginTabBar("Browser")){
            if(ImGui::BeginTabItem("LUTs")){
                if(ImGui::Button("Working directory..."))attempt([&]{chooseFolder();});
                ImGui::SameLine();if(ImGui::Button("Refresh"))attempt([&]{scan();});
                ImGui::TextWrapped("%s",folder.empty()?"No working directory":folder.u8string().c_str());
                ImGui::Separator();
                if(ImGui::Button("New LUT"))attempt([&]{newLut();});
                ImGui::SameLine();
                ImGui::BeginDisabled(!doc());if(ImGui::Button("Delete"))attempt([&]{deleteSelected();});ImGui::EndDisabled();
                // Only the file rows scroll; keep tabs, directory and actions fixed.
                ImGui::BeginChild("LUT rows",ImVec2(0,0));
                for(int i=0;i<int(entries.size());++i){
                    auto const& e=entries[i];if(e.deleted)continue;
                    bool outside=!e.path.empty()&&!samePath(e.path.parent_path(),folder);
                    std::string label=e.title+(e.doc&&e.doc->dirty?" *":"")+(outside?" [open]":"");
                    ImGui::PushID(i);
                    if(ImGui::Selectable(label.c_str(),selected==i))attempt([&]{select(i);});
                    if(ImGui::IsItemHovered()&&!e.path.empty())ImGui::SetTooltip("%s",e.path.u8string().c_str());
                    ImGui::PopID();
                }
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            if(ImGui::BeginTabItem("Screenshots")){
                if(ImGui::Button("Preview folder..."))attempt([&]{choosePreview();});
                ImGui::SameLine();if(ImGui::Button("Refresh"))attempt([&]{scanShots();});
                ImGui::TextWrapped("%s",previewFolder.empty()?"No preview directory":previewFolder.u8string().c_str());
                std::error_code previewError;
                if(!previewFolder.empty()&&!fs::exists(previewFolder,previewError)&&!previewError){
                    if(ImGui::Button("Create preview folder"))attempt([&]{fs::create_directories(previewFolder);scanShots();});
                }
                ImGui::Separator();
                ImGui::BeginChild("Screenshot rows",ImVec2(0,0));
                for(size_t i=0;i<shots.size();++i){
                    ImGui::PushID(int(i));auto const& p=shots[i];
                    if(ImGui::Selectable(p.filename().u8string().c_str(),samePath(p,shotPath)))attempt([&]{loadShot(p);});
                    ImGui::PopID();
                }
                if(shots.empty())ImGui::TextWrapped("Add screenshots to this folder, then Refresh.");
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
    }
    void controls(){
        ImGui::TextUnformatted("Color controls");
        auto* d=doc();
        if(!d){ImGui::TextWrapped("Select a LUT or create a new one.");return;}
        auto before=d->state();auto id=entries[selected].id;
        bool change=false;auto& a=d->adjustments;
        if(ImGui::Button("Save")){attempt([&]{save(false);});return;}
        ImGui::SameLine();if(ImGui::Button("Save As")){attempt([&]{save(true);});return;}
        ImGui::SameLine();if(ImGui::Button("Discard")){attempt([&]{discard(false);});return;}
        ImGui::TextWrapped("%s%s",entries[selected].title.c_str(),d->dirty?" (unsaved)":"");
        if(ImGui::Button("Reset adjustments")){a={};change=true;}
        if(ImGui::CollapsingHeader("Basic",ImGuiTreeNodeFlags_DefaultOpen)){
            change|=field("Brightness",a.brightness,-.5f,.5f,0);
            change|=field("Contrast",a.contrast,0,2,1);
            change|=field("Saturation",a.saturation,0,2,1);
            change|=field("Vibrance",a.vibrance,-1,1,0);
            change|=field("Temperature",a.temperature,-1,1,0);
            change|=field("Tint",a.tint,-1,1,0);
        }
        if(ImGui::CollapsingHeader("Lift / Gamma / Gain")){
            char const* names[]={"Red","Green","Blue"};
            for(int k=0;k<3;++k){
                ImGui::PushID(k);ImGui::TextUnformatted(names[k]);
                change|=field("Lift",a.lift[k],-.5f,.5f,0);
                change|=field("Gamma",a.gamma[k],.1f,3,1);
                change|=field("Gain",a.gain[k],0,2,1);ImGui::PopID();
            }
        }
        if(ImGui::CollapsingHeader("Curves",ImGuiTreeNodeFlags_DefaultOpen)){
            char const* names[]={"RGB","R","G","B"};
            for(int k=0;k<4;++k){if(k)ImGui::SameLine();if(ImGui::RadioButton(names[k],channel==k)){channel=k;drag=-1;}}
            change|=curveWidget(a.curves[channel],channel,drag);
            ImGui::TextWrapped("Click to add / drag points; right-click to remove.");
            if(ImGui::Button("Reset curve")){a.curves[channel]={{0,0},{1,1}};change=true;}
        }
        if(ImGui::CollapsingHeader("Output",ImGuiTreeNodeFlags_DefaultOpen)){
            int n=d->resolution;
            if(ImGui::InputInt("Resolution",&n,1,8)){d->resolution=std::clamp(n,2,128);change=true;}
            if(ImGui::RadioButton("8-bit RGB",d->bits==8)){d->bits=8;change=true;}
            ImGui::SameLine();if(ImGui::RadioButton("16-bit RGB",d->bits==16)){d->bits=16;change=true;}
            ImGui::Text("%d x %d PNG",d->resolution*d->resolution,d->resolution);
        }
        bool active=ImGui::IsAnyItemActive();
        if(change){d->dirty=true;record(std::move(before),*d,id,gestureId==id);bakePending=previewPending=true;}
        gestureId=active&&(change||gestureId==id)?id:0;
    }
    void center(){
        if(!shotPath.empty())ImGui::TextUnformatted(shotPath.filename().u8string().c_str());
        else ImGui::TextUnformatted("Choose a screenshot from the Screenshots tab.");
        if(!shots.empty()){
            int index=-1;for(int i=0;i<int(shots.size());++i)if(samePath(shots[i],shotPath)){index=i;break;}
            ImGui::SameLine();ImGui::BeginDisabled(index<=0);
            if(ImGui::Button("< Previous"))attempt([&]{loadShot(shots[index-1]);});ImGui::EndDisabled();
            ImGui::SameLine();ImGui::BeginDisabled(index+1>=int(shots.size()));
            if(ImGui::Button("Next >"))attempt([&]{loadShot(shots[index+1]);});ImGui::EndDisabled();
        }
        if(ImGui::RadioButton("Original",compare==0))compare=0;ImGui::SameLine();
        if(ImGui::RadioButton("Split",compare==1))compare=1;ImGui::SameLine();
        if(ImGui::RadioButton("Graded",compare==2))compare=2;
        ImGui::SetNextItemWidth(160);
        if(ImGui::SliderFloat("Preview strength",&strength,0,1))previewPending=true;
        if(bakePending){
            // A high-resolution bake can be deferred while dragging; the
            // normal 32^3 case updates immediately with exact export math.
            if(!doc()||doc()->resolution<=64||!ImGui::IsMouseDown(ImGuiMouseButton_Left)||!currentBake){
                try{if(doc())currentBake=doc()->baked();else currentBake.reset();bakePending=false;previewPending=true;}
                catch(std::exception const& e){error=e.what();bakePending=false;}
            }
        }
        if(previewPending){preview.refresh(currentBake?&*currentBake:nullptr,strength);previewPending=false;}
        if(preview.pixels.empty()){ImGui::TextWrapped("Load an ungraded screenshot to preview the selected LUT.");return;}
        auto area=ImGui::GetContentRegionAvail();float w=std::max(1.f,area.x),h=std::max(1.f,area.y-110);
        float scale=std::min(w/preview.w,h/preview.h);w=preview.w*scale;h=preview.h*scale;
        ImVec2 p=ImGui::GetCursorScreenPos(),end(p.x+w,p.y+h);
        ImGui::InvisibleButton("##preview",ImVec2(w,h));
        auto* dl=ImGui::GetWindowDrawList();
        auto orig=(ImTextureID)(intptr_t)preview.original,graded=(ImTextureID)(intptr_t)preview.graded;
        if(compare==1&&ImGui::IsItemActive())split=unit((ImGui::GetIO().MousePos.x-p.x)/w);
        dl->AddImage(compare==2?graded:orig,p,end);
        if(compare==1){
            float x=p.x+split*w;
            dl->AddImage(graded,ImVec2(x,p.y),end,ImVec2(split,0),ImVec2(1,1));
            dl->AddLine(ImVec2(x,p.y),ImVec2(x,end.y),IM_COL32_WHITE,2);
        }
        ImGui::TextUnformatted("Graded RGB histogram");
        ImVec2 hp=ImGui::GetCursorScreenPos();float hw=std::max(1.f,ImGui::GetContentRegionAvail().x),hh=70;
        ImGui::Dummy(ImVec2(hw,hh));dl->AddRectFilled(hp,ImVec2(hp.x+hw,hp.y+hh),IM_COL32(25,27,31,255));
        unsigned peak=1;for(auto const& c:preview.hist)for(auto v:c)peak=std::max(peak,v);
        ImU32 col[]={IM_COL32(230,70,70,200),IM_COL32(70,230,90,200),IM_COL32(80,130,250,200)};
        for(int k=0;k<3;++k)for(int i=1;i<64;++i){
            auto y=[&](int j){return hp.y+hh-hh*float(preview.hist[k][j])/peak;};
            dl->AddLine(ImVec2(hp.x+hw*(i-1)/63,y(i-1)),ImVec2(hp.x+hw*i/63,y(i)),col[k],1.5f);
        }
    }
public:
    App(){readRecent();}
    bool confirmExit(){
        int dirty=0;for(auto const& e:entries)if(!e.deleted&&e.doc&&e.doc->dirty)++dirty;
        if(!dirty)return true;
        auto msg=std::to_wstring(dirty)+L" LUT(s) have unsaved changes. Exit and discard them?";
        return MessageBoxW(nullptr,msg.c_str(),L"Color Grading Editor",MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)==IDYES;
    }
    void frame(GLFWwindow* window){
        auto* vp=ImGui::GetMainViewport();ImGui::SetNextWindowPos(vp->WorkPos);ImGui::SetNextWindowSize(vp->WorkSize);
        ImGui::Begin("Color Grading Editor",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_MenuBar);
        menu(window);
        ImGui::BeginDisabled(!history.canUndo());if(ImGui::Button("Undo"))attempt([&]{undoRedo(false);});ImGui::EndDisabled();
        ImGui::SameLine();ImGui::BeginDisabled(!history.canRedo());if(ImGui::Button("Redo"))attempt([&]{undoRedo(true);});ImGui::EndDisabled();
        if(!error.empty())ImGui::TextColored(ImVec4(1,.45f,.4f,1),"%s",error.c_str());
        float w=ImGui::GetContentRegionAvail().x;
        float left=std::clamp(w*.20f,150.f,300.f),right=std::clamp(w*.29f,240.f,390.f);
        ImGui::BeginChild("LUT list",ImVec2(left,0),ImGuiChildFlags_Borders,
                          ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse);
        list();ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("Screenshot",ImVec2(std::max(100.f,w-left-right-2*ImGui::GetStyle().ItemSpacing.x),0),ImGuiChildFlags_Borders);center();ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("Adjustments",ImVec2(0,0),ImGuiChildFlags_Borders);controls();ImGui::EndChild();
        ImGui::End();
    }
};
int run(){
    if(!glfwInit())return 1;
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR,3);glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR,3);glfwWindowHint(GLFW_OPENGL_PROFILE,GLFW_OPENGL_CORE_PROFILE);
    auto* win=glfwCreateWindow(1450,850,"JKGM Color Grading Editor",nullptr,nullptr);
    if(!win){glfwTerminate();return 2;}
    glfwSetWindowSizeLimits(win,780,480,GLFW_DONT_CARE,GLFW_DONT_CARE);
    glfwMakeContextCurrent(win);glfwSwapInterval(1);
    if(!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress)){glfwDestroyWindow(win);glfwTerminate();return 3;}
    IMGUI_CHECKVERSION();ImGui::CreateContext();ImGui::GetIO().IniFilename=nullptr;ImGui::StyleColorsDark();
    ImGui_ImplGlfw_InitForOpenGL(win,true);ImGui_ImplOpenGL3_Init("#version 330 core");
    int status=0;
    try{
        App app;
        for(;;){
            glfwPollEvents();
            if(glfwWindowShouldClose(win)){if(app.confirmExit())break;glfwSetWindowShouldClose(win,0);}
            ImGui_ImplOpenGL3_NewFrame();ImGui_ImplGlfw_NewFrame();ImGui::NewFrame();
            app.frame(win);ImGui::Render();
            int w,h;glfwGetFramebufferSize(win,&w,&h);glViewport(0,0,w,h);
            glClearColor(.1f,.11f,.13f,1);glClear(GL_COLOR_BUFFER_BIT);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());glfwSwapBuffers(win);
        }
    }catch(std::exception const& e){MessageBoxA(nullptr,e.what(),"Color Grading Editor",MB_ICONERROR);status=4;}
    ImGui_ImplOpenGL3_Shutdown();ImGui_ImplGlfw_Shutdown();ImGui::DestroyContext();glfwDestroyWindow(win);glfwTerminate();return status;
}
}
int WINAPI WinMain(HINSTANCE,HINSTANCE,LPSTR,int){
    HRESULT hr=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    int result=run();if(SUCCEEDED(hr))CoUninitialize();return result;
}
