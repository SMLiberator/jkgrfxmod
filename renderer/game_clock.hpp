#pragma once
// Two deliberately separate time domains. World/COG effects use elapsed JK
// simulation time; presentation, GPU work and profiling use monotonic wall time.
// Portable policy and audited native layout, independently testable without JK.
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>

namespace jkgm {

inline std::chrono::steady_clock::time_point renderer_clock_epoch()
{
    static auto const start=std::chrono::steady_clock::now();
    return start;
}
inline double renderer_clock_now()
{
    auto const epoch=renderer_clock_epoch();
    return std::chrono::duration<double>(
        std::chrono::steady_clock::now()-epoch).count();
}
inline uint64_t renderer_clock_milliseconds()
{
    auto const epoch=renderer_clock_epoch();
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now()-epoch).count());
}

// A DLL-lifetime monotonic timeline in simulation milliseconds. JK's actual
// GetGameTime value can jump during a restore or be reset on world startup;
// it is also temporarily advanced/restored inside the substep loop. Only
// the outer native time tick contributes to this timeline, not those writes.
// No native state is modified and no wall-time delta is added while paused.
class game_clock_timeline {
    std::atomic<uint64_t> elapsed_ms_{0};
    std::atomic<bool> native_{false};
public:
    // Activate only during initialization, after the verified detour is
    // committed and before any level COG effects can begin.
    void enable_native()
    {
        elapsed_ms_.store(0,std::memory_order_relaxed);
        native_.store(true,std::memory_order_release);
    }
    bool uses_native() const {return native_.load(std::memory_order_acquire);}
    uint64_t elapsed_ms() const {return elapsed_ms_.load(std::memory_order_relaxed);}
    bool advance_native_tick(uint32_t delta_ms)
    {
        // These are the clamp bounds of the audited sithTime tick routine.
        if(!uses_native() || delta_ms<1U || delta_ms>500U)return false;
        elapsed_ms_.fetch_add(delta_ms,std::memory_order_relaxed);
        return true;
    }
};
inline game_clock_timeline &get_game_clock_timeline()
{
    static game_clock_timeline clock;
    return clock;
}
inline double game_clock_now()
{
    auto const &clock=get_game_clock_timeline();
    return clock.uses_native()?static_cast<double>(clock.elapsed_ms())*.001:
                               renderer_clock_now();
}
inline uint64_t game_clock_milliseconds()
{
    auto const &clock=get_game_clock_timeline();
    return clock.uses_native()?clock.elapsed_ms():renderer_clock_milliseconds();
}
// Existing SPR/Thing/spotlight registries use rollover-safe 32-bit deltas.
inline uint32_t game_clock_ms()
{
    return static_cast<uint32_t>(game_clock_milliseconds());
}
// Compatibility for existing animated-effect callers. New code should name
// the intended domain explicitly.
inline double effect_clock_now() {return game_clock_now();}

namespace native_game_clock {
    // Audited in the supplied patched jkgm(5).exe, not OpenJKDF2 offsets.
    // 4dd8d0 executes once per outer simulation update. It writes the
    // clamped delta at 836c50 and adds it to GetGameTime at 836c5c.
    // 4dda88 temporarily advances the clock during substeps; do not hook it.
    constexpr uintptr_t tick_address=0x004dd8d0U;
    constexpr uintptr_t delta_address=0x00836c50U;
    constexpr uintptr_t time_address=0x00836c5cU;
    constexpr uint8_t tick_entry[]={0x55,0x8b,0xec,0x6a,0x00,0x50,
        0xe8,0xc5,0xec,0xf4,0xff};
    constexpr uint8_t clock_write[]={0x89,0x0d,0x50,0x6c,0x83,0x00,
        0x89,0x4d,0xf8,0xdf,0x6d,0xf8,0xa1,0x5c,0x6c,0x83,0x00,
        0x03,0xc1,0xd8,0x0d,0x98,0x2f,0x52,0x00,0x89,0x45,0xf8,
        0xa3,0x5c,0x6c,0x83,0x00};
    constexpr uint8_t get_game_time[]={0xa1,0x5c,0x6c,0x83,0x00};
    constexpr uint8_t normal_caller[]={0xe8,0x75,0x8a,0x01,0x00};
    constexpr uint8_t alternate_caller[]={0xe8,0xcc,0x8a,0x01,0x00};
    template<class Read>
    bool verified(Read const &read,uintptr_t base)
    {
        if(base!=0x00400000U)return false;
        auto const matches=[&](uintptr_t address,auto const &expected) {
            uint8_t actual[sizeof(expected)]{};
            return read(address,actual,sizeof(actual)) &&
                std::memcmp(actual,expected,sizeof(actual))==0;
        };
        uint32_t delta=0,time=0;
        return matches(tick_address,tick_entry) &&
            matches(0x004dd931U,clock_write) &&
            matches(0x00506c60U,get_game_time) &&
            matches(0x004c4e56U,normal_caller) &&
            matches(0x004c4dffU,alternate_caller) &&
            read(delta_address,&delta,sizeof(delta)) &&
            read(time_address,&time,sizeof(time));
    }
}
} // namespace jkgm
