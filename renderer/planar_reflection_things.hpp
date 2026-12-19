#pragma once
// Read-only, camera-independent SithThing discovery for future planar captures.
// OpenJKDF2: SithWorld owns ALL sectors and Things, whereas sithRender only
// traverses pFirstThingInSector in visible sectors. Traverse every sector
// without trusting an unverified SithThing allocation stride or using JK's
// render callbacks. Layout offsets match existing JKGM native readers.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <unordered_set>
#include <unordered_map>
#include <vector>

namespace jkgm {
    struct planar_reflection_model_thing {
        uintptr_t thing=0;
        uint32_t index=0,signature=0;
        uint32_t model=0,sector=0;
        uint32_t thing_flags=0; // SithThing.flags; 0x8 = LEVELGEO
        // Native rdThing.curGeoMode, read independently of the primary camera.
        // In JK's hardware renderer modes 0..2 do not emit filled meshes.
        uint32_t current_geometry_mode=4;
        std::array<float,3> position{};
        // Capture-local sort key; recomputed for each capture focus.
        float capture_distance2=0.0f;
    };
    // Preserve nearest-first acquisition and its existing equal-distance
    // comparator, without recalculating world-space distances for every
    // comparison. Keep the key in the CPU discovery record so sorting needs
    // neither a second allocation nor a lookup table.
    inline void sort_reflection_things_by_distance(
        std::vector<planar_reflection_model_thing> &things,
        std::array<float,3> const &focus)
    {
        for(auto &thing:things) {
            float sum=0.0f;
            for(unsigned axis=0;axis<3;++axis) {
                float const d=thing.position[axis]-focus[axis];
                sum+=d*d;
            }
            thing.capture_distance2=sum;
        }
        std::sort(things.begin(),things.end(),
            [](auto const &a,auto const &b) {
                return a.capture_distance2<b.capture_distance2;
            });
    }
    enum class planar_reflection_thing_error {
        none,invalid_world,invalid_sector,invalid_thing,invalid_link
    };
    struct planar_reflection_thing_scan {
        std::vector<planar_reflection_model_thing> models;
        uint32_t sectors=0,linked_things=0,excluded_flags=0;
        uint32_t excluded_geo_mode=0,non_models=0;
        planar_reflection_thing_error error=planar_reflection_thing_error::none;
    };
    // Reuse the pointer-identity set and index stamps between independent
    // camera/probe scans. Epoch stamps replace a second allocated hash set;
    // a repeated pointer OR a repeated native Thing index still fails closed.
    struct planar_reflection_thing_scan_scratch {
        std::unordered_set<uintptr_t> visited;
        std::vector<uint32_t> index_stamps;
        uint32_t epoch=0U;
        void start(uint32_t thing_capacity) {
            visited.clear();
            if(visited.bucket_count()<thing_capacity)
                visited.reserve(thing_capacity);
            if(index_stamps.size()<thing_capacity)
                index_stamps.resize(thing_capacity,0U);
            if(++epoch==0U) {
                std::fill(index_stamps.begin(),index_stamps.end(),0U);
                epoch=1U;
            }
        }
        bool mark(uint32_t index) {
            if(index>=index_stamps.size() || index_stamps[index]==epoch)
                return false;
            index_stamps[index]=epoch;
            return true;
        }
    };
    inline planar_reflection_thing_scan_scratch &
    planar_reflection_default_thing_scan_scratch() {
        static thread_local planar_reflection_thing_scan_scratch scratch;
        return scratch;
    }
    inline char const *planar_reflection_thing_error_name(
        planar_reflection_thing_error value)
    {
        switch(value) {
        case planar_reflection_thing_error::none:return "none";
        case planar_reflection_thing_error::invalid_world:return "invalid_world";
        case planar_reflection_thing_error::invalid_sector:return "invalid_sector";
        case planar_reflection_thing_error::invalid_thing:return "invalid_thing";
        case planar_reflection_thing_error::invalid_link:return "invalid_link";
        }
        return "unknown";
    }
    inline bool planar_reflection_valid_native_pointer(uintptr_t value)
    {
        return value>=0x10000U && value<0x7ff00000U;
    }
    // SithThing types, not rdThing render types. Camera/HUD is type 1;
    // ghost is type 8. Both are omitted from secondary-camera captures.
    inline bool reflection_excluded_thing_type(uint32_t type) {
        return type==1U || type==8U;
    }
    template<class Read>
    bool reflection_excluded_thing_owner(Read const &read,uint64_t owner) {
        uintptr_t const thing=uintptr_t(uint32_t(owner>>32U));
        uint32_t signature=0U,type=0U;
        return owner!=0U && planar_reflection_valid_native_pointer(thing) &&
            read(thing+0x74U,&signature,sizeof(signature)) &&
            signature==uint32_t(owner) &&
            read(thing+0x0cU,&type,sizeof(type)) &&
            reflection_excluded_thing_type(type);
    }
    // Fallback meshes can contain many nodes of the same Thing. Check live
    // identity/type once per owner for each reflection capture invocation.
    struct reflection_thing_exclusion_cache {
        std::unordered_map<uint64_t,bool> owners;
        template<class Read>
        bool excluded(Read const &read,uint64_t owner) {
            if(!owner)return false;
            auto it=owners.find(owner);
            if(it!=owners.end())return it->second;
            return owners.emplace(owner,
                reflection_excluded_thing_owner(read,owner)).first->second;
        }
    };
    // A malformed list fails CLOSED, clearing all partially discovered
    // Things. This avoids passing stale or unsafe geometry to a later pass.
    template<class Read>
    bool collect_planar_reflection_things(
        Read const &read,uintptr_t world,planar_reflection_thing_scan &out,
        std::vector<uint8_t> const *visible_sectors=nullptr,
        planar_reflection_thing_scan_scratch *scratch=nullptr,
        bool preserve_model_capacity=false)
    {
        auto reset=[&] {
            if(preserve_model_capacity) {
                out.models.clear();
                out.sectors=out.linked_things=out.excluded_flags=0;
                out.excluded_geo_mode=out.non_models=0;
                out.error=planar_reflection_thing_error::none;
            } else out={};
        };
        reset();
        auto fail=[&](planar_reflection_thing_error reason) {
            reset();out.error=reason;return false;
        };
        if(!planar_reflection_valid_native_pointer(world))
            return fail(planar_reflection_thing_error::invalid_world);
        auto read32=[&](uintptr_t at,uint32_t &value)->bool {
            return bool(read(at,&value,sizeof(value)));
        };
        uint32_t sector_count=0,sector_base=0;
        uint32_t thing_capacity=0,thing_base=0;
        int32_t highest_index=-1;
        // OpenJKDF2 SithWorld offsets for standard 32-bit JK. Sector
        // layout/stride also used by JKGM's sector-crossing renderer.
        if(!read32(world+0x4cU,sector_count) ||
           !read32(world+0x50U,sector_base) ||
           !read32(world+0xbcU,thing_capacity) ||
           !read(world+0xc0U,&highest_index,sizeof(highest_index)) ||
           !read32(world+0xc4U,thing_base) ||
           sector_count==0 || sector_count>65536U ||
           thing_capacity==0 || thing_capacity>65536U ||
           highest_index< -1 || highest_index>=int32_t(thing_capacity) ||
           !planar_reflection_valid_native_pointer(sector_base) ||
           !planar_reflection_valid_native_pointer(thing_base) ||
           uintptr_t(sector_base)+uintptr_t(sector_count)*0x98U>=0x7ff00000U)
            return fail(planar_reflection_thing_error::invalid_world);
        out.sectors=sector_count;
        auto &workspace=scratch?*scratch:
            planar_reflection_default_thing_scan_scratch();
        workspace.start(thing_capacity);
        auto &visited=workspace.visited;
        // Match OpenJKDF2's sector-first Thing discovery, retaining the
        // neighboring sectors included in the independently computed mask.
        // Unknown/mismatched masks fail open to the original full scan.
        bool const restricted=visible_sectors &&
            visible_sectors->size()==sector_count;
        for(uint32_t sector_index=0;sector_index<sector_count;++sector_index) {
            if(restricted && !(*visible_sectors)[sector_index])continue;
            uintptr_t const sector=uintptr_t(sector_base)+
                                   uintptr_t(sector_index)*0x98U;
            uint32_t current=0;
            if(!read32(sector+0x30U,current))
                return fail(planar_reflection_thing_error::invalid_sector);
            while(current!=0U) {
                if(!planar_reflection_valid_native_pointer(current) ||
                   visited.size()>=thing_capacity ||
                   !visited.insert(current).second)
                    return fail(planar_reflection_thing_error::invalid_link);
                uint32_t flags=0,index=0,type=0,owner=0,next=0;
                if(!read32(uintptr_t(current)+0x00U,flags) ||
                   !read32(uintptr_t(current)+0x04U,index) ||
                   !read32(uintptr_t(current)+0x0cU,type) ||
                   !read32(uintptr_t(current)+0x5cU,owner) ||
                   !read32(uintptr_t(current)+0x60U,next) ||
                   index>=thing_capacity || !workspace.mark(index))
                    return fail(planar_reflection_thing_error::invalid_thing);
                ++out.linked_things;
                // A sector's linked list must contain its actual Things;
                // do not treat detached/malformed owner links as candidates.
                if(owner!=sector) {
                    ++out.non_models;
                    current=next;continue;
                }
                // LEVELGEO (0x8) is a rendered 3DO category and must not
                // be mistaken for a hide flag. Exclude destroyed 0x2,
                // hidden 0x10 and disabled 0x80000, camera and ghost Things.
                if(type==0U || reflection_excluded_thing_type(type) ||
                   (flags&(0x2U|0x10U|0x80000U))!=0U) {
                    ++out.excluded_flags;
                    current=next;continue;
                }
                uint32_t render_type=0,model=0;
                // SithThing embeds rdThing at +0xc4. Its current GeoMode
                // is at rdThing +0x34, i.e. SithThing +0xf8. This is an
                // explicit model-render override, NOT frustum visibility.
                // SithRender only updates LOD/lighting/texture policies.
                // SithThing.rdThing at +0xc4; rdThing.type == MODEL3 (1).
                if(!read32(uintptr_t(current)+0xc4U,render_type) ||
                   !read32(uintptr_t(current)+0xc8U,model))
                    return fail(planar_reflection_thing_error::invalid_thing);
                if(render_type!=1U || !planar_reflection_valid_native_pointer(model)) {
                    ++out.non_models;
                    current=next;continue;
                }
                int32_t current_geo=0;
                if(!read(uintptr_t(current)+0xf8U,
                         &current_geo,sizeof(current_geo)))
                    return fail(planar_reflection_thing_error::invalid_thing);
                if(current_geo<3) {
                    ++out.excluded_geo_mode;
                    current=next;continue;
                }
                planar_reflection_model_thing item{};
                item.current_geometry_mode=
                    current_geo>4 ? 4U : uint32_t(current_geo);
                item.thing=current;
                item.index=index;
                item.thing_flags=flags;
                item.sector=sector;
                item.model=model;
                if(!read32(uintptr_t(current)+0x74U,item.signature) ||
                   !read(uintptr_t(current)+0xb8U,item.position.data(),
                         sizeof(item.position)))
                    return fail(planar_reflection_thing_error::invalid_thing);
                if(!std::isfinite(item.position[0]) ||
                   !std::isfinite(item.position[1]) ||
                   !std::isfinite(item.position[2]))
                    return fail(planar_reflection_thing_error::invalid_thing);
                out.models.push_back(item);
                current=next;
            }
        }
        return true;
    }
}
