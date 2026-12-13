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
    // All native camera slots survive; no top-N light selection.
    static_assert(gpu_3do_max_lights==64U,"Native camera capacity");
    gpu_3do_instance all{};
    for(unsigned count: {0U,16U,17U,32U,64U}) {
        all.resize_lights(count);
        assert(all.num_lights==count && all.lights.size()==count);
        for(unsigned i=0;i<count;++i)all.lights[i].native_id=i;
        auto copied=all;
        for(unsigned i=0;i<count;++i)assert(copied.lights[i].native_id==i);
    }
    all.resize_lights(100U);
    assert(all.num_lights==64U && all.lights.size()==64U);
    return 0;
}
