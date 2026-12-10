#pragma once
// ImGui's default writer drops unknown sections. Each tool replaces only
// its own sections, merging against the latest disk file under a lock.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>

namespace shared_ini {
namespace fs=std::filesystem;
inline constexpr std::string_view gradingType="JkGfxModColorGradingEditor";
inline bool materialOwns(std::string_view type){
    return type=="Window"||type=="Table"||type=="Docking"||type=="JkGfxModEditor";
}
inline bool gradingOwns(std::string_view type){return type==gradingType;}
inline std::string_view sectionType(std::string_view line){
    if(!line.empty()&&line.back()=='\r')line.remove_suffix(1);
    if(line.size()<2||line.front()!='['||line.back()!=']')return {};
    auto end=line.find(']');
    if(end<=1||end==std::string_view::npos)return {};
    return line.substr(1,end-1);
}
template<class Owns>
inline std::string filter(std::string_view input,Owns owns,bool keepOwned){
    std::string out;
    bool keep=!keepOwned;
    for(size_t pos=0;pos<input.size();){
        auto end=input.find('\n',pos);
        if(end==std::string_view::npos)end=input.size();
        auto type=sectionType(input.substr(pos,end-pos));
        if(!type.empty())keep=owns(type)==keepOwned;
        size_t next=end<input.size()?end+1:end;
        if(keep)out.append(input.data()+pos,next-pos);
        pos=next;
    }
    return out;
}
template<class Owns>
inline std::string merge(std::string_view disk,std::string_view replacement,Owns owns){
    auto result=filter(disk,owns,false);
    auto sections=filter(replacement,owns,true);
    if(!sections.empty()){
        if(!result.empty()&&result.back()!='\n')result+='\n';
        result+=sections;
    }
    return result;
}
inline std::string read(fs::path const& path){
    std::error_code ec;
    bool exists=fs::exists(path,ec);
    if(ec)throw std::runtime_error("Cannot inspect shared imgui.ini.");
    if(!exists)return {};
    std::ifstream file(path,std::ios::binary);
    if(!file)throw std::runtime_error("Cannot open shared imgui.ini.");
    std::string value((std::istreambuf_iterator<char>(file)),{});
    if(file.bad())throw std::runtime_error("Cannot read shared imgui.ini.");
    return value;
}
class Lock {
    HANDLE handle=INVALID_HANDLE_VALUE;
public:
    explicit Lock(fs::path path){
        path+=L".lock";
        for(int i=0;i<100;++i){
            handle=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE|DELETE,0,
                               nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
            if(handle!=INVALID_HANDLE_VALUE)return;
            DWORD error=GetLastError();
            if(error!=ERROR_SHARING_VIOLATION&&error!=ERROR_ACCESS_DENIED&&error!=ERROR_LOCK_VIOLATION)break;
            Sleep(20);
        }
        throw std::runtime_error("Cannot lock shared imgui.ini.");
    }
    Lock(Lock const&)=delete;
    Lock& operator=(Lock const&)=delete;
    ~Lock(){if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);}
};
template<class Owns>
inline void save(fs::path const& path,std::string_view replacement,Owns owns){
    Lock lock(path);
    std::string merged=merge(read(path),replacement,owns);
    fs::path tmp=path;
    tmp+=L".tmp."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(GetTickCount64());
    try{
        std::ofstream file(tmp,std::ios::binary|std::ios::trunc);
        if(!file||!file.write(merged.data(),std::streamsize(merged.size())))
            throw std::runtime_error("Cannot write shared imgui.ini.");
        file.close();
        if(!file)throw std::runtime_error("Cannot finish shared imgui.ini.");
        if(!MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("Cannot replace shared imgui.ini.");
    }catch(...){std::error_code ec;fs::remove(tmp,ec);throw;}
}
}
