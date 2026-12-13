#include "renderer/gpu_3do_modelview.hpp"
#include "renderer/articulated_pose_audit.hpp"
#include "renderer/articulated_cached_pose.hpp"
#include "renderer/articulated_pose_targets.hpp"
#include <unordered_map>
#include <array>
#include <cassert>
#include <cmath>
#include <limits>
static bool close(float a,float b,float e=1e-4f)
{
    return std::fabs(a-b)<=e;
}
int main()
{
    using namespace jkgm;
    gpu_3do_matrix34 const identity{{1,0,0, 0,1,0, 0,0,1, 0,0,0}};
    gpu_3do_matrix34 const camera_view{{0,-1,0, 1,0,0, 0,0,1,
                                         -1000,2000,-10}};
    gpu_3do_matrix34 const model{{0,2,0, -1,0,0, 0,0,-3,
                                   1005,2004,12}};
    auto const r=gpu_3do_native_modelview(camera_view,model);
    auto const pos=gpu_3do_native_transform_point(r,{{2,3,4}});
    // Composition must agree with applying two matrices, with only
    // normal single-precision rounding differences.
    auto const first=gpu_3do_native_transform_point(model,{{2,3,4}});
    auto const second=gpu_3do_native_transform_point(camera_view,first);
    for(unsigned i=0;i<3;++i) assert(close(pos[i],second[i],0.0005f));
    auto const left=gpu_3do_native_modelview(identity,model);
    auto const right=gpu_3do_native_modelview(model,identity);
    for(unsigned i=0;i<12;++i) {
        assert(close(left[i],model[i]));
        assert(close(right[i],model[i]));
    }

    // Large absolute coordinates / nearby camera. The composed translation
    // stays small instead of subtracting two huge values in each shader vertex.
    gpu_3do_matrix34 view=identity;
    view[9]=-100000.0f;view[10]=-200000.0f;view[11]=-300000.0f;
    gpu_3do_matrix34 object=identity;
    object[9]=100002.0f;object[10]=200003.0f;object[11]=300004.0f;
    auto const composed=gpu_3do_native_modelview(view,object);
    assert(close(composed[9],2.0f));
    assert(close(composed[10],3.0f));
    assert(close(composed[11],4.0f));
    assert(gpu_3do_matrix_finite(composed));

    // A mirrored matrix must keep its handedness: existing culling logic
    // continues to use the original object transform determinant.
    auto mirrored=object; mirrored[0]=-1;
    auto const mirror_view=gpu_3do_native_modelview(view,mirrored);
    assert(close(mirror_view[0],-1.0f));
    assert(close(mirror_view[9],2.0f));

    // Non-axis-aligned camera and mesh rotation: verify native multiply
    // for *all* basis vectors, not just the translated origin.
    gpu_3do_matrix34 const a{{0.6f,0.8f,0, -0.8f,0.6f,0, 0,0,1,
                               -12.0f,44.0f,-7.0f}};
    gpu_3do_matrix34 const b{{0.8f,0,0.6f, 0,1,0, -0.6f,0,0.8f,
                               3.0f,-15.0f,4.0f}};
    auto const c=gpu_3do_native_modelview(a,b);
    for(auto const p:std::array<std::array<float,3>,4>{{
        {{0,0,0}},{{1,2,3}},{{-12,17,6}},{{30,-15,21}}
    }}) {
        auto const l=gpu_3do_native_transform_point(c,p);
        auto const mid=gpu_3do_native_transform_point(b,p);
        auto const expected=gpu_3do_native_transform_point(a,mid);
        for(unsigned i=0;i<3;++i) assert(close(l[i],expected[i],0.0001f));
    }
    // The fast normal path must accept rigid animation drift and uniform
    // scale, while genuine affine deformation retains the general shader.
    assert(gpu_3do_normal_basis_fast_path(identity));
    assert(gpu_3do_normal_basis_fast_path(mirror_view));
    assert(gpu_3do_normal_basis_fast_path(c));
    auto drift=identity;
    drift[0]=1.00075f; drift[4]=0.9997f; drift[3]=0.00032f;
    assert(!gpu_3do_orthonormal_basis(drift));
    assert(gpu_3do_normal_basis_fast_path(drift));
    auto camera_drift=identity;
    camera_drift[0]=1.00019f; camera_drift[4]=1.00019f;
    auto animated=gpu_3do_native_modelview(camera_drift,drift);
    assert(gpu_3do_normal_basis_fast_path(animated));
    auto uniform=c;
    for(unsigned i=0;i<9;++i)uniform[i]*=3.0f;
    assert(gpu_3do_normal_basis_fast_path(uniform));
    for(unsigned i=0;i<9;++i)uniform[i]*=-0.1f;
    assert(gpu_3do_normal_basis_fast_path(uniform));
    auto nonuniform=identity;
    nonuniform[4]=1.02f;
    assert(!gpu_3do_normal_basis_fast_path(nonuniform));
    auto shear=identity;
    shear[3]=0.02f;
    assert(!gpu_3do_normal_basis_fast_path(shear));
    auto singular=identity;
    singular[0]=0.0f;
    assert(!gpu_3do_normal_basis_fast_path(singular));
    auto invalid=identity;
    invalid[0]=std::numeric_limits<float>::quiet_NaN();
    assert(!gpu_3do_normal_basis_fast_path(invalid));
    invalid[0]=std::numeric_limits<float>::infinity();
    assert(!gpu_3do_normal_basis_fast_path(invalid));

    // Compare normalized fast normals against signed cofactors (the
    // general shader's inverse-transpose direction), including a
    // near-limit Gram error and reflected/uniformly scaled bases.
    using vec=std::array<double,3>;
    auto cross=[](vec const &x,vec const &y) -> vec {
        return {{x[1]*y[2]-x[2]*y[1],x[2]*y[0]-x[0]*y[2],
                 x[0]*y[1]-x[1]*y[0]}};
    };
    auto dot=[](vec const &x,vec const &y) {
        return x[0]*y[0]+x[1]*y[1]+x[2]*y[2];
    };
    auto near_limit=identity;
    near_limit[0]=1.002f; near_limit[4]=0.998f;
    near_limit[3]=0.0048f; near_limit[6]=-0.0048f;
    near_limit[7]=0.0048f;
    for(auto const &basis:std::array<gpu_3do_matrix34,5>{{
        animated,uniform,mirror_view,c,near_limit
    }}) {
        assert(gpu_3do_normal_basis_fast_path(basis));
        vec const r{{basis[0],basis[1],basis[2]}};
        vec const f{{basis[3],basis[4],basis[5]}};
        vec const u{{basis[6],basis[7],basis[8]}};
        vec const cr=cross(f,u),cf=cross(u,r),cu=cross(r,f);
        double const sign=dot(r,cr)<0.0?-1.0:1.0;
        for(int x=-3;x<=3;++x)for(int y=-3;y<=3;++y)
            for(int z=-3;z<=3;++z) {
                if(x==0 && y==0 && z==0)continue;
                vec fast{},exact{};
                for(unsigned i=0;i<3;++i) {
                    fast[i]=r[i]*x+f[i]*y+u[i]*z;
                    exact[i]=sign*(cr[i]*x+cf[i]*y+cu[i]*z);
                }
                auto const error=cross(fast,exact);
                double const angle=std::atan2(std::sqrt(dot(error,error)),
                                               dot(fast,exact));
                assert(angle<0.015); // below 0.86 degrees
            }
    }
    // A fixed local joint remains the same under independently changing
    // world placement, including scale, reflection and affine shear.
    gpu_3do_matrix34 const local{{0.8f,0.6f,0,-0.6f,0.8f,0,0,0,1,2,-3,4}};
    gpu_3do_matrix34 const affine{{-2,0.25f,0,0.5f,3,0.1f,0,0,0.75f,12,-30,80}};
    for(auto const &placement:std::array<gpu_3do_matrix34,5>{{identity,a,b,affine,object}}) {
        gpu_3do_inverse_basis inverse{};
        assert(gpu_3do_invert_placement(placement,inverse));
        auto const world=gpu_3do_native_modelview(placement,local);
        gpu_3do_matrix34 recovered{};
        assert(gpu_3do_extract_local_joint(placement,inverse,world,recovered));
        auto const restored=gpu_3do_restore_world_joint(placement,recovered);
        for(unsigned i=0;i<12;++i) {
            assert(close(recovered[i],local[i],0.0001f));
            assert(close(restored[i],world[i],0.0001f));
        }
    }
    gpu_3do_inverse_basis inverse{};
    assert(!gpu_3do_invert_placement(singular,inverse));
    assert(!gpu_3do_invert_placement(invalid,inverse));
    assert(gpu_3do_invert_placement(affine,inverse));
    gpu_3do_matrix34 recovered{};
    assert(!gpu_3do_extract_local_joint(affine,inverse,invalid,recovered));
    // Stable anchor catches drift that per-frame delta misses. Geometry
    // revision is deliberately not a model pose revision; the caller
    // separately resets on a source/mapping change or restored cut.
    pose_audit_state audit;
    using outcome=pose_audit_outcome;
    assert(audit.observe(100,1,2,3,true,false,false,false,0,0,true)==outcome::waiting);
    assert(audit.observe(3099,1,2,3,true,false,true,true,0,0,true)==outcome::waiting);
    assert(audit.observe(3100,1,2,3,true,false,true,true,0,0,true)==outcome::armed);
    assert(audit.observe(3101,1,2,3,true,false,true,true,0.00001,0.00002,true)==outcome::matched);
    assert(audit.observe(3102,1,2,3,true,false,true,true,0.00001,0.001,true)==outcome::mismatch);
    assert(audit.observe(6102,1,2,3,true,false,true,true,0,0,true)==outcome::armed);
    assert(audit.observe(6103,4,2,3,true,false,true,true,0,1,false)==outcome::waiting);
    assert(!audit.anchored);
    assert(audit.observe(9103,4,2,3,true,false,true,true,0,0,true)==outcome::armed);
    assert(audit.observe(9104,4,2,4,true,true,true,true,0,1,true)==outcome::waiting);
    assert(audit.observe(9105,4,2,5,true,false,true,true,0,0,true)==outcome::waiting);
    assert(audit.observe(12105,4,2,5,true,false,true,true,0,0,true)==outcome::armed);
    assert(audit.observe(12106,4,2,5,true,false,true,false,0,1,true)==outcome::waiting);
    assert(!audit.anchored);
    // Mock x86 address space: read-only target resolution, exact
    // identity checks, local/global symbols, node-only mutation.
    using namespace jkgm::pose_targets;
    std::unordered_map<uintptr_t,uint8_t> mem;
    auto put=[&](uintptr_t at,auto const &v) {
        auto const *b=reinterpret_cast<uint8_t const *>(&v);
        for(size_t i=0;i<sizeof(v);++i)mem[at+i]=b[i];
    };
    auto read=[&](uintptr_t at,void *dst,size_t bytes) {
        auto *b=static_cast<uint8_t *>(dst);
        for(size_t i=0;i<bytes;++i) {
            auto it=mem.find(at+i);
            if(it==mem.end())return false;
            b[i]=it->second;
        }
        return true;
    };
    constexpr uintptr_t ctx=0x10000U,world=0x20000U,models=0x30000U,
                        nodes=0x40000U,table=0x50000U,records=0x60000U;
    put(0x833a10U,uint32_t(world));
    put(world+0x64U,std::array<uint32_t,3>{{2,4,uint32_t(models)}});
    put(models+0x84U+0x20U,uint32_t(1));
    put(models+0x84U+0x54U,std::array<uint32_t,2>{{2,uint32_t(nodes)}});
    put(nodes+0xb4U+0x44U,uint32_t(1));
    std::array<uint32_t,21> authored{};
    put(nodes+0xb4U+0x60U,authored);
    put(ctx+0x498U,uint32_t(5));
    put(ctx+0x98U+2U*16U,cog_vm_fast::value{1,0,0,0});
    put(ctx+0x98U+3U*16U,cog_vm_fast::value{3,1,0,0});
    put(ctx+0x94U,uint32_t(table));
    put(table,uint32_t(records));put(table+8U,uint32_t(1));
    put(records+4U,cog_vm_fast::value{3,1,0,0});
    uint32_t stack_depth=0;assert(depth(read,ctx,stack_depth)&&stack_depth==5);
    node_snapshot before{},after{};
    assert(capture_arguments(read,ctx,stack_depth,3,before));
    assert(before.model==models+0x84U && before.index==1);
    assert(recapture(read,before,after)&&after.transform==before.transform);
    // Mesh index is outside the pose snapshot.
    put(nodes+0xb4U+0x4cU,uint32_t(99));
    assert(recapture(read,before,after)&&after.transform==before.transform);
    authored[7]=123;put(nodes+0xb4U+0x60U,authored);
    assert(recapture(read,before,after)&&after.transform!=before.transform);
    put(models+0x84U+0x20U,uint32_t(99));
    assert(!recapture(read,before,after));
    put(models+0x84U+0x20U,uint32_t(1));
    put(ctx+0x98U+2U*16U,cog_vm_fast::value{1,256,0,0});
    put(0x8b5368U,uint32_t(table));
    assert(capture_arguments(read,ctx,stack_depth,3,before));
    assert(!capture_arguments(read,ctx,stack_depth,6,before));
    cached_draw_pose_stamp stamp{1,2,3,4,5,6,7,0,65};
    auto changed_stamp=stamp;
    assert(stamp==changed_stamp);
    ++changed_stamp.target;assert(!(stamp==changed_stamp));
    // Geometry-only context does not invalidate an otherwise identical pose.
    changed_stamp=stamp;++changed_stamp.mesh;assert(stamp==changed_stamp);
    changed_stamp=stamp;++changed_stamp.uncertainty;assert(!(stamp==changed_stamp));
    changed_stamp=stamp;++changed_stamp.geoset;assert(stamp==changed_stamp);
    changed_stamp=stamp;++changed_stamp.model_pose;assert(!(stamp==changed_stamp));
    changed_stamp=stamp;++changed_stamp.layout;assert(!(stamp==changed_stamp));
    changed_stamp=stamp;++changed_stamp.nodes;assert(!(stamp==changed_stamp));
    std::array<uint32_t,65> cut_test{};
    cut_test[2]=7;cut_test[63]=1;cut_test[64]=9;
    assert(cached_pose_cut_word(cut_test.data(),65,0)==((uint64_t(1)<<2)|(uint64_t(1)<<63)));
    assert(cached_pose_cut_word(cut_test.data(),65,1)==1);
    double max_error=0;
    assert(cached_pose_world_matches(identity,identity,max_error)&&max_error==0);
    auto displaced=identity;displaced[9]=0.01f;
    assert(!cached_pose_world_matches(displaced,identity,max_error)&&max_error>0.009);
    // Root and a drawable child are relevant; disconnected slot 1 is not.
    direct_model_plan procedural_plan{};
    procedural_plan.node_count=3;
    procedural_plan.nodes={{0,0,0},{0x10000U,2,1}};
    procedural_read_buffer procedural_now{};
    std::vector<procedural_rotation> procedural_saved(2);
    assert(procedural_inputs_match(procedural_plan,procedural_now,procedural_saved));
    procedural_now[1][0]=0x3f800000U;
    assert(procedural_inputs_match(procedural_plan,procedural_now,procedural_saved));
    procedural_now[0][0]=0x3f800000U;
    assert(!procedural_inputs_match(procedural_plan,procedural_now,procedural_saved));
    procedural_saved[0]=procedural_now[0];
    assert(procedural_inputs_match(procedural_plan,procedural_now,procedural_saved));
    procedural_now[2][1]=0x42000000U;
    assert(!procedural_inputs_match(procedural_plan,procedural_now,procedural_saved));
    return 0;
}
