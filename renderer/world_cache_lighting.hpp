#pragma once
// Live JK world lighting; static world geometry remains immutable.
// RGB output intentionally reserves a MotS-style three-channel light stream.
#include "world_cache_visibility.hpp"
#include "light_intensity_range.hpp"
#include "jk_cmp_gpu.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace jkgm {
struct world_cache_light_sample {
    uint32_t mode=0,vertices=0,authored_mode=0;
};

// One snapshot per renderer frame, shared by main and reflection world draws.
// COG can change sector/CMP state between frames; never retain these entries
// beyond the frame. A failed native read must not poison the cache.
struct world_cache_sector_frame_state {
    float extra_floor=0.0f;
    std::array<float,3> tint{{0.0f,0.0f,0.0f}};
    std::array<float,3> cmp_tint{{1.0f,1.0f,1.0f}};
};
struct world_cache_sector_frame_cache {
    std::unordered_map<uint32_t,world_cache_sector_frame_state> states;
    uint32_t identity_cmp=0U;
    bool identity_ready=false;
    size_t hits=0,reads=0,failed_reads=0;

    template<class Read>
    world_cache_sector_frame_state const *resolve(
        Read const &read,uint32_t sector,uint32_t current_identity_cmp,
        char const **failure_reason=nullptr)
    {
        if(failure_reason)*failure_reason=nullptr;
        // A caller might change the identity CMP while still reusing this
        // snapshot. Prevent incorrectly reusing a previously resolved tint.
        if(identity_ready && current_identity_cmp!=identity_cmp)
            states.clear();
        identity_cmp=current_identity_cmp;
        identity_ready=true;
        auto const it=states.find(sector);
        if(it!=states.end()) {++hits;return &it->second;}
        ++reads;
        auto const reject=[&](char const *reason)
            ->world_cache_sector_frame_state const * {
            ++failed_reads;
            if(failure_reason)*failure_reason=reason;
            return nullptr;
        };
        std::array<uint8_t,20> sector_state{};
        if(!read(uintptr_t(sector)+0x08U,
                 sector_state.data(),sector_state.size()))
            return reject("native_sector_state_unreadable");
        world_cache_sector_frame_state state{};
        std::memcpy(&state.extra_floor,sector_state.data(),
                    sizeof(state.extra_floor));
        std::memcpy(state.tint.data(),sector_state.data()+8U,
                    sizeof(state.tint));
        for(float &v:state.tint) {
            if(!std::isfinite(v))return reject("native_sector_tint_nonfinite");
            v=std::max(0.0f,std::min(v,1.0f));
        }
        uint32_t cmp=0;
        std::memcpy(&cmp,sector_state.data()+4U,sizeof(cmp));
        std::array<float,3> effective{};
        if(jk_cmp_read_effective_tint(
               read,cmp,current_identity_cmp,effective))
            state.cmp_tint=effective;
        // Keep the original neutral-CMP fallback for missing/invalid CMPs.
        return &states.emplace(sector,state).first->second;
    }
};

// GPU world pixel lighting uses the SAME live rdCamera light parameters
// as GPU-cached 3DOs: rdLight.minRadius (+0x28) and camera.attenuationMin
// (+0x45c). The native SithWorld Gouraud path has separate max variants;
// they are intentionally NOT used by our independent per-pixel renderer.
struct world_cache_point_light {
    std::array<float,3> position{};
    float radius=0.0f,intensity=0.0f;
    uint32_t native_id=0; // Same rdCamera id as 3DO lights
};
// gpu_pixel_lighting is the ONE opt-in switch for all GPU-cached
// geometry. A valid camera is also required to replace native JK's
// dynamic-light vertex buffer with the per-fragment light list.
// Zero active lights must remain in the requested pixel mode; it must
// not silently switch to stale native dynamic vertex data.
inline bool world_cache_use_pixel_lights(bool enabled,bool camera_ready)
{
    return enabled && camera_ready;
}

inline bool read_world_cache_camera_lights(
    decal_native_read const &read,uintptr_t camera_global,
    std::vector<world_cache_point_light> &out,
    float &ambient,float &attenuation,bool overbright=false)
{
    out.clear();
    ambient=attenuation=0.0f;
    uint32_t camera=0;
    if(!read || !read_decal_u32(read,camera_global,camera) ||
       !decal_native_address_ok(camera))return false;
    int32_t count=0;
    if(!read(uintptr_t(camera)+0x54U,&ambient,4) ||
       !read(uintptr_t(camera)+0x58U,&count,4) ||
       !read(uintptr_t(camera)+0x45cU,&attenuation,4) ||
       !std::isfinite(ambient) || !std::isfinite(attenuation) ||
       count<0 || count>64 || attenuation<0.0f || attenuation>100.0f)
        return false;
    ambient=clamp_authored_light(ambient,overbright);
    for(int32_t i=0;i<count;++i) {
        uint32_t ptr=0;
        if(!read_decal_u32(read,uintptr_t(camera)+0x5cU+
                           uintptr_t(i)*4U,ptr) ||
           !decal_native_address_ok(ptr))return false;
        uint32_t id=0,enabled=0;
        int32_t type=0;
        world_cache_point_light light{};
        if(!read_decal_u32(read,ptr,id) ||
           !read(uintptr_t(ptr)+4U,&type,4) ||
           !read_decal_u32(read,uintptr_t(ptr)+8U,enabled) ||
           !read(uintptr_t(ptr)+0x18U,&light.intensity,4) ||
           !read(uintptr_t(ptr)+0x28U,&light.radius,4) ||
           id>=64 || !std::isfinite(light.intensity) ||
           !std::isfinite(light.radius))return false;
        light.native_id=id;
        if(!enabled || light.intensity<=0.0f || light.radius<=0.0f)
            continue;
        if(type<0 || type>2)return false;
        if(!read(uintptr_t(camera)+0x15cU+uintptr_t(id)*12U,
                 light.position.data(),12U) ||
           !std::isfinite(light.position[0]) ||
           !std::isfinite(light.position[1]) ||
           !std::isfinite(light.position[2]))return false;
        out.push_back(light);
    }
    return true;
}

// SithSurface: +0x08 sector; +0x20 rdFace lightingMode;
// +0x2c vertex positions; +0x44 rdFace extraLight;
// +0x54 per-surface vertex intensities (+0x58 is lastTouchedMs). SithWorld: +0x98 dynamic lights.
// Any unreadable lighting source fails closed so the native face is visible.
inline bool sample_world_cache_surface_light(
    decal_native_read const &read,uintptr_t surfaces,
    world_cache_mesh const &mesh,world_cache_draw_candidate const &face,
    uint32_t native_vertex_count,
    std::vector<float> const &native_dynamic_light,
    std::vector<std::array<float,3>> &out,
    world_cache_light_sample *sample=nullptr,
    std::vector<std::array<float,3>> *pixel_state=nullptr,
    bool pixel_lighting=false,
    float global_extra=0.0f,
    std::vector<std::array<float,3>> *sector_tint=nullptr,
    std::vector<std::array<float,3>> *sector_cmp_tint=nullptr,
    uint32_t identity_cmp=0U,char const **failure_reason=nullptr,
    bool overbright=false,
    world_cache_sector_frame_cache *sector_cache=nullptr,
    uint32_t *owner_sector=nullptr,
    world_cache_sector_frame_state *descriptor_state=nullptr)
{
    // Optional diagnostic output, no extra reads or allocations on success.
    auto const reject=[&](char const *reason) {
        if(failure_reason)*failure_reason=reason;
        return false;
    };
    if(failure_reason)*failure_reason=nullptr;
    if(owner_sector)*owner_sector=0U;
    if(!read || face.count<3U || face.count%3U!=0U ||
       uint64_t(face.first_index)+face.count>mesh.indices.size())
        return reject("candidate_triangle_range_invalid");
    uint32_t const count=face.count/3U+2U;
    if(count>128U)return reject("candidate_corner_count_exceeds_128");
    uint32_t const base=mesh.indices[face.first_index];
    if(uint64_t(base)+count>mesh.vertices.size() ||
       uint64_t(base)+count>out.size())return reject("cached_vertex_span_invalid");
    uint64_t const addr64=uint64_t(surfaces)+
                          uint64_t(face.surface_index)*0x5cU;
    if(addr64>0x7ff00000U)return reject("native_surface_address_invalid");
    uintptr_t const addr=static_cast<uintptr_t>(addr64);
    uint32_t authored_mode=0;
    if(!read_decal_u32(read,addr+0x20U,authored_mode))
        return reject("native_light_mode_unreadable_or_invalid");
    // Native sithRender clamps any authored lighting mode above its
    // active Gouraud (3) limit. An oversized mode does not itself request
    // MotS RGB vertex colors; those require separate color-mode/flag data.
    uint32_t const mode=std::min(authored_mode,3U);
    if(sample) {*sample={mode,count,authored_mode};}
    // The owning sector is required for lit faces, and for tint even in
    // FullyLit mode. Read live Extra + colormap + tint in one bounded span:
    // +0x08 Extra, +0x0c colormap pointer, +0x10 tint[3]. That avoids an
    // additional VirtualQuery for every world surface on every frame.
    uint32_t sector=0;
    if(mode!=0U || sector_tint || sector_cmp_tint || descriptor_state) {
        if(!read_decal_u32(read,addr+0x08U,sector) ||
           !decal_native_address_ok(sector))return reject("native_sector_pointer_unreadable_or_invalid");
    }
    if(owner_sector)*owner_sector=sector;
    float sector_floor=0.0f;
    if(descriptor_state && !sector_cache)return reject("missing_descriptor_sector_cache");
    if(sector_tint || sector_cmp_tint || descriptor_state) {
        if((sector_tint && sector_tint->size()!=out.size()) ||
           (sector_cmp_tint && sector_cmp_tint->size()!=out.size()))
            return reject("sector_tint_output_size_mismatch");
        if(sector_cache && (descriptor_state || (sector_tint && sector_cmp_tint))) {
            char const *sector_failure=nullptr;
            auto const *state=sector_cache->resolve(
                read,sector,identity_cmp,&sector_failure);
            if(!state)return reject(sector_failure);
            sector_floor=state->extra_floor;
            if(descriptor_state)*descriptor_state=*state;
            if(sector_tint || sector_cmp_tint)for(uint32_t i=0;i<count;++i) {
                if(sector_tint)(*sector_tint)[base+i]=state->tint;
                if(sector_cmp_tint)(*sector_cmp_tint)[base+i]=state->cmp_tint;
            }
        } else {
            // Compatibility for callers requesting only one sector stream,
            // or no cache: preserve their exact native-read behavior.
            std::array<uint8_t,20> sector_state{};
            if(!read(uintptr_t(sector)+0x08U,
                     sector_state.data(),sector_state.size()))return reject("native_sector_state_unreadable");
            std::memcpy(&sector_floor,sector_state.data(),sizeof(sector_floor));
            if(sector_tint) {
                std::array<float,3> tint{};
                std::memcpy(tint.data(),sector_state.data()+8U,sizeof(tint));
                for(float &v:tint) {
                    if(!std::isfinite(v))return reject("native_sector_tint_nonfinite");
                    v=std::max(0.0f,std::min(v,1.0f));
                }
                for(uint32_t i=0;i<count;++i)(*sector_tint)[base+i]=tint;
            }
            if(sector_cmp_tint) {
                // The sector CMP is at +0x0c; this is neither the sector's
                // tint (+0x10) nor the camera's currently active CMP.
                uint32_t cmp=0;
                std::memcpy(&cmp,sector_state.data()+4U,sizeof(cmp));
                std::array<float,3> tint{{1.0f,1.0f,1.0f}};
                // Invalid/unloaded sector colormaps use neutral color instead
                // of losing visible world geometry during cache migration.
                std::array<float,3> current{};
                if(jk_cmp_read_effective_tint(read,cmp,identity_cmp,current))
                    tint=current;
                for(uint32_t i=0;i<count;++i)
                    (*sector_cmp_tint)[base+i]=tint;
            }
        }
    }
    if(mode==0U) {
        for(uint32_t i=0;i<count;++i) {
            out[base+i]={{1.0f,1.0f,1.0f}};
            if(pixel_state)(*pixel_state)[base+i]={{1.0f,1.0f,0.0f}};
        }
        return true;
    }
    float extra=0.0f;
    if(!read(addr+0x44U,&extra,sizeof(extra)) ||
       (!sector_tint && !descriptor_state &&
        !read(uintptr_t(sector)+0x08U,&sector_floor,sizeof(sector_floor))) ||
       !std::isfinite(extra) || !std::isfinite(sector_floor))return reject("native_extra_or_ambient_unreadable_or_nonfinite");
    // Native world faces use sector ExtraLight, not camera AmbientLight.
    // The camera value changes as JK processes each visible sector.
    // sithRender's global extra light can additionally raise/lower the
    // world floor (sithRender_RenderSectors parity).
    if(!std::isfinite(global_extra))return reject("global_extra_nonfinite");
    // SithSector +0x08 is ExtraLight (a floor), NOT sector AmbientLight.
    // Clamp the combined sector/global value just like native sithRender.
    sector_floor=clamp_authored_extra_floor(
        sector_floor,global_extra,overbright);
    if(mode!=3U) {
        // 0 fully lit; 1 unlit (face extra/sector_floor); 2 diffuse (JK's
        // default procEntry static light is 1.0); 3 vertex Gouraud.
        float const bright=mode==1U?
            std::max(clamp_authored_extra_light(extra,overbright),sector_floor):1.0f;
        float const gamma=std::pow(bright,1.8f);
        for(uint32_t i=0;i<count;++i) {
            out[base+i]={{gamma,gamma,gamma}};
            if(pixel_state)(*pixel_state)[base+i]={{
                mode==1U?clamp_authored_extra_light(extra,overbright):1.0f,
                sector_floor,float(mode)}};
        }
        return true;
    }
    if(native_vertex_count==0U ||
       (!pixel_lighting &&
        native_dynamic_light.size()!=native_vertex_count))return reject("native_dynamic_vertex_light_buffer_unavailable");
    if(pixel_state && pixel_state->size()!=out.size())return reject("pixel_light_output_size_mismatch");
    uint32_t indices=0,static_ptr=0;
    if(!read_decal_u32(read,addr+0x2cU,indices) ||
       !read_decal_u32(read,addr+0x54U,static_ptr) ||
       !decal_native_address_ok(indices))return reject("gouraud_vertex_indices_pointer_invalid");
    std::array<uint32_t,128> ids{};
    std::array<float,128> source{};
    if(!read(indices,ids.data(),count*sizeof(uint32_t)))return reject("gouraud_vertex_indices_unreadable");
    if(static_ptr!=0U &&
       (!decal_native_address_ok(static_ptr) ||
        !read(static_ptr,source.data(),count*sizeof(float))))return reject("gouraud_static_light_array_unreadable");
    std::array<std::array<float,3>,128> result{};
    for(uint32_t i=0;i<count;++i) {
        if(ids[i]>=native_vertex_count)
            return reject("gouraud_vertex_index_out_of_bounds");
        if(!std::isfinite(source[i]))
            return reject("gouraud_static_light_nonfinite");
        if(!pixel_lighting && !std::isfinite(native_dynamic_light[ids[i]]))
            return reject("gouraud_dynamic_vertex_light_nonfinite");
        float const raw_brightness=clamp_authored_baked_sum(
            source[i],extra,overbright);
        float const dynamic=pixel_lighting?0.0f:native_dynamic_light[ids[i]];
        float const brightness=compose_authored_world_brightness(
            raw_brightness,dynamic,sector_floor,overbright);
        float const gamma=std::pow(brightness,1.8f);
        result[i]={{gamma,gamma,gamma}};
        if(pixel_state)(*pixel_state)[base+i]={{
            raw_brightness,sector_floor,3.0f}};
    }
    for(uint32_t i=0;i<count;++i)out[base+i]=result[i];
    return true;
}

// One bounded bulk copy per frame, independent of the immutable VBO.
inline bool read_world_cache_dynamic_lights(
    decal_native_read const &read,uintptr_t world,
    uint32_t expected_count,std::vector<float> &out)
{
    out.clear();
    if(!read || !decal_native_address_ok(world) ||
       expected_count==0U || expected_count>1000000U)return false;
    uint32_t count=0,source=0;
    if(!read_decal_u32(read,world+0x88U,count) ||
       count!=expected_count ||
       !read_decal_u32(read,world+0x98U,source) ||
       !decal_native_address_ok(source))return false;
    out.resize(count);
    if(!read(source,out.data(),size_t(count)*sizeof(float))) {
        out.clear();return false;
    }
    return true;
}
} // namespace jkgm
