#include "renderer/gpu_3do_modelview.hpp"
#include "renderer/articulated_pose_audit.hpp"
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
    return 0;
}
