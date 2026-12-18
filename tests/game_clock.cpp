#include "renderer/game_clock.hpp"
#include "renderer/animated.hpp"
#include "renderer/runtime_material.hpp"
#include "renderer/sprite_instance_info.hpp"
#include "renderer/thing_light_rgb.hpp"
#include <cassert>
#include <cmath>
#include <thread>

int main()
{
    using namespace jkgm;
    using namespace jkgm::native_game_clock;
    auto const eq=[](double a,double b){return std::fabs(a-b)<1e-6;};

    // Signature validation must reject unknown executables, even when
    // the data locations themselves happen to be readable.
    uintptr_t bad_address=0U;
    uintptr_t unreadable_address=0U;
    auto const read=[&](uintptr_t a,void *dst,size_t n) {
        if(a==unreadable_address)return false;
        auto const copy=[&](auto const &bytes) {
            if(n!=sizeof(bytes))return false;
            std::memcpy(dst,bytes,n);
            if(a==bad_address)static_cast<uint8_t *>(dst)[0]^=1U;
            return true;
        };
        if(a==tick_address)return copy(tick_entry);
        if(a==0x004dd931U)return copy(clock_write);
        if(a==0x00506c60U)return copy(get_game_time);
        if(a==0x004c4e56U)return copy(normal_caller);
        if(a==0x004c4dffU)return copy(alternate_caller);
        if((a==delta_address || a==time_address) && n==4U) {
            std::memset(dst,0,n);
            return true;
        }
        return false;
    };
    assert(verified(read,0x00400000U));
    assert(!verified(read,0x00500000U));
    for(auto a:{tick_address,uintptr_t(0x004dd931U),
                uintptr_t(0x00506c60U),uintptr_t(0x004c4e56U),
                uintptr_t(0x004c4dffU)}) {
        bad_address=a;
        assert(!verified(read,0x00400000U));
    }
    bad_address=0U;
    for(auto a:{delta_address,time_address}) {
        unreadable_address=a;
        assert(!verified(read,0x00400000U));
    }

    auto &clock=get_game_clock_timeline();
    assert(!clock.uses_native());
    assert(!clock.advance_native_tick(100U));
    auto const fallback_start=game_clock_now();
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    assert(game_clock_now()>fallback_start);
    clock.enable_native();
    assert(clock.uses_native() && game_clock_ms()==0U);

    animated_floats<1> fade(std::array<float,1>{1.0f});
    fade.fade_to({0.0f},1.0f);
    runtime_image_transition image;
    image.set(runtime_image_key{76,1},1.0f);
    sprite_instance_registry sprites;
    int thing=0;
    assert(sprites.set(&thing,1,{2.0f,2.0f,0.0f},game_clock_ms(),1.0f));
    assert(sprites.set_roll(&thing,1,360.0f,game_clock_ms(),1.0f));
    thing_light_rgb::record light;
    light.to={{1.0f,0.0f,0.0f}};
    light.started=game_clock_now();
    light.duration=1.0;
    assert(clock.advance_native_tick(250U));
    assert(eq(game_clock_now(),0.25) && game_clock_ms()==250U);
    assert(eq(fade.value()[0],0.75));
    assert(eq(image.progress(),0.25));
    assert(eq(sprites.sample(&thing,1,game_clock_ms()).opacity,0.75));
    assert(eq(sprites.sample_roll(&thing,1,game_clock_ms()),90.0));
    assert(eq(light.at(game_clock_now())[1],0.75));

    // Presentation can continue while no native tick arrives.
    auto const wall=renderer_clock_now();
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    assert(renderer_clock_now()>wall);
    assert(eq(game_clock_now(),0.25));
    assert(eq(fade.value()[0],0.75) && eq(image.progress(),0.25));
    assert(!clock.advance_native_tick(0U));
    assert(!clock.advance_native_tick(501U));
    assert(game_clock_ms()==250U);

    // A new fade begins at the current blended value, on the same timeline.
    assert(clock.advance_native_tick(250U));
    fade.fade_to({1.0f},1.0f);
    assert(eq(fade.value()[0],0.5));
    // A native save/load or substep clock write is not a tick; the
    // accumulation has no dependency on the previous absolute game time.
    assert(clock.advance_native_tick(500U));
    assert(eq(fade.value()[0],0.75));
    assert(eq(image.progress(),1.0));
    assert(eq(sprites.sample_roll(&thing,1,game_clock_ms()),360.0));
    assert(clock.advance_native_tick(500U));
    assert(eq(fade.value()[0],1.0));
    assert(!fade.is_fading());
    assert(clock.advance_native_tick(1U));
    assert(game_clock_milliseconds()==1501U);
}
