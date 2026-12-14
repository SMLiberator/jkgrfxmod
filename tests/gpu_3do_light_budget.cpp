#include "renderer/gpu_3do_preview.hpp"
#include "renderer/planar_reflection_offscreen_gpu.hpp"
#include <cassert>
#include <array>
using namespace jkgm;
int main() {
    // A zero-light capture record must have no separately allocated
    // payload in the compact build.
    {
        gpu_3do_instance inst{};
        assert(inst.num_lights==0U);
        assert(inst.lights.empty() && inst.lights.capacity()==0U);
        inst.resize_lights(3);
        assert(inst.num_lights==3U);
        for(unsigned i=0;i<inst.num_lights;++i) {
            inst.lights[i].local_position={{float(i),2.0f,3.0f}};
            inst.lights[i].radius=4.0f;
            inst.lights[i].intensity=float(i+5U);
            inst.lights[i].native_id=i+10U;
        }
        auto copied=inst;
        copied.lights[0].intensity=99.0f;
        assert(inst.lights[0].intensity==5.0f);
        std::vector<gpu_3do_instance> queued;
        queued.push_back(std::move(inst));
        queued.emplace_back(); // force possible vector relocation
        assert(queued[0].num_lights==3U);
        assert(queued[0].lights[2].native_id==12U);
        assert(queued[0].lights[2].local_position[0]==2.0f);
        assert(queued[0].lights[2].radius==4.0f);
        assert(queued[0].lights[2].intensity==7.0f);
        assert(queued[1].num_lights==0U);
        queued[0].resize_lights(64);
        assert(queued[0].num_lights==gpu_3do_max_lights);
        assert(queued[0].lights[2].native_id==12U);
        queued[0].resize_lights(0);
        assert(queued[0].num_lights==0U);
        assert(queued[0].lights.empty());
    }
    // Metadata is absent on ordinary meshes; copied snapshots share only
    // immutable data, and replacing one snapshot cannot change another.
    {
        gpu_3do_instance a{};
        assert(!a.sprite_proxy && !a.decal_receiver);
        assert(a.receiver_state().decal_receiver_geoset==0xffffffffU);
        assert(a.receiver_state().decal_receiver_occurrence==0U);
        assert(a.sprite_proxy_state().sprite_occlusion_resource==0U);
        gpu_3do_decal_receiver_state receiver{};
        receiver.decal_receiver_thing=23;
        receiver.decal_receiver_geoset=2;
        receiver.decal_receiver_occurrence=3;
        a.decal_receiver=std::make_shared<gpu_3do_decal_receiver_state const>(receiver);
        gpu_3do_sprite_proxy_state proxy{};
        proxy.sprite_occlusion_resource=42;
        proxy.sprite_occlusion_quad_id=17;
        a.sprite_proxy=std::make_shared<gpu_3do_sprite_proxy_state const>(proxy);
        auto copy=a;
        a.decal_receiver.reset();
        a.sprite_proxy.reset();
        assert(copy.receiver_state().decal_receiver_thing==23U);
        assert(copy.receiver_state().decal_receiver_geoset==2U);
        assert(copy.receiver_state().decal_receiver_occurrence==3U);
        assert(copy.sprite_proxy_state().sprite_occlusion_resource==42U);
        assert(copy.sprite_proxy_state().sprite_occlusion_quad_id==17U);
    }
    // Reuse capacity, never a live geometry or an old instance. Test move
    // assignment too: the planar capture assigns the acquired result.
    {
        std::vector<gpu_3do_instance> pool;
        std::weak_ptr<gpu_3do_geometry const> weak;
        size_t capacity=0;
        {
            planar_reflection_offscreen_gpu result;
            planar_reflection_offscreen_gpu acquired(&pool);
            acquired.nodes.reserve(12);
            auto &node=acquired.nodes.emplace_back();
            node.geometry=std::make_shared<gpu_3do_geometry>();
            weak=node.geometry;
            capacity=acquired.nodes.capacity();
            result=std::move(acquired);
            assert(!weak.expired() && result.nodes.size()==1U);
        }
        assert(weak.expired() && pool.empty() && pool.capacity()==capacity);
        {
            planar_reflection_offscreen_gpu result(&pool);
            assert(result.nodes.empty() && result.nodes.capacity()==capacity);
        }
        assert(pool.empty() && pool.capacity()==capacity);
        std::vector<float> scratch;
        {
            std::vector<float> active;
            reflection_capture_buffer_scope<float> lease(active,&scratch);
            active.push_back(3.0f);
        }
        assert(scratch.empty() && scratch.capacity()>=1U);
    }
    std::array<gpu_3do_light_priority,64> entries{};
    auto result=select_gpu_3do_light_budget(entries,0U,0.0f,0.0f);
    assert(result.count==0U && result.clipped==0U);

    // No reordering or clipping within the existing shader budget.
    for(unsigned i=0;i<64;++i)
        entries[i]={1.0f,100.0f,float(i),i};
    result=select_gpu_3do_light_budget(entries,16U,0.0f,1.0f);
    assert(result.count==16U && result.clipped==0U);
    for(unsigned i=0;i<16;++i)assert(result.indices[i]==i);

    // The 17th light must replace a weak one, not reject the geometry.
    for(unsigned i=0;i<17;++i)
        entries[i]={1.0f,100.0f,1.0f,i};
    entries[0].intensity=0.1f;
    entries[16].intensity=10.0f;
    result=select_gpu_3do_light_budget(entries,17U,0.0f,0.0f);
    assert(result.count==16U && result.clipped==1U);
    for(unsigned i=0;i<16;++i)
        assert(result.indices[i]==i+1U);

    // With attenuation, prefer a nearby light to a distant light.
    for(unsigned i=0;i<17;++i)
        entries[i]={2.0f,100.0f,1.0f,i};
    entries[0].distance_squared=900.0f;
    entries[16].distance_squared=0.0f;
    result=select_gpu_3do_light_budget(entries,17U,2.0f,1.0f);
    assert(result.count==16U && result.clipped==1U);
    for(unsigned i=0;i<16;++i)assert(result.indices[i]==i+1U);

    // All 64 native camera slots remain safe, with exact top 16 retained.
    for(unsigned i=0;i<64;++i)
        entries[i]={float(i+1U),100.0f,0.0f,i};
    result=select_gpu_3do_light_budget(entries,64U,0.0f,0.0f);
    assert(result.count==16U && result.clipped==48U);
    for(unsigned i=0;i<16;++i)assert(result.indices[i]==i+48U);

    // A corrupted native count cannot index beyond the 64-slot array.
    result=select_gpu_3do_light_budget(entries,100U,0.0f,0.0f);
    assert(result.count==16U && result.clipped==48U);

    // Source reorder does not change the native-ID tie-break preference.
    for(unsigned i=0;i<17;++i)
        entries[i]={1.0f,100.0f,0.0f,16U-i};
    result=select_gpu_3do_light_budget(entries,17U,0.0f,0.0f);
    assert(result.clipped==1U);
    assert(result.indices[0]==1U);
    for(unsigned i=1;i<16;++i)assert(result.indices[i]==i+1U);
    return 0;
}
