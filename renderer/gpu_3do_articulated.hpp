#pragma once
// Stage 1: CPU representation of a rigid articulated 3DO. No GL state or
// native memory ownership. Keep the ordinary mesh format and a separate
// integer joint stream so non-articulated vertices retain their stride.
#include "gpu_3do_preview.hpp"
#include "gpu_3do_modelview.hpp"
#include <limits>

namespace jkgm {
struct articulated_3do_part {
    uint32_t native_node=0;
    gpu_3do_geometry const *geometry=nullptr;
};
struct articulated_3do_source {
    // Intentionally not submitted as ordinary gpu_3do_geometry: its
    // groups and planes live in DIFFERENT joint-local coordinate spaces.
    std::vector<gpu_3do_vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<uint16_t> vertex_joints;
    std::vector<gpu_3do_group> groups;
    std::vector<uint16_t> group_joints;
    std::vector<gpu_3do_face_plane> face_planes;
    std::vector<std::pair<uintptr_t,int32_t>> material_refs,solid_material_refs;
    // Palette slot -> original native node ID. A single immutable source
    // can be shared by any number of Things with independent poses.
    std::vector<uint32_t> native_nodes;
    std::vector<uint32_t> joint_index_offsets; // combined EBO bases
    uint64_t id=0; // filled by live cache, not builder
    std::vector<uint64_t> mesh_ids;
    // Borrow immutable original snapshots for compatibility consumers.
    // Native mesh identity belongs to the per-Thing receiver packet.
    std::vector<std::shared_ptr<gpu_3do_geometry const>> mesh_geometry;
};
struct articulated_3do_limits {
    size_t vertices=65536U,indices=262144U,groups=262144U,planes=262144U;
};
inline bool articulated_3do_fits(size_t old,size_t added,size_t limit) {
    return old<=limit && added<=limit-old;
}
// Size-only preflight: never copy a large prefix before discovering an
// immutable source is too large. Counts refer to expanded render data.
inline char const *articulated_3do_preflight(
    std::vector<articulated_3do_part> const &parts,
    articulated_3do_limits &total,articulated_3do_limits limits={}) {
    total={0,0,0,0};
    for(auto const &part:parts) {
        if(!part.geometry)return "null_geometry";
        auto const &g=*part.geometry;
        if(g.procedural_sprite)return "procedural_sprite";
        if(g.groups.empty()) {
            if(!g.indices.empty())return "indices_without_groups";
            continue;
        }
        if(!articulated_3do_fits(total.vertices,g.vertices.size(),limits.vertices))
            return "vertex_limit";
        if(!articulated_3do_fits(total.indices,g.indices.size(),limits.indices))
            return "index_limit";
        if(!articulated_3do_fits(total.groups,g.groups.size(),limits.groups))
            return "group_limit";
        if(!articulated_3do_fits(total.planes,g.face_planes.size(),limits.planes))
            return "plane_limit";
        total.vertices+=g.vertices.size();total.indices+=g.indices.size();
        total.groups+=g.groups.size();total.planes+=g.face_planes.size();
    }
    return nullptr;
}
// The caller must supply complete, validated cached meshes in topology
// order, not a visibility-filtered subset of the current camera's draws.
// Empty/dummy/disconnected nodes need no palette slot. No native pointers
// are retained. A failed build does not replace the caller's previous source.
inline bool build_articulated_3do_source(
    std::vector<articulated_3do_part> const &parts,uint32_t declared_nodes,
    articulated_3do_source &out,articulated_3do_limits limits={}) {
    if(!declared_nodes || declared_nodes>1024U)return false;
    articulated_3do_limits total{};
    if(articulated_3do_preflight(parts,total,limits))return false;
    articulated_3do_source fresh;
    fresh.vertices.reserve(total.vertices);fresh.vertex_joints.reserve(total.vertices);
    fresh.indices.reserve(total.indices);
    fresh.groups.reserve(total.groups);fresh.group_joints.reserve(total.groups);
    fresh.face_planes.reserve(total.planes);
    fresh.native_nodes.reserve(parts.size());fresh.joint_index_offsets.reserve(parts.size());
    std::vector<uint8_t> seen(declared_nodes,0);
    auto fits=[](size_t old,size_t added,size_t limit) {
        return articulated_3do_fits(old,added,limit) &&
               articulated_3do_fits(old,added,std::numeric_limits<uint32_t>::max());
    };
    for(auto const &part:parts) {
        if(part.native_node>=declared_nodes || seen[part.native_node] ||
           !part.geometry)return false;
        seen[part.native_node]=1;
        auto const &g=*part.geometry;
        if(g.procedural_sprite)return false;
        if(g.groups.empty()) {
            if(!g.indices.empty())return false;
            continue;
        }
        if(g.vertices.empty() || g.indices.empty() || g.indices.size()%3U ||
           !fits(fresh.vertices.size(),g.vertices.size(),limits.vertices) ||
           !fits(fresh.indices.size(),g.indices.size(),limits.indices) ||
           !fits(fresh.groups.size(),g.groups.size(),limits.groups) ||
           !fits(fresh.face_planes.size(),g.face_planes.size(),limits.planes))return false;
        uint16_t const joint=uint16_t(fresh.native_nodes.size());
        uint32_t const vb=uint32_t(fresh.vertices.size());
        uint32_t const ib=uint32_t(fresh.indices.size());
        uint32_t const pb=uint32_t(fresh.face_planes.size());
        fresh.native_nodes.push_back(part.native_node);
        fresh.joint_index_offsets.push_back(ib);
        // Preserve original positions, normal magnitudes, diffuse-light
        // anchors, UVs and vertex tint. No pose-dependent baking.
        fresh.vertices.insert(fresh.vertices.end(),g.vertices.begin(),g.vertices.end());
        fresh.vertex_joints.insert(fresh.vertex_joints.end(),g.vertices.size(),joint);
        for(auto idx:g.indices) {
            if(idx>=g.vertices.size())return false;
            fresh.indices.push_back(vb+idx);
        }
        fresh.face_planes.insert(fresh.face_planes.end(),g.face_planes.begin(),g.face_planes.end());
        for(auto group:g.groups) {
            if(group.offset>g.indices.size() ||
               group.count>g.indices.size()-group.offset ||
               group.offset%3U || !group.count || group.count%3U ||
               (group.plane_count && (group.plane_start>g.face_planes.size() ||
                group.plane_count>g.face_planes.size()-group.plane_start)))return false;
            group.offset+=ib;
            group.plane_start=group.plane_count?group.plane_start+pb:0U;
            // Keep original winding, group flags, bounds and centroid in
            // joint-local space. Per-pose winding must be handled at draw time.
            fresh.groups.push_back(group);
            fresh.group_joints.push_back(joint);
        }
        fresh.material_refs.insert(fresh.material_refs.end(),g.material_refs.begin(),g.material_refs.end());
        fresh.solid_material_refs.insert(fresh.solid_material_refs.end(),g.solid_material_refs.begin(),g.solid_material_refs.end());
    }
    if(fresh.groups.empty())return false;
    auto dedup=[](auto &refs) {
        std::sort(refs.begin(),refs.end());
        refs.erase(std::unique(refs.begin(),refs.end()),refs.end());
    };
    dedup(fresh.material_refs);dedup(fresh.solid_material_refs);
    out=std::move(fresh);
    return true;
}
// Explicit std430 rows, not GLSL mat4x3 (whose column alignment would
// expand to 64 bytes). Preserve arbitrary finite affine transformations.
struct alignas(16) articulated_3do_joint {
    std::array<float,4> x{},y{},z{};
};
static_assert(sizeof(articulated_3do_joint)==48 && alignof(articulated_3do_joint)==16,
              "Articulated joint SSBO layout changed");
inline articulated_3do_joint pack_articulated_3do_joint(gpu_3do_matrix34 const &m) {
    return {{{m[0],m[3],m[6],m[9]}},
            {{m[1],m[4],m[7],m[10]}},
            {{m[2],m[5],m[8],m[11]}}};
}
inline gpu_3do_matrix34 unpack_articulated_3do_joint(articulated_3do_joint const &j) {
    return {{j.x[0],j.y[0],j.z[0],j.x[1],j.y[1],j.z[1],
             j.x[2],j.y[2],j.z[2],j.x[3],j.y[3],j.z[3]}};
}
// Per-Thing palette, separate from the source and from simulation state.
// Read only active nodes (amputated subtrees may have stale matrices).
// Inactive slots are zeroed and MUST be excluded by future submission.
struct articulated_3do_pose {
    std::vector<articulated_3do_joint> joints;
    std::vector<uint8_t> active;
};
// Cache only the drawable slots of a verified sampled pose. The source's
// native-node order and its joint indices remain immutable; this list is
// invalidated with the sampled pose, never rebuilt for each camera draw.
inline bool articulated_3do_build_active_slots(
    std::vector<uint8_t> const &active,std::vector<uint16_t> &slots) {
    if(active.size()>uint64_t(std::numeric_limits<uint16_t>::max())+1U)return false;
    slots.clear();
    for(size_t k=0;k<active.size();++k) {
        if(active[k]>1U)return false;
        if(active[k])slots.push_back(uint16_t(k));
    }
    return true;
}
// Shared only by this Thing's mesh draws. Deferred queues retain ownership.
struct articulated_3do_draw_state {
    std::shared_ptr<articulated_3do_source const> source;
    articulated_3do_pose pose;
    // Validated cache anchor in source-slot order; world pose retained for
    // CPU culling, light masks, compatibility expansion and captures.
    std::shared_ptr<std::vector<articulated_3do_joint> const> cached_local_joints;
    std::shared_ptr<std::vector<uint16_t> const> cached_active_slots;
    gpu_3do_matrix34 cached_placement{};
    uint64_t cached_owner=0;
};
// The persistent GPU path composes (camera * Thing placement) * local
// per vertex. Compare that association with the ordinary CPU world-joint
// view transform before admitting an anchor to the local palette. Rotation
// order, mirrored/scaled nodes and large-world translation are all allowed;
// imprecise or invalid compositions fall back to world-space submission.
inline bool articulated_3do_local_view_parity(
    gpu_3do_matrix34 const &camera,gpu_3do_matrix34 const &placement,
    gpu_3do_matrix34 const &local,gpu_3do_matrix34 const &world,
    double &maximum_error) {
    if(!gpu_3do_matrix_finite(camera) || !gpu_3do_matrix_finite(placement) ||
       !gpu_3do_matrix_finite(local) || !gpu_3do_matrix_finite(world))return false;
    auto const composed=gpu_3do_native_modelview(
        gpu_3do_native_modelview(camera,placement),local);
    auto const reference=gpu_3do_native_modelview(camera,world);
    for(size_t i=0;i<composed.size();++i) {
        if(!std::isfinite(composed[i]) || !std::isfinite(reference[i]))return false;
        double const error=std::abs(double(composed[i])-double(reference[i]));
        maximum_error=std::max(maximum_error,error);
        // Two CPU affine multiplies versus one GPU affine composition.
        // Allow bounded float reassociation; reject actual pose divergence.
        double const scale=std::max(std::abs(double(composed[i])),
                                    std::abs(double(reference[i])));
        if(error>0.0005+16.0*double(std::numeric_limits<float>::epsilon())*scale)
            return false;
    }
    return true;
}
// A compact model keeps one ordered world-space list. Each joint's
// mask preserves the ordinary mesh sphere test (including diffuse mode).
// No native pointers or camera IDs are used as bit positions.
inline bool articulated_light_basis(gpu_3do_matrix34 const &m,
                                   float &scale,bool &nonrigid) {
    if(!gpu_3do_matrix_finite(m))return false;
    float const det=m[0]*(m[4]*m[8]-m[5]*m[7])+
        m[1]*(m[5]*m[6]-m[3]*m[8])+m[2]*(m[3]*m[7]-m[4]*m[6]);
    if(!std::isfinite(det) || std::fabs(det)<=1.e-6f)return false;
    nonrigid=std::fabs(std::fabs(det)-1.0f)>0.05f;
    scale=1.0f;
    for(unsigned i=0;i<9;i+=3) {
        float const len=m[i]*m[i]+m[i+1]*m[i+1]+m[i+2]*m[i+2];
        if(!std::isfinite(len))return false;
        if(std::fabs(len-1.0f)>0.05f)nonrigid=true;
        scale=std::max(scale,std::sqrt(len));
    }
    return true;
}
inline uint64_t articulated_world_light_mask(
    std::vector<gpu_3do_light> const &lights,
    gpu_3do_matrix34 const &m,float radius) {
    float scale=1.0f;bool nonrigid=false;
    if(!articulated_light_basis(m,scale,nonrigid))return 0;
    float const mesh_reach=std::max(0.0f,radius)*scale;
    uint64_t mask=0;
    for(size_t i=0;i<lights.size() && i<gpu_3do_max_lights;++i) {
        auto const &l=lights[i];
        float const x=l.local_position[0]-m[9],y=l.local_position[1]-m[10],
                    z=l.local_position[2]-m[11];
        float const reach=l.radius+mesh_reach;
        if(!(x*x+y*y+z*z>reach*reach))mask|=uint64_t(1)<<i;
    }
    return mask;
}
inline void compact_articulated_world_lights(gpu_3do_articulated_packet &p) {
    uint64_t used=0;
    for(auto mask:p.light_masks)used|=mask;
    auto &lights=p.common.lights;
    if(!used) {
        p.common.resize_lights(0);p.light_masks.clear();return;
    }
    std::array<unsigned,gpu_3do_max_lights> remap{};
    unsigned count=0;
    for(unsigned i=0;i<lights.size() && i<gpu_3do_max_lights;++i)
        if(used&(uint64_t(1)<<i)) {
            remap[i]=count;
            if(count!=i)lights[count]=lights[i];
            ++count;
        }
    for(auto &mask:p.light_masks) {
        uint64_t next=0;
        for(unsigned i=0;i<lights.size() && i<gpu_3do_max_lights;++i)
            if(mask&(uint64_t(1)<<i))next|=uint64_t(1)<<remap[i];
        mask=next;
    }
    p.common.resize_lights(count);
}
// Compatibility consumers still receive ordinary local lights. This
// conversion uses the stored world snapshot, never a later camera list.
inline void localize_articulated_world_lights(gpu_3do_instance &inst,
                                             uint64_t mask) {
    float scale=1.0f;bool nonrigid=false;
    gpu_3do_inverse_basis inverse{};
    if(!mask || !articulated_light_basis(inst.transform,scale,nonrigid) ||
       !gpu_3do_invert_placement(inst.transform,inverse)) {
        inst.resize_lights(0);inst.nonrigid_light_transform=false;return;
    }
    unsigned count=0;
    for(unsigned i=0;i<inst.lights.size() && i<gpu_3do_max_lights;++i) {
        if(!(mask&(uint64_t(1)<<i)))continue;
        auto light=inst.lights[i];
        double const x=double(light.local_position[0])-inst.transform[9],
                     y=double(light.local_position[1])-inst.transform[10],
                     z=double(light.local_position[2])-inst.transform[11];
        bool valid=true;
        for(unsigned row=0;row<3;++row) {
            light.local_position[row]=float(inverse[row*3]*x+
                inverse[row*3+1]*y+inverse[row*3+2]*z);
            valid=valid && std::isfinite(light.local_position[row]);
        }
        if(valid)inst.lights[count++]=light;
    }
    inst.resize_lights(count);
    inst.nonrigid_light_transform=count>0 && nonrigid;
}
// Renderer-facing joint reference. Common Thing state and immutable mesh
// snapshots stay in the model packet. Only the matrix is unpacked once per
// joint; no per-joint shared_ptr/vector ownership or 280-byte instance copy.
struct articulated_render_ref {
    union {
        gpu_3do_instance const *ordinary=nullptr;
        gpu_3do_articulated_packet const *packet;
    };
    uint32_t slot=0xffffffffU;
    gpu_3do_matrix34 matrix{};
    explicit articulated_render_ref(gpu_3do_instance const &inst)
        : ordinary(&inst) {}
    articulated_render_ref(gpu_3do_articulated_packet const &packet,uint16_t joint)
        : packet(&packet),slot(joint),
          matrix(unpack_articulated_3do_joint(packet.common.articulated->pose.joints[joint])) {}
    bool compact() const {return slot!=0xffffffffU;}
};
static_assert(sizeof(articulated_render_ref)<=64U,"Compact renderer joint reference grew");
inline gpu_3do_instance const &articulated_render_base(gpu_3do_instance const &i) {return i;}
inline gpu_3do_instance const &articulated_render_base(articulated_render_ref const &i) {
    return i.compact()?i.packet->common:*i.ordinary;
}
inline bool articulated_render_world_lights(gpu_3do_instance const &) {return false;}
inline bool articulated_render_world_lights(articulated_render_ref const &i) {
    return i.compact() && !i.packet->light_masks.empty();
}
inline uint64_t articulated_render_light_mask(gpu_3do_instance const &) {return 0;}
inline uint64_t articulated_render_light_mask(articulated_render_ref const &i) {
    return articulated_render_world_lights(i)?i.packet->light_masks[i.slot]:0;
}
inline uint64_t articulated_render_id(gpu_3do_instance const &i) {return i.id;}
inline uint64_t articulated_render_id(articulated_render_ref const &i) {
    auto const &base=articulated_render_base(i);
    return i.compact()?base.articulated->source->mesh_ids[i.slot]:base.id;
}
inline std::shared_ptr<gpu_3do_geometry const> const &articulated_render_geometry(gpu_3do_instance const &i) {return i.geometry;}
inline std::shared_ptr<gpu_3do_geometry const> const &articulated_render_geometry(articulated_render_ref const &i) {
    auto const &base=articulated_render_base(i);
    return i.compact()?base.articulated->source->mesh_geometry[i.slot]:base.geometry;
}
inline gpu_3do_matrix34 const &articulated_render_transform(gpu_3do_instance const &i) {return i.transform;}
inline gpu_3do_matrix34 const &articulated_render_transform(articulated_render_ref const &i) {
    return i.compact()?i.matrix:i.ordinary->transform;
}
inline uint32_t articulated_render_joint(gpu_3do_instance const &i) {return i.articulated_joint;}
inline uint32_t articulated_render_joint(articulated_render_ref const &i) {
    return i.compact()?i.slot:i.ordinary->articulated_joint;
}
inline std::shared_ptr<gpu_3do_crossing_state const> const &articulated_render_crossing(gpu_3do_instance const &i) {return i.crossing_lighting;}
inline std::shared_ptr<gpu_3do_crossing_state const> const &articulated_render_crossing(articulated_render_ref const &i) {
    return i.compact() && !i.packet->crossing.empty()?i.packet->crossing[i.slot]:articulated_render_base(i).crossing_lighting;
}
// Only for legacy helpers needing a complete value, not collection/storage.
inline gpu_3do_instance const &articulated_render_legacy(gpu_3do_instance const &i) {return i;}
inline gpu_3do_instance articulated_render_legacy(articulated_render_ref const &i) {
    auto out=articulated_render_base(i);
    if(i.compact()) {
        out.id=articulated_render_id(i);
        out.geometry=articulated_render_geometry(i);
        out.transform=i.matrix;
        out.articulated_joint=i.slot;
        out.crossing_lighting=articulated_render_crossing(i);
        if(articulated_render_world_lights(i))
            localize_articulated_world_lights(out,articulated_render_light_mask(i));
    }
    return out;
}
inline void build_articulated_render_refs(
    std::vector<gpu_3do_instance> const &ordinary,
    std::vector<gpu_3do_articulated_packet> const &packets,
    std::vector<articulated_render_ref> &out) {
    out.clear();
    size_t count=ordinary.size();
    for(auto const &packet:packets)count+=packet.visible.size();
    out.reserve(count);
    size_t cursor=0;
    // Native insertion order is authoritative, including equal-depth alpha
    // ties, repeated native meshes and multiple packets at one insertion.
    for(auto const &packet:packets) {
        while(cursor<packet.insertion && cursor<ordinary.size())
            out.emplace_back(ordinary[cursor++]);
        for(auto slot:packet.visible)out.emplace_back(packet,slot);
    }
    while(cursor<ordinary.size())out.emplace_back(ordinary[cursor++]);
}
template<class Read>
bool build_articulated_3do_pose(articulated_3do_source const &source,
                               std::vector<uint8_t> const &active_nodes,
                               Read const &read,articulated_3do_pose &out) {
    if(source.native_nodes.empty() || active_nodes.empty())return false;
    articulated_3do_pose fresh;
    fresh.joints.resize(source.native_nodes.size());
    fresh.active.resize(source.native_nodes.size());
    for(size_t i=0;i<source.native_nodes.size();++i) {
        auto const node=source.native_nodes[i];
        if(node>=active_nodes.size())return false;
        if(!active_nodes[node])continue;
        gpu_3do_matrix34 m{};
        if(!read(node,m) || !gpu_3do_matrix_finite(m))return false;
        fresh.joints[i]=pack_articulated_3do_joint(m);
        fresh.active[i]=1;
    }
    out=std::move(fresh);
    return true;
}
}
