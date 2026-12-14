#pragma once
// Audio backend and native sound-slot inventory; no COM calls or audio hooks.
#include <Windows.h>
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <sstream>
#include <string>

namespace jkgm {
class audio_module_probe {
    DWORD last_sample_=0;
    bool sampled_=false;
    std::string previous_;

    static bool readable(uintptr_t address,size_t length)
    {
        MEMORY_BASIC_INFORMATION mbi{};
        if(VirtualQuery(reinterpret_cast<void const *>(address),&mbi,
                        sizeof(mbi))!=sizeof(mbi))return false;
        if(mbi.State!=MEM_COMMIT ||
           (mbi.Protect&(PAGE_GUARD|PAGE_NOACCESS))!=0)return false;
        DWORD const protection=mbi.Protect&0xffU;
        if(protection!=PAGE_READONLY && protection!=PAGE_READWRITE &&
           protection!=PAGE_WRITECOPY && protection!=PAGE_EXECUTE_READ &&
           protection!=PAGE_EXECUTE_READWRITE &&
           protection!=PAGE_EXECUTE_WRITECOPY)return false;
        uintptr_t const base=reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        if(address<base || length>mbi.RegionSize)return false;
        return address-base<=mbi.RegionSize-length;
    }

    static std::string engine_a3d_snapshot()
    {
        // Audited jkgm(5).exe, with fixed image base 0x00400000:
        // 0x437140 - sound-device initializer
        // 0x563744 - sound-device COM interface (A3D or DS fallback)
        // 0x563754 - engine's A3D-path indicator
        // 0x563758 - A3D-only secondary COM interface
        // 0x56375c - primary sound-buffer interface
        // 0x563760 - DirectSound3D listener interface
        // These pointers are NOT proof of hardware A3D or HRTF.
        constexpr uintptr_t signature_address=0x00437140U;
        constexpr std::array<uint8_t,10> signature{{
            0x33,0xc0,0x39,0x05,0x44,0x37,0x56,0x00,0x74,0x09
        }};
        constexpr uintptr_t state_address=0x00563744U;
        constexpr size_t state_bytes=0x20U;
        if(reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr))!=
               0x00400000U ||
           !readable(signature_address,signature.size()) ||
           !readable(state_address,state_bytes) ||
           std::memcmp(reinterpret_cast<void const *>(signature_address),
                       signature.data(),signature.size())!=0)
            return "A3D engine state: unsupported executable/signature";

        auto read32=[](uintptr_t address)->uint32_t {
            uint32_t value=0;
            std::memcpy(&value,reinterpret_cast<void const *>(address),
                        sizeof(value));
            return value;
        };
        uint32_t const device=read32(0x00563744U);
        uint32_t const flag=read32(0x00563754U);
        uint32_t const secondary=read32(0x00563758U);
        uint32_t const primary=read32(0x0056375cU);
        uint32_t const listener=read32(0x00563760U);
        std::ostringstream report;
        report<<std::hex
              <<"A3D engine state: sound_device=0x"<<device
              <<" a3d_path_flag="<<std::dec<<flag<<std::hex
              <<" a3d_secondary=0x"<<secondary
              <<" primary_buffer=0x"<<primary
              <<" ds3d_listener=0x"<<listener;


        // Audited JKGM sound slot array (0x4DB43B and 0x4DC98E):
        // 32 records, stride 0x5C; +0 is IDirectSoundBuffer,
        // +4 is IDirectSound3DBuffer, +8 is the engine sound descriptor.
        // Count live source interfaces without invoking any COM methods.
        constexpr uintptr_t slot_init=0x004DB43BU;
        constexpr std::array<uint8_t,5> slot_init_signature{{
            0xbf,0x30,0x60,0x83,0x00
        }};
        constexpr uintptr_t slot_advance=0x004DC98EU;
        constexpr std::array<uint8_t,3> slot_advance_signature{{
            0x83,0xc6,0x5c
        }};
        if(readable(slot_init,slot_init_signature.size()) &&
           readable(slot_advance,slot_advance_signature.size()) &&
           std::memcmp(reinterpret_cast<void const *>(slot_init),
                       slot_init_signature.data(),
                       slot_init_signature.size())==0 &&
           std::memcmp(reinterpret_cast<void const *>(slot_advance),
                       slot_advance_signature.data(),
                       slot_advance_signature.size())==0 &&
           readable(0x0083602CU,sizeof(uint32_t))) {
            uint32_t const slot_count=read32(0x0083602CU);
            if(slot_count<=32U) {
                unsigned allocated=0,live=0,spatial=0;
                for(uint32_t i=0;i<slot_count;++i) {
                    uintptr_t const slot=0x00836030U+uintptr_t(i)*0x5CU;
                    if(!readable(slot,3U*sizeof(uint32_t)))break;
                    uint32_t const buffer=read32(slot);
                    uint32_t const spatial_iface=read32(slot+4U);
                    uint32_t const sound=read32(slot+8U);
                    if(sound)++allocated;
                    if(!sound || !buffer)continue;
                    ++live;
                    if(!spatial_iface)continue;
                    ++spatial;
                }
                report<<std::dec
                      <<" allocated_sounds="<<allocated
                      <<" live_sound_buffers="<<live
                      <<" live_ds3d_sources="<<spatial
                      <<std::hex;
            } else {
                report<<" source_pool=invalid-count";
            }
        } else {
            report<<" source_pool=signature-unverified";
        }
        return report.str();
    }

public:
    std::optional<std::string> poll()
    {
        DWORD const now=GetTickCount();
        if(sampled_ && DWORD(now-last_sample_)<1500U)return std::nullopt;
        last_sample_=now;
        constexpr std::array<char const *,7> names{{
            "dsound.dll","a3d.dll","a3dapi.dll","a3dsnd.dll",
            "dsoal-aldrv.dll","openal32.dll","winmm.dll"
        }};
        std::ostringstream current;
        bool any=false;
        for(auto const *name:names) {
            HMODULE const dll=GetModuleHandleA(name);
            if(!dll)continue;
            any=true;
            char location[MAX_PATH]{};
            DWORD const length=GetModuleFileNameA(dll,location,MAX_PATH);
            current<<name<<"=[";
            if(length>0 && length<MAX_PATH)current<<location;
            else current<<"<path unavailable>";
            current<<"] ";
            if(std::strcmp(name,"dsound.dll")==0)
                current<<"DirectSoundCreate_export="
                       <<(GetProcAddress(dll,"DirectSoundCreate")?1:0)<<" ";
            if(std::strcmp(name,"a3d.dll")==0)
                current<<"DllGetClassObject_export="
                       <<(GetProcAddress(dll,"DllGetClassObject")?1:0)<<" ";
        }
        if(!any)current<<"none ";
        current<<engine_a3d_snapshot();
        std::string const value=current.str();
        bool const changed=!sampled_ || value!=previous_;
        sampled_=true;
        if(!changed)return std::nullopt;
        previous_=value;
        return value;
    }
};
}
