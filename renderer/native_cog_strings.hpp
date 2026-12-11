#pragma once
// JKGM(5) runtime string values. No new opcode or symbol type. Keep the
// original literal/ÜÜ/inline-string PopString behavior intact.
#include "native_cog_vm_fast_hook.hpp"
#include "cog_string_state.hpp"
#include <detours/detours.h>
#include <array>
#include <cstdio>
#include <string>
#include <unordered_set>

namespace jkgm::native_cog_strings {
namespace wire=cog_string_state;
using cog_vm_fast::patch;
inline char empty_text[1]={0};
inline std::unordered_set<std::string> pool;
inline std::unordered_set<uint32_t> pool_addresses;
inline constexpr size_t pool_limit=65536U;
inline bool pool_warned=false,wire_warned=false,installed=false;
inline uint32_t address(char const* p) noexcept {
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p));
}
inline bool owned(uint32_t p) {
    return p==address(empty_text)||pool_addresses.find(p)!=pool_addresses.end();
}
inline char const* intern(char const* text) noexcept {
    if(!text || !*text)return empty_text;
    try {
        std::string key(text);
        if(key.size()>wire::max_chars)key.resize(wire::max_chars);
        auto it=pool.find(key);
        if(it==pool.end()) {
            if(pool.size()>=pool_limit) {
                if(!pool_warned) {
                    pool_warned=true;
                    LOG_WARNING("COG runtime string pool exhausted; returning empty string");
                }
                return empty_text;
            }
            it=pool.insert(std::move(key)).first;
        }
        // unordered_set nodes keep their string addresses across rehashes.
        // Runtime COG symbol tables are shallow copies and do not free these.
        pool_addresses.insert(address(it->c_str()));
        return it->c_str();
    } catch(...) {return empty_text;}
}
inline char const* snapshot(wchar_t const* wide) noexcept {
    static_assert(sizeof(wchar_t)==2,"JKGM uses 16-bit wide strings");
    char text[wire::max_chars+1U]{};
    if(wide)for(size_t i=0;i<wire::max_chars && wide[i];++i) {
        uint16_t const ch=static_cast<uint16_t>(wide[i]);
        text[i]=ch<=255U?static_cast<char>(ch):'?'; // native 0x42f580 policy
    }
    return intern(text);
}
struct value {uint32_t type,bits,extra1,extra2;};
static_assert(sizeof(value)==16,"native COG stack value");
using push_fn=void(__cdecl*)(void*,value const*);
using pop_int_fn=int(__cdecl*)(void*);
using pop_string_fn=char const*(__cdecl*)(void*);
using lookup_fn=wchar_t const*(__cdecl*)(void const*,char const*);
using fallback_fn=wchar_t const*(__cdecl*)(char const*);
using cog_by_id_fn=void*(__cdecl*)(int);
using restore_fn=int(__cdecl*)(void*);
using send_fn=int(__cdecl*)(void*,int,int,int);
inline pop_string_fn real_pop=reinterpret_cast<pop_string_fn>(0x004e34f0U);
inline restore_fn real_restore=reinterpret_cast<restore_fn>(0x004fcb30U);
inline void push(void* ctx,char const* text) {
    value const v{4U,address(text),0U,0U};
    reinterpret_cast<push_fn>(0x004e3560U)(ctx,&v);
}
inline void __cdecl get_concat(void* ctx) {
    push(ctx,snapshot(reinterpret_cast<wchar_t const*>(0x00553fc8U)));
}
inline void __cdecl get_uni(void* ctx) {
    int const id=reinterpret_cast<pop_int_fn>(0x004e2850U)(ctx);
    char key[32]{};
    std::snprintf(key,sizeof(key),"COG_%05d",id);
    auto const* text=reinterpret_cast<lookup_fn>(0x00436270U)(
        reinterpret_cast<void const*>(0x00553fb0U),key);
    if(!text)text=reinterpret_cast<fallback_fn>(0x0040b6e0U)(key);
    push(ctx,snapshot(text));
}
inline char const* __cdecl pop_string(void* ctx) {
    if(ctx) {
        auto* p=static_cast<uint8_t*>(ctx);
        uint32_t const depth=wire::read32(p+0x498U);
        if(depth>0U && depth<=64U) {
            auto const* top=p+0x98U+size_t(depth-1U)*16U;
            if(wire::read32(top)==4U && owned(wire::read32(top+4U))) {
                wire::write32(p+0x498U,depth-1U);
                return reinterpret_cast<char const*>(uintptr_t(wire::read32(top+4U)));
            }
        }
    }
    return real_pop(ctx);
}
// Native COG state serialization writes type-4 addresses but its restore
// routine skips them. Extend only messages containing pooled strings;
// the native save writer and reliable packet both honor payload length.
struct state_view {
    uint8_t* msg=nullptr;
    uint8_t* payload=nullptr;
    uint8_t* records=nullptr;
    uint32_t count=0;
    size_t size=0;
    wire::layout layout{};
};
inline bool inspect(void* msg,state_view &v) {
    if(!msg)return false;
    v.msg=static_cast<uint8_t*>(msg);
    v.size=wire::read32(v.msg+0x20U);
    if(v.size<12U || v.size>wire::capacity)return false;
    v.payload=v.msg+0x28U;
    int const id=static_cast<int>(wire::read32(v.payload));
    auto* ctx=static_cast<uint8_t*>(reinterpret_cast<cog_by_id_fn>(0x004dfbc0U)(id));
    if(!ctx)return false;
    auto* table=*reinterpret_cast<uint8_t**>(ctx+0x94U);
    if(!table)return false;
    v.count=wire::read32(table+8U);
    v.records=*reinterpret_cast<uint8_t**>(table);
    return (!v.count || v.records)&&wire::inspect(v.payload,v.size,v.count,v.layout);
}
inline int __cdecl send_state(void* msg,int recipient,int flags,int reliable) {
    state_view v{};
    if(inspect(msg,v)) {
        // The original payload stays unchanged except for pooled string
        // addresses. Reuse offsets when several symbols share a snapshot.
        struct saved {uint32_t pointer,encoded;};
        std::array<saved,256> memo{};
        size_t memo_count=0,pos=v.layout.values;
        for(uint32_t i=0;i<v.count;++i) {
            uint8_t const type=v.payload[v.layout.types+i];
            if(type==4U) {
                uint32_t const ptr=wire::read32(v.payload+pos);
                if(owned(ptr)) {
                    uint32_t encoded=wire::tag;
                    size_t j=0;
                    for(;j<memo_count;++j)if(memo[j].pointer==ptr)break;
                    if(j<memo_count)encoded=memo[j].encoded;
                    else {
                        auto const* text=reinterpret_cast<char const*>(uintptr_t(ptr));
                        size_t const length=std::strlen(text);
                        encoded=wire::append(v.payload,v.size,text,length);
                        memo[memo_count++]={ptr,encoded};
                        if(length && encoded==wire::tag && !wire_warned) {
                            wire_warned=true;
                            LOG_WARNING("COG string state exceeds native 2048-byte payload; excess strings restore empty");
                        }
                    }
                    wire::write32(v.payload+pos,encoded);
                }
            }
            pos+=type==5U?12U:4U;
        }
        wire::write32(v.msg+0x20U,static_cast<uint32_t>(v.size));
    }
    return reinterpret_cast<send_fn>(0x004e1ba0U)(msg,recipient,flags,reliable);
}
inline int __cdecl restore_state(void* msg) {
    state_view v{};
    bool const valid=inspect(msg,v);
    int const result=real_restore(msg);
    if(result && valid) {
        size_t pos=v.layout.values;
        for(uint32_t i=0;i<v.count;++i) {
            uint8_t const type=v.payload[v.layout.types+i];
            if(type==4U) {
                uint32_t const data=wire::read32(v.payload+pos);
                if(auto const* text=wire::decode(v.payload,v.size,v.layout.end,data)) {
                    auto const* stable=intern(text);
                    auto* symbol=v.records+size_t(i)*28U+4U;
                    wire::write32(symbol,4U);
                    wire::write32(symbol+4U,address(stable));
                    wire::write32(symbol+8U,0U);
                    wire::write32(symbol+12U,0U);
                }
            }
            pos+=type==5U?12U:4U;
        }
    }
    return result;
}
inline patch<5> send_call{0x004fcb1fU,{0xe8,0x7c,0x50,0xfe,0xff}};
inline bool available() noexcept {return installed;}
inline void uninstall() {
    send_call.uninstall();
    if(!installed)return;
    if(DetourTransactionBegin()!=NO_ERROR)return;
    DetourUpdateThread(GetCurrentThread());
    if(DetourDetach(&(PVOID&)real_pop,pop_string)!=NO_ERROR ||
       DetourDetach(&(PVOID&)real_restore,restore_state)!=NO_ERROR) {
        DetourTransactionAbort();return;
    }
    if(DetourTransactionCommit()==NO_ERROR)installed=false;
}
inline void install() {
    if(installed)return;
    patch<9> const pop{0x004e34f0U,{0x8b,0x4c,0x24,0x04,0xba,0x98,0x04,0x00,0x00}};
    patch<8> const push_check{0x004e3560U,{0x56,0x8b,0x74,0x24,0x08,0x83,0xbe,0x98}};
    patch<8> const integer{0x004e2850U,{0x55,0x8b,0xec,0x83,0xec,0x10,0x8b,0x4d}};
    patch<9> const lookup{0x00436270U,{0x8b,0x44,0x24,0x04,0x83,0x38,0x00,0x74,0x19}};
    patch<11> const fallback{0x0040b6e0U,{0x56,0x8b,0x74,0x24,0x08,0x56,0x68,0xd0,0x40,0x55,0x00}};
    patch<8> const restore{0x004fcb30U,{0x8b,0x44,0x24,0x04,0x56,0x8d,0x70,0x28}};
    patch<10> const resolver{0x004dfbc0U,{0x8b,0x44,0x24,0x04,0x8b,0x0d,0x10,0x3a,0x83,0x00}};
    patch<8> const sender{0x004e1ba0U,{0x51,0xa1,0xb8,0x7e,0x84,0x00,0x53,0x8b}};
    if(reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))!=0x00400000U ||
       !pop.matches(pop.original)||!push_check.matches(push_check.original)||
       !integer.matches(integer.original)||!lookup.matches(lookup.original)||
       !fallback.matches(fallback.original)||!restore.matches(restore.original)||
       !resolver.matches(resolver.original)||!sender.matches(sender.original)||
       !send_call.matches(send_call.original)) {
        LOG_WARNING("COG runtime strings disabled: native signatures mismatch");
        return;
    }
    if(DetourTransactionBegin()!=NO_ERROR)return;
    DetourUpdateThread(GetCurrentThread());
    if(DetourAttach(&(PVOID&)real_pop,pop_string)!=NO_ERROR ||
       DetourAttach(&(PVOID&)real_restore,restore_state)!=NO_ERROR) {
        DetourTransactionAbort();
        LOG_WARNING("COG runtime string detours failed");
        return;
    }
    if(DetourTransactionCommit()!=NO_ERROR)return;
    installed=true;
    send_call.replacement=send_call.original;
    uint32_t const relative=uint32_t(reinterpret_cast<uintptr_t>(&send_state)-(send_call.address+5U));
    std::memcpy(send_call.replacement.data()+1,&relative,4);
    if(!send_call.install()) {
        uninstall();
        LOG_WARNING("COG runtime string state patch failed");
        return;
    }
    LOG_INFO("COG runtime strings enabled: jkGetConcatString, GetUniString; max_chars=",
             wire::max_chars," pool_limit=",pool_limit," state_capacity=",wire::capacity);
}
}
