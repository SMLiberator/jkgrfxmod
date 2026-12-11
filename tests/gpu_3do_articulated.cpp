#include "renderer/gpu_3do_articulated.hpp"
#include "renderer/native_3do_direct_model.hpp"
#include <cassert>
#include <limits>
using namespace jkgm;

static gpu_3do_geometry triangle(uintptr_t material) {
    gpu_3do_geometry g;
    g.vertices.resize(3);
    g.vertices[0].x=1.0f;
    g.vertices[1].y=1.0f;
    g.vertices[2].z=1.0f;
    g.vertices[0].fax=2.0f;
    g.vertices[0].lnz=0.75f;
    g.vertices[0].cr=0.25f;
    g.indices={0,1,2};
    gpu_3do_group group{};
    group.count=3;group.material=material;group.cel=4;
    group.face_type=2;
    group.centroid={{0.25f,0.25f,0.25f}};
    group.bounds_max={{1,1,1}};
    group.plane_count=1;
    g.groups.push_back(group);
    g.face_planes.push_back({{{1,0,0}},{{1,1,1}}});
    g.material_refs.emplace_back(material,4);
    return g;
}
int main() {
    auto g=triangle(17);
    gpu_3do_geometry dummy;
    // Two nodes may reference exactly the same native/cached mesh.
    // They still need independent palette slots.
    std::vector<articulated_3do_part> parts{{0,&dummy},{3,&g},{9,&g}};
    articulated_3do_source source;
    assert(build_articulated_3do_source(parts,57,source));
    assert((source.native_nodes==std::vector<uint32_t>{3,9}));
    assert((source.vertex_joints==std::vector<uint16_t>{0,0,0,1,1,1}));
    assert((source.group_joints==std::vector<uint16_t>{0,1}));
    assert((source.indices==std::vector<uint32_t>{0,1,2,3,4,5}));
    assert((source.joint_index_offsets==std::vector<uint32_t>{0,3}));
    assert(source.vertices[3].x==1 && source.vertices[3].fax==2 &&
           source.vertices[3].lnz==0.75f && source.vertices[3].cr==0.25f);
    assert(source.groups[1].offset==3 && source.groups[1].plane_start==1 &&
           source.groups[1].plane_count==1 && source.groups[1].face_type==2);
    assert(source.groups[1].centroid==g.groups[0].centroid &&
           source.groups[1].bounds_max==g.groups[0].bounds_max);
    assert(source.material_refs.size()==1 && source.face_planes.size()==2);

    // Cloned/retargeted meshes retain their own native material bindings.
    auto clone=triangle(18);
    articulated_3do_source other_source;
    assert(build_articulated_3do_source({{3,&g},{9,&clone}},57,other_source));
    assert(other_source.material_refs.size()==2 &&
           other_source.groups[1].material==18 && source.groups[1].material==17);

    // Original DFS includes meshless parents; a cut skips descendants.
    direct_model_plan plan;
    plan.node_count=57;
    plan.nodes={{0,0,0},{1,3,1},{0,5,1},{2,9,2}};
    std::array<uint32_t,57> cuts{};
    std::vector<uint8_t> active(57);
    auto collect=[&](direct_model_node const &node) {
        active[node.node]=1;return true;
    };
    assert(visit_direct_model_meshes(plan,cuts.data(),collect));
    gpu_3do_matrix34 m{{-2,0,0, 1,3,0, 0,0,4, 5,6,7}};
    articulated_3do_pose a,b;
    unsigned reads=0;
    auto read=[&](uint32_t node,gpu_3do_matrix34 &out) {
        ++reads;out=m;out[9]+=float(node);return true;
    };
    assert(build_articulated_3do_pose(source,active,read,a));
    assert(reads==2 && a.active[0] && a.active[1]);
    assert((a.joints[0].x==std::array<float,4>{{-2,1,0,8}}));
    assert((a.joints[0].y==std::array<float,4>{{0,3,0,6}}));
    assert((a.joints[0].z==std::array<float,4>{{0,0,4,7}}));
    assert(a.joints[1].x[3]==14);
    auto native=m;native[9]+=9;
    assert(unpack_articulated_3do_joint(a.joints[1])==native);
    gpu_3do_matrix34 camera{{0,1,0,-1,0,0,0,0,1,20,30,40}};
    auto view=gpu_3do_native_modelview(camera,native);
    assert(unpack_articulated_3do_joint(pack_articulated_3do_joint(view))==view);
    m[9]=100;
    assert(build_articulated_3do_pose(source,active,read,b));
    assert(b.joints[0].x[3]==103 && a.joints[0].x[3]==8);

    // No read of cut or unreachable native joints, even if their
    // matrices would be stale/invalid. Geometry is not rebuilt.
    cuts[5]=1;
    std::fill(active.begin(),active.end(),uint8_t(0));
    assert(visit_direct_model_meshes(plan,cuts.data(),collect));
    reads=0;
    assert(build_articulated_3do_pose(source,active,read,b));
    assert(reads==1 && b.active[0] && !b.active[1]);
    assert((b.joints[1].x==std::array<float,4>{}));
    m[0]=std::numeric_limits<float>::quiet_NaN();
    assert(!build_articulated_3do_pose(source,active,read,b));
    assert(b.joints[0].x[3]==103 && !b.active[1]);
    assert(!build_articulated_3do_pose(source,active,
        [](uint32_t,gpu_3do_matrix34 &){return false;},b));

    // Transactional source rejection: malformed indices, ranges, node
    // identities, and size caps must not replace a valid source.
    auto invalid=g;invalid.indices[2]=3;
    assert(!build_articulated_3do_source({{3,&invalid}},57,source));
    invalid=g;invalid.groups[0].plane_count=2;
    assert(!build_articulated_3do_source({{3,&invalid}},57,source));
    assert(!build_articulated_3do_source({{3,&g},{3,&g}},57,source));
    assert(!build_articulated_3do_source({{57,&g}},57,source));
    assert(!build_articulated_3do_source(parts,57,source,{5,6,2,2}));
    assert(source.vertices.size()==6 && source.native_nodes.size()==2);
}
