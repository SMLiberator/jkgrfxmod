#include "renderer/gpu_3do_articulated.hpp"
#include "renderer/native_3do_direct_model.hpp"
#include "renderer/articulated_cached_pose.hpp"
#include "renderer/sprite_decal_moving_receiver.hpp"
#include <cassert>
#include <limits>
#include <cstring>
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
    // Same-frame capture provenance: placement is exact, never borrow a
    // prior frame's palette solely because the model and owner match.
    {
        articulated_capture_pose_stamp stamp{};
        stamp.frame=40;stamp.owner=123;stamp.model=100;stamp.hierarchy=200;
        stamp.geoset=1;stamp.node_count=4;stamp.pose_events=7;
        stamp.uncertainty=8;stamp.topology=9;stamp.cached_kind=3;
        stamp.root={{1,0,0,0,1,0,0,0,1,10,20,30}};
        auto match=[&](uint64_t frame,uint64_t owner,uint32_t model,uint32_t hierarchy,
                       uint32_t geo,uint32_t count,uint64_t pose,uint64_t uncertain,
                       uint64_t topology,gpu_3do_matrix34 const &root) {
            return stamp.matches(frame,owner,model,hierarchy,geo,count,
                                 pose,uncertain,topology,root);
        };
        assert(match(41,123,100,200,1,4,7,8,9,stamp.root));
        assert(!match(42,123,100,200,1,4,7,8,9,stamp.root));
        assert(!match(41,124,100,200,1,4,7,8,9,stamp.root));
        assert(!match(41,123,101,200,1,4,7,8,9,stamp.root));
        assert(!match(41,123,100,201,1,4,7,8,9,stamp.root));
        assert(!match(41,123,100,200,0,4,7,8,9,stamp.root));
        assert(!match(41,123,100,200,1,5,7,8,9,stamp.root));
        assert(!match(41,123,100,200,1,4,8,8,9,stamp.root));
        assert(!match(41,123,100,200,1,4,7,9,9,stamp.root));
        assert(!match(41,123,100,200,1,4,7,8,10,stamp.root));
        auto moved=stamp.root;moved[9]+=1.0f;
        assert(!match(41,123,100,200,1,4,7,8,9,moved));
        moved=stamp.root;moved[0]=-1.0f;
        assert(!match(41,123,100,200,1,4,7,8,9,moved));
    }
    // A sampled local pose preserves world positions as well as rotations,
    // including nonuniform/scaled placement and nonzero joint translation.
    {
        gpu_3do_matrix34 placement{{-2,0,0,1,3,0,0,0,4,120,200,-60}};
        gpu_3do_matrix34 world{{0,1,0,-1,0,0,0,0,1,150,180,-27}};
        gpu_3do_inverse_basis inverse{};
        assert(gpu_3do_invert_placement(placement,inverse));
        gpu_3do_matrix34 local{},reconstructed{};
        assert(gpu_3do_extract_local_joint(placement,inverse,world,local));
        reconstructed=gpu_3do_restore_world_joint(placement,local);
        double error=0;
        assert(cached_pose_world_matches(reconstructed,world,error));
        reconstructed[9]+=0.1f;
        assert(!cached_pose_world_matches(reconstructed,world,error));
    }
    // Time-bucket limiting could update twice in milliseconds around a
    // bucket boundary. A Thing must instead wait a full elapsed interval.
    assert(!fps_limited_sample_due(1999999,1000000,1,1));
    assert(fps_limited_sample_due(2000000,1000000,1,1));
    assert(!fps_limited_sample_due(1000001,1000000,1,1));
    assert(fps_limited_sample_due(1000001,1000000,2,1));
    assert(fps_limited_sample_due(900000,1000000,1,1));
    assert(!fps_limited_sample_due(1016666,1000000,60,60));
    assert(fps_limited_sample_due(1016667,1000000,60,60));
    // An explicitly sampled limiter ignores KEY cursor advancement and
    // unrelated or targeted mesh mutations; source validation is separate
    // from this pose identity, including across GeoSet changes.
    {
    cached_draw_pose_stamp saved{};
    saved.rd=11;saved.model=23;saved.geoset=2;saved.nodes=33;
    saved.mesh=41;saved.target=47;saved.uncertainty=53;
    assert(fps_limited_structure_epochs_match(saved,11,23,2,33,53));
    assert(!fps_limited_structure_epochs_match(saved,12,23,2,33,53));
    assert(!fps_limited_structure_epochs_match(saved,11,24,2,33,53));
    assert(fps_limited_structure_epochs_match(saved,11,23,0,33,53));
    assert(!fps_limited_structure_epochs_match(saved,11,23,2,34,53));
    assert(!fps_limited_structure_epochs_match(saved,11,23,2,33,54));
    saved.mesh++; // another model changed its mesh; still the same pose
    saved.target++; // model-level COG pose edits are sampled, not invalidations
    saved.model_pose++;
    assert(fps_limited_structure_epochs_match(saved,11,23,2,33,53));
    }
    // Geometry epochs and authored GeoSets are not pose identity.
    {
    cached_draw_pose_stamp a{1,2,3,4,5,6,7,0,8},b=a;
    b.mesh=99;b.geoset=3;assert(a==b);
    ++b.model_pose;assert(!(a==b));b=a;++b.layout;assert(!(a==b));
    b=a;++b.target;assert(!(a==b));b=a;++b.uncertainty;assert(!(a==b));
    // A meshless ancestor with nonzero procedural rotation is still posed.
    direct_model_plan idle_plan{};idle_plan.node_count=4;
    idle_plan.nodes={{0,0,0},{0x20000U,2,1}};
    procedural_read_buffer rotations{};
    rotations[0][0]=0x80000000U;assert(idle_draw_authored_rotations(idle_plan,rotations));
    rotations[3][0]=0x3f800000U;assert(idle_draw_authored_rotations(idle_plan,rotations));
    rotations[0][1]=0x3f800000U;assert(!idle_draw_authored_rotations(idle_plan,rotations));
    }
    // The GPU local-joint path composes camera*root*local, while its CPU
    // compatibility rendering uses camera*world. Equivalent affine
    // matrices must be admitted, but diverging poses must fall back.
    {
        gpu_3do_matrix34 camera{{0,1,0,-1,0,0,0,0,1,150,20,-40}};
        gpu_3do_matrix34 root{{0,-1,0,1,0,0,0,0,1,110,-37,5}};
        gpu_3do_matrix34 local{{-2,0,0,0,0.5f,0,0,0,3,2,3,4}};
        auto world=gpu_3do_restore_world_joint(root,local);
        double max_error=0.0;
        assert(articulated_3do_local_view_parity(camera,root,local,world,max_error));
        world[9]+=0.25f;
        assert(!articulated_3do_local_view_parity(camera,root,local,world,max_error));
    }
    // Immutable sampled joint membership can be processed without walking
    // the entire model hierarchy or scanning inactive source slots each draw.
    std::vector<uint16_t> sampled_slots;
    assert(articulated_3do_build_active_slots({0,1,0,1,1},sampled_slots));
    assert((sampled_slots==std::vector<uint16_t>{1,3,4}));
    assert(articulated_3do_build_active_slots({0,0,0},sampled_slots));
    assert(sampled_slots.empty());
    assert(!articulated_3do_build_active_slots({0,2,1},sampled_slots));
    assert(!articulated_3do_build_active_slots(
        std::vector<uint8_t>(65537U,0),sampled_slots));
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
    // A large immutable source must fail before the combined allocations,
    // and must not overwrite an already valid output.
    articulated_3do_limits totals{},small{};
    small.vertices=5;
    auto reason=articulated_3do_preflight(parts,totals,small);
    assert(reason && std::strcmp(reason,"vertex_limit")==0);
    assert(!build_articulated_3do_source(parts,57,source,small));
    assert(source.vertices.size()==6 && source.indices.size()==6);
    assert(!articulated_3do_preflight(parts,totals));
    assert(totals.vertices==6 && totals.indices==6 && totals.groups==2);
    auto clone=triangle(18);
    articulated_3do_source other_source;
    assert(build_articulated_3do_source({{3,&g},{9,&clone}},57,other_source));
    assert(other_source.material_refs.size()==2 &&
           other_source.groups[1].material==18 && source.groups[1].material==17);

    // Full-model prepared references share immutable geometry only while
    // model, frame, mutation epoch and cached DFS layout all agree.
    direct_model_prepared_stamp memo{};
    memo.model=123;memo.frame=7;memo.mutation=42;
    memo.plan.node_count=3;memo.plan.geoset=0;memo.plan.geoset_address=0x7000U;
    memo.plan.nodes={{0x1000U,0,0},{0x2000U,1,1},{0x3000U,2,1}};
    assert(memo.matches(123,7,42,memo.plan));
    assert(!memo.matches(124,7,42,memo.plan));
    assert(!memo.matches(123,8,42,memo.plan));
    assert(memo.matches(123,8,42,memo.plan,64));
    assert(memo.matches(123,71,42,memo.plan,64));
    assert(!memo.matches(123,72,42,memo.plan,64));
    assert(!memo.matches(123,6,42,memo.plan,64)); // frame regression
    assert(!memo.matches(123,8,43,memo.plan,64)); // native mutator epoch
    assert(!memo.matches(123,7,43,memo.plan));
    auto altered=memo.plan;
    altered.nodes[1].mesh=0x4000U;
    assert(!memo.matches(123,7,42,altered));
    altered=memo.plan;altered.nodes[1].depth=2;
    assert(!memo.matches(123,7,42,altered));
    altered=memo.plan;altered.geoset=1;
    assert(!memo.matches(123,7,42,altered));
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

    // Compact frame references preserve alpha tie order and model packet
    // ownership without cloning Thing metadata or geometry snapshots.
    auto shared_source=std::make_shared<articulated_3do_source>(source);
    shared_source->mesh_ids={17,18};
    auto shared_mesh=std::make_shared<gpu_3do_geometry const>(g);
    shared_source->mesh_geometry={shared_mesh,shared_mesh};
    auto state=std::make_shared<articulated_3do_draw_state>();
    state->source=shared_source;state->pose=a;
    std::vector<gpu_3do_instance> ordinary(2);
    ordinary[0].id=100;ordinary[1].id=101;
    std::vector<gpu_3do_articulated_packet> packets(2);
    packets[0].insertion=0;packets[0].common.articulated=state;
    packets[0].common.ambient=0.25f;packets[0].visible={1,0};
    packets[1].insertion=1;packets[1].common.articulated=state;
    packets[1].common.ambient=0.75f;packets[1].visible={0};
    std::vector<articulated_render_ref> refs;
    build_articulated_render_refs(ordinary,packets,refs);
    assert(refs.size()==5);
    assert(articulated_render_id(refs[0])==18 && articulated_render_id(refs[1])==17 &&
           articulated_render_id(refs[2])==100 && articulated_render_id(refs[3])==17 &&
           articulated_render_id(refs[4])==101);
    assert(&articulated_render_base(refs[0])==&packets[0].common &&
           &articulated_render_base(refs[1])==&packets[0].common &&
           &articulated_render_base(refs[3])==&packets[1].common);
    assert(articulated_render_geometry(refs[0])==shared_mesh);
    assert(articulated_render_transform(refs[0])==unpack_articulated_3do_joint(a.joints[1]));
    auto legacy=articulated_render_legacy(refs[3]);
    assert(legacy.id==17 && legacy.articulated_joint==0 && legacy.ambient==0.75f &&
           legacy.geometry==shared_mesh && legacy.articulated==state);
    // Decal-only receivers preserve full-instance expansion identity/order,
    // without expanding packets or borrowing pointers to vector elements.
    packets[0].common.shadow_owner=77;
    packets[0].decal_model=88;
    packets[0].geoset=2;
    packets[0].occurrences={1,2};
    packets[0].decal_mesh_addresses={123,124};
    packets[0].decal_mesh_revisions={456,457};
    ordinary[0].geometry=shared_mesh;
    auto receiver=std::make_shared<gpu_3do_decal_receiver_state>();
    receiver->decal_receiver_thing=99;
    receiver->decal_receiver_model=88;
    receiver->decal_receiver_mesh=123;
    receiver->decal_receiver_revision=456;
    ordinary[0].decal_receiver=receiver;
    ordinary[1].geometry=shared_mesh;
    ordinary[1].decal_receiver=receiver;
    ordinary[1].is_projected_decal=true;
    std::vector<sprite_decal_receiver_view> decal_receivers;
    collect_sprite_decal_receivers(ordinary,packets,decal_receivers);
    assert(decal_receivers.size()==3);
    assert(decal_receivers[0].receiver.decal_receiver_thing==77 &&
           decal_receivers[0].receiver.decal_receiver_mesh==123 &&
           decal_receivers[0].receiver.decal_receiver_revision==456 &&
           decal_receivers[0].receiver.decal_receiver_geoset==2 &&
           decal_receivers[0].receiver.decal_receiver_occurrence==1 &&
           decal_receivers[0].geometry==shared_mesh.get() &&
           decal_receivers[0].transform==unpack_articulated_3do_joint(a.joints[1]));
    assert(decal_receivers[1].receiver.decal_receiver_occurrence==2 &&
           decal_receivers[1].receiver.decal_receiver_mesh==124 &&
           decal_receivers[1].receiver.decal_receiver_revision==457 &&
           decal_receivers[1].transform==unpack_articulated_3do_joint(a.joints[0]) &&
           decal_receivers[2].receiver.decal_receiver_thing==99);
    // The same immutable articulated source can serve another Thing with
    // independent native receiver identity and revision.
    packets[1].common.shadow_owner=78;
    packets[1].decal_model=88;
    packets[1].geoset=3;
    packets[1].occurrences={4};
    packets[1].decal_mesh_addresses={987};
    packets[1].decal_mesh_revisions={654};
    collect_sprite_decal_receivers(ordinary,packets,decal_receivers);
    assert(decal_receivers.size()==4 &&
           decal_receivers[3].geometry==shared_mesh.get() &&
           decal_receivers[3].receiver.decal_receiver_thing==78 &&
           decal_receivers[3].receiver.decal_receiver_mesh==987 &&
           decal_receivers[3].receiver.decal_receiver_revision==654 &&
           decal_receivers[3].receiver.decal_receiver_occurrence==4 &&
           decal_receivers[3].receiver.decal_receiver_geoset==3);
    // Incomplete packet identities are rejected without indexing beyond
    // visible-slot metadata.
    packets[1].decal_mesh_revisions.clear();
    collect_sprite_decal_receivers(ordinary,packets,decal_receivers);
    assert(decal_receivers.size()==3);
    ordinary.reserve(32);
    assert(decal_receivers[2].geometry==shared_mesh.get());
    collect_sprite_decal_receivers(ordinary,{},decal_receivers);
    assert(decal_receivers.size()==1 && decal_receivers[0].receiver.decal_receiver_thing==99);
    // All 64 slots, with holes in the source list and a high-bit light.
    gpu_3do_articulated_packet lit;
    lit.common.resize_lights(64);
    for(unsigned i=0;i<64;++i) {
        auto &l=lit.common.lights[i];
        l.local_position={{1000,0,0}};l.radius=1;l.intensity=1;l.native_id=i;
    }
    lit.common.lights[2].local_position={{1,0,0}};
    lit.common.lights[31].local_position={{2,0,0}};
    lit.common.lights[63].local_position={{101,0,0}};
    gpu_3do_matrix34 left{{1,0,0,0,1,0,0,0,1,0,0,0}},right=left;
    right[9]=100;
    lit.light_masks={articulated_world_light_mask(lit.common.lights,left,1),
                     articulated_world_light_mask(lit.common.lights,right,1)};
    assert(lit.light_masks[0]==((uint64_t(1)<<2)|(uint64_t(1)<<31)));
    assert(lit.light_masks[1]==(uint64_t(1)<<63));
    compact_articulated_world_lights(lit);
    assert(lit.common.num_lights==3 && lit.light_masks[0]==3 && lit.light_masks[1]==4);
    assert(lit.common.lights[0].native_id==2 && lit.common.lights[1].native_id==31 &&
           lit.common.lights[2].native_id==63);
    auto local=lit.common;local.transform=right;
    localize_articulated_world_lights(local,lit.light_masks[1]);
    assert(local.num_lights==1 && local.lights[0].native_id==63 &&
           local.lights[0].local_position[0]==1);
    assert(lit.common.lights[2].local_position[0]==101);
    auto affine=left;affine[0]=-2;affine[3]=1;affine[4]=3;affine[8]=4;
    auto affine_local=lit.common;affine_local.transform=affine;
    localize_articulated_world_lights(affine_local,1);
    assert(affine_local.num_lights==1 && affine_local.nonrigid_light_transform &&
           affine_local.lights[0].local_position[0]==-0.5f);
    auto singular=left;singular[0]=0;
    assert(articulated_world_light_mask(lit.common.lights,singular,1)==0);
    // Full union must preserve high bits after compaction too, not just
    // when they happened to be remapped into the first 32 positions.
    gpu_3do_articulated_packet full;
    full.common.resize_lights(64);
    for(unsigned i=0;i<64;++i) {
        full.common.lights[i].native_id=i;
        full.common.lights[i].local_position={{0,0,0}};
        full.common.lights[i].radius=1;
    }
    full.light_masks={articulated_world_light_mask(full.common.lights,left,1),
                      (uint64_t(1)<<32)|(uint64_t(1)<<63)};
    assert(full.light_masks[0]==~uint64_t(0));
    compact_articulated_world_lights(full);
    assert(full.common.num_lights==64 && full.light_masks[0]==~uint64_t(0) &&
           full.light_masks[1]==((uint64_t(1)<<32)|(uint64_t(1)<<63)));
    auto high=full.common;high.transform=left;
    localize_articulated_world_lights(high,full.light_masks[1]);
    assert(high.num_lights==2 && high.lights[0].native_id==32 &&
           high.lights[1].native_id==63);
    gpu_3do_articulated_packet empty;
    empty.common.resize_lights(1);empty.light_masks={0};
    compact_articulated_world_lights(empty);
    assert(empty.common.num_lights==0 && empty.light_masks.empty());
    // Compact reference exposes the original packet list/mask, while legacy
    // conversion returns an independent mesh-local snapshot.
    packets[0].common.lights=lit.common.lights;
    packets[0].common.num_lights=lit.common.num_lights;
    packets[0].light_masks={3,4};
    build_articulated_render_refs(ordinary,packets,refs);
    assert(articulated_render_world_lights(refs[0]) &&
           articulated_render_light_mask(refs[0])==4 &&
           !articulated_render_world_lights(refs[2]));
    auto legacy_lit=articulated_render_legacy(refs[0]);
    assert(legacy_lit.num_lights==1 && legacy_lit.lights[0].native_id==63 &&
           packets[0].common.num_lights==3);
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
