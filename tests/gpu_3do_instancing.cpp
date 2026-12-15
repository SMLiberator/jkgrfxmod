#include "renderer/gpu_3do_instancing.hpp"
#include <cassert>
#include <limits>
#include <memory>
#include <vector>

using namespace jkgm;

int main() {
    {
        using R=gpu_3do_instancing_rejection;
        auto bit=gpu_3do_instancing_rejection_bit;
        uint32_t const shared=bit(R::specular)|bit(R::normal_map)|
            bit(R::surface_map)|bit(R::environment_map)|
            bit(R::matcap)|bit(R::clearcoat);
        assert(gpu_3do_instancing_material_policy(shared,false,0)==shared);
        assert(gpu_3do_instancing_material_policy(shared,true,0)==0U);
        assert(gpu_3do_instancing_material_policy(shared,true,7)==0U);
        for(int mode:{4,5,6})
            assert(gpu_3do_instancing_material_policy(shared,true,mode)==
                   bit(R::local_probe));
        assert(gpu_3do_instancing_material_policy(
            shared|bit(R::displacement),true,7)==bit(R::displacement));
        assert(gpu_3do_instancing_material_policy(
            shared|bit(R::per_thing_lights),true,0)==bit(R::per_thing_lights));
    }
    {
        // Shared sun uniforms do not require an individual alpha draw.
        // Preserve the previous rejection when the experiment is off.
        for(bool enabled:{false,true}) {
            assert(gpu_3do_alpha_instancing_specular_allowed(enabled,0.f,true,true));
            assert(gpu_3do_alpha_instancing_specular_allowed(enabled,1.f,false,false));
            assert(!gpu_3do_alpha_instancing_specular_allowed(enabled,1.f,false,true));
            assert(!gpu_3do_alpha_instancing_specular_allowed(enabled,1.f,true,true));
            assert(gpu_3do_alpha_instancing_specular_allowed(enabled,1.f,true,false)==enabled);
        }
    }
    {
        std::array<float,12> const matrix{{1,2,3,4,5,6,7,8,9,10,11,12}};
        auto const rows=gpu_3do_instance_transform_texels(matrix);
        for(size_t row=0;row<3U;++row)
            for(size_t col=0;col<4U;++col)
                assert(rows[row][col]==matrix[col*3U+row]);
        assert(gpu_3do_instance_buffer_can_fit(10U,5U,35U));
        assert(!gpu_3do_instance_buffer_can_fit(10U,5U,34U));
        assert(!gpu_3do_instance_buffer_can_fit(10U,0U,29U));
        assert(!gpu_3do_instance_buffer_can_fit(16777217U,0U,100000000U));
    }
    // Filename is purposefully absent from the identity key. CloneModel can
    // retain "gen_empty.3do" while every mesh/material is independently edited.
    char const *filename="gen_empty.3do";
    assert(filename[0]=='g');
    auto shared=std::make_shared<gpu_3do_geometry>();
    shared->groups.emplace_back();
    gpu_3do_instance a{},b{};
    a.id=b.id=71U;
    a.geometry=b.geometry=shared;
    assert(gpu_3do_instancing_conservative_candidate(
        a,shared->groups[0],gpu_3do_alpha_mode::solid,false));
    // Alpha masking stays in the opaque depth-writing pass, and permits
    // instancing of identical geometry, preserving shader cutoff behavior.
    assert(gpu_3do_instancing_opaque_policy(gpu_3do_alpha_mode::solid));
    assert(gpu_3do_instancing_opaque_policy(gpu_3do_alpha_mode::masked));
    assert(gpu_3do_draws_in_pass(gpu_3do_alpha_mode::masked,false));
    assert(!gpu_3do_draws_in_pass(gpu_3do_alpha_mode::masked,true));
    assert(gpu_3do_fragment_visible(
        gpu_3do_alpha_mode::masked,false,0.6f,0.5f));
    assert(!gpu_3do_fragment_visible(
        gpu_3do_alpha_mode::masked,false,0.4f,0.5f));
    // Authored material dithering shares screen-space coverage across
    // instances, unlike a per-Thing fade with its own opacity/state.
    auto const dithered=gpu_3do_alpha_mode::dithered;
    assert(gpu_3do_instancing_opaque_policy(dithered));
    assert(gpu_3do_instancing_conservative_candidate(a,shared->groups[0],dithered,false));
    assert(gpu_3do_draws_in_pass(dithered,false));
    assert(!gpu_3do_draws_in_pass(dithered,true));
    assert(gpu_3do_fragment_visible(dithered,false,0.5f,0.5f,0U,0U));
    assert(!gpu_3do_fragment_visible(dithered,false,0.5f,0.5f,1U,0U));
    auto faded=a;faded.thing_dither=true;faded.thing_opacity=0.5f;
    assert(!gpu_3do_instancing_conservative_candidate(faded,shared->groups[0],dithered,false));
    faded.thing_opacity=1.0f;
    assert(!gpu_3do_instancing_conservative_candidate(faded,shared->groups[0],dithered,false));
    for(auto policy:{gpu_3do_alpha_mode::mixed,
                     gpu_3do_alpha_mode::blend_only}) {
        assert(!gpu_3do_instancing_conservative_candidate(
            a,shared->groups[0],policy,false));
    }
    // JK's translucent face bit remains an independent blocker.
    gpu_3do_group translucent_face=shared->groups[0];
    translucent_face.face_type=0x2U;
    assert(!gpu_3do_instancing_conservative_candidate(
        a,translucent_face,gpu_3do_alpha_mode::masked,false));
    assert(!gpu_3do_instancing_conservative_candidate(
        a,shared->groups[0],gpu_3do_alpha_mode::masked,true));
    std::array<uint32_t,11> state{},other_state{},mirrored{};
    assert(gpu_3do_instancing_capture_state(a,false,state));
    assert(gpu_3do_instancing_capture_state(b,false,other_state));
    assert(state==other_state);
    auto ambient=b;
    ambient.ambient=0.5f;
    assert(gpu_3do_instancing_capture_state(ambient,false,other_state));
    assert(state!=other_state);
    ambient=b;ambient.colormap_tint[0]=0.75f;
    assert(gpu_3do_instancing_capture_state(ambient,false,other_state));
    assert(state!=other_state);
    ambient=b;ambient.sector_tint[1]=0.2f;
    assert(gpu_3do_instancing_capture_state(ambient,false,other_state));
    assert(state!=other_state);
    assert(gpu_3do_instancing_capture_state(a,true,mirrored));
    assert(state!=mirrored);
    // Matching geometry is insufficient for alpha sorting, reflection
    // matrices, per-Thing point lights, active COG fades or 3DO mutations.
    assert(!gpu_3do_instancing_conservative_candidate(
        a,shared->groups[0],gpu_3do_alpha_mode::mixed,false));
    assert(!gpu_3do_instancing_conservative_candidate(
        a,shared->groups[0],gpu_3do_alpha_mode::solid,true));
    ambient=a;ambient.num_lights=1;
    assert(!gpu_3do_instancing_conservative_candidate(
        ambient,shared->groups[0],gpu_3do_alpha_mode::solid,false));
    ambient=a;ambient.thing_opacity=0.5f;
    assert(!gpu_3do_instancing_conservative_candidate(
        ambient,shared->groups[0],gpu_3do_alpha_mode::solid,false));
    ambient=a;ambient.is_sprite_quad=true;
    assert(!gpu_3do_instancing_conservative_candidate(
        ambient,shared->groups[0],gpu_3do_alpha_mode::solid,false));
    ambient=a;ambient.ambient=(std::numeric_limits<float>::quiet_NaN)();
    assert(!gpu_3do_instancing_capture_state(ambient,false,mirrored));
    // Direct collector: exact mesh/state classification, indexed group
    // slots, material/policy variants, duplicate guard and frame reset.
    {
        struct member { size_t instance_index; };
        gpu_3do_indexed_instancing_collector<member> collector;
        collector.reset();
        size_t const mesh=collector.classify(
            a.id,reinterpret_cast<uintptr_t>(a.geometry.get()),state,2U);
        assert(collector.classify(a.id,reinterpret_cast<uintptr_t>(a.geometry.get()),state,2U)==mesh);
        auto &layout=collector.collection_layout(mesh);
        assert(layout.size()==2U && layout[0].material==0U && layout[0].slot==0U);
        layout[0].material=0x1000U;
        layout[0].policy=gpu_3do_alpha_mode::masked;
        layout[0].slot=17U;
        assert(collector.collection_layout(mesh)[0].slot==17U);
        assert(collector.collection_layout(mesh)[1].material==0U);
        auto alternate_state=state;
        ++alternate_state[0];
        size_t const other=collector.classify(
            a.id,reinterpret_cast<uintptr_t>(a.geometry.get()),alternate_state,2U);
        assert(other!=mesh);
        assert(collector.classify(a.id+1U,reinterpret_cast<uintptr_t>(a.geometry.get()),state,2U)!=mesh);
        assert(collector.classify(a.id,reinterpret_cast<uintptr_t>(a.geometry.get())+1U,state,2U)!=mesh);
        size_t evaluations=0U;
        auto yes=[&] { ++evaluations; return true; };
        auto no=[&] { ++evaluations; return false; };
        auto const solid=gpu_3do_alpha_mode::solid;
        auto const masked=gpu_3do_alpha_mode::masked;
        size_t const slot=collector.find_range(mesh,0U,0x1000U,solid,yes);
        assert(collector.find_range(mesh,0U,0x1000U,solid,no)==slot);
        assert(evaluations==1U);
        assert(collector.append(slot,{1U}));
        assert(!collector.append(slot,{1U}));
        assert(collector.append(slot,{3U}));
        assert(!collector.append(slot,{2U}));
        assert(collector.range(slot).members.size()==2U);
        gpu_3do_geometry partition_geo;
        partition_geo.groups.resize(2U);
        partition_geo.face_planes.resize(2U);
        partition_geo.groups[0].count=3U;
        partition_geo.groups[0].plane_count=1U;
        partition_geo.groups[1].count=3U;
        std::vector<size_t> const partition_order{1U,0U};
        collector.mark_collection_slot(mesh,0U,slot);
        auto const &partition=collector.fast_layout(mesh,partition_geo,partition_order);
        assert(partition.anchored.size()==1U && partition.remaining.size()==1U);
        assert(partition.anchored[0].group_index==0U &&
               partition.anchored[0].slot==slot &&
               partition.anchored[0].plane_count==1U);
        assert(partition.remaining[0]==1U);
        auto const second_slot=collector.find_range(mesh,1U,0x1000U,solid,yes);
        assert(collector.append(second_slot,{3U}));
        collector.collection_layout(mesh)[1].material=0x1000U;
        collector.mark_collection_slot(mesh,1U,second_slot);
        auto const &updated=collector.fast_layout(mesh,partition_geo,partition_order);
        assert(updated.anchored.size()==2U && updated.remaining.empty());
        assert(updated.anchored[0].group_index==1U && updated.anchored[1].group_index==0U);
        assert(collector.find_range(mesh,1U,0x1000U,solid,yes)!=slot);
        assert(collector.find_range(mesh,0U,0x2000U,solid,yes)!=slot);
        auto const masked_slot=collector.find_range(mesh,0U,0x1000U,masked,yes);
        auto const dithered_slot=collector.find_range(mesh,0U,0x1000U,dithered,yes);
        assert(masked_slot!=slot && dithered_slot!=slot && dithered_slot!=masked_slot);
        assert(collector.append(dithered_slot,{1U}));
        assert(collector.append(dithered_slot,{3U}));
        assert(collector.find_range(other,0U,0x1000U,solid,yes)!=slot);
        size_t const rejected=collector.find_range(mesh,0U,0x3000U,solid,no);
        assert(!collector.append(rejected,{4U}));
        assert(collector.find_range(mesh,0U,0x3000U,solid,yes)==rejected);
        assert(!collector.append(rejected,{5U}));
        assert(collector.find_range(mesh,0U,0x1000U,solid,yes)==slot);
        collector.reset();
        auto const fresh=collector.classify(a.id,reinterpret_cast<uintptr_t>(a.geometry.get()),state,2U);
        assert(collector.collection_layout(fresh)[0].material==0U);
        assert(collector.collection_layout(fresh)[0].slot==0U);
        auto const fresh_slot=collector.find_range(fresh,0U,0x1000U,solid,yes);
        assert(collector.range(fresh_slot).members.empty());
        assert(collector.append(fresh_slot,{0U}));
    }

    // SIMD lanes classify different groups. Exact edge-on and near-edge
    // lanes must not be classified without the original face test.
    {
        struct simd_test_member { size_t instance_index; };
        using collector_type=gpu_3do_indexed_instancing_collector<simd_test_member>;
        collector_type::fast_plane_block block{};
        block.nx={{1,1,1,1}};
        block.d={{-2,2,0,0.00001f}};
        auto const result=block.classify({{0,0,0}},0.0001f);
        assert(result.facing==1U && result.uncertain==12U);
        collector_type collector;
        gpu_3do_geometry geo;
        geo.groups.resize(7U);
        geo.face_planes.resize(8U);
        std::vector<size_t> order{0,1,2,3,4,5,6};
        auto const mesh=collector.classify(1,1,{},7U);
        auto &layout=collector.collection_layout(mesh);
        for(size_t i=0;i<7U;++i) {
            geo.groups[i].count=3U;
            geo.groups[i].plane_start=uint32_t(i);
            geo.groups[i].plane_count=1U;
            geo.face_planes[i].normal={{1,0,0}};
            geo.face_planes[i].anchor={{float(i)-3,0,0}};
            layout[i].material=1U;
            collector.mark_collection_slot(mesh,i,i+1U);
        }
        geo.groups[1].face_type=1U; // double-sided
        geo.groups[6].plane_count=2U; // multi-plane
        auto const &fast=collector.fast_layout(mesh,geo,order,true);
        if(collector_type::simd_backfaces_supported) {
            assert(fast.plane_blocks.size()==1U);
            assert(fast.scalar_indices.size()==3U);
            auto const &b=fast.plane_blocks[0];
            assert((b.indices==std::array<size_t,4>{{0,2,3,4}}));
            auto const eye=std::array<float,3>{{0,0,0}};
            auto const test=prepare_gpu_3do_face_plane_test(geo,eye,true);
            auto const masks=b.classify(eye,test.margin);
            assert(masks.facing==3U && masks.uncertain==4U);
            collector.reset();
            auto const fresh=collector.classify(1,1,{},7U);
            collector.collection_layout(fresh);
            auto const &cleared=collector.fast_layout(fresh,geo,order,true);
            assert(cleared.plane_blocks.empty() && cleared.remaining.size()==7U);
        }
    }
    // Stress the actual collector with repeated Things and exact range variants.
    {
        struct member { size_t instance_index; };
        gpu_3do_indexed_instancing_collector<member> collector;
        for(unsigned pass=0;pass<3U;++pass) {
            collector.reset();
            auto mesh=collector.classify(a.id,reinterpret_cast<uintptr_t>(a.geometry.get()),state,1U);
            auto solid=collector.find_range(mesh,0U,0x1000U,gpu_3do_alpha_mode::solid,[]{return true;});
            auto masked=collector.find_range(mesh,0U,0x1000U,gpu_3do_alpha_mode::masked,[]{return true;});
            auto other=collector.find_range(mesh,0U,0x2000U,gpu_3do_alpha_mode::solid,[]{return true;});
            assert(solid!=masked && solid!=other && masked!=other);
            for(size_t i=0;i<512U;++i) {
                assert(collector.append(solid,{i}));
                assert(!collector.append(solid,{i}));
                assert(collector.append(masked,{i}));
                assert(collector.append(other,{i}));
            }
            assert(collector.range(solid).members.size()==512U);
            assert(collector.range(masked).members.size()==512U);
            assert(collector.range(other).members.size()==512U);
        }
    }
    return 0;
}
