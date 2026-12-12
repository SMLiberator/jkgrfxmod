#pragma once
// JK native rdMatrix34: right/forward/up/translation stored as 4 vec3.
// Match rdMatrix_Multiply34(camera.orient, jointPlacement) *once per instance*
// rather than doing world-transform then camera subtraction for each GPU vertex.
// Each component follows the native ordering of float operations, which also
// avoids cancellation when both the camera and objects have large coordinates.
#include <array>
#include <cmath>
namespace jkgm {
    using gpu_3do_matrix34=std::array<float,12>;
    inline gpu_3do_matrix34 gpu_3do_native_modelview(
        gpu_3do_matrix34 const &a,gpu_3do_matrix34 const &b)
    {
        gpu_3do_matrix34 c{};
        // Same formula/evaluation order as JK's rdMatrix_Multiply34.
        c[0]=(a[6]*b[2])+(b[1]*a[3])+(b[0]*a[0]);
        c[1]=(a[1]*b[0])+(a[4]*b[1])+(a[7]*b[2]);
        c[2]=(a[2]*b[0])+(a[8]*b[2])+(a[5]*b[1]);

        c[3]=(b[3]*a[0])+(b[5]*a[6])+(b[4]*a[3]);
        c[4]=(b[5]*a[7])+(b[4]*a[4])+(b[3]*a[1]);
        c[5]=(b[5]*a[8])+(a[5]*b[4])+(b[3]*a[2]);

        c[6]=(b[6]*a[0])+(b[7]*a[3])+(b[8]*a[6]);
        c[7]=(b[6]*a[1])+(b[7]*a[4])+(b[8]*a[7]);
        c[8]=(b[8]*a[8])+(b[6]*a[2])+(b[7]*a[5]);

        c[9]=(b[9]*a[0])+(b[11]*a[6])+(b[10]*a[3])+a[9];
        c[10]=(b[9]*a[1])+(b[10]*a[4])+(b[11]*a[7])+a[10];
        c[11]=(b[10]*a[5])+(b[9]*a[2])+(b[11]*a[8])+a[11];
        return c;
    }
    inline bool gpu_3do_matrix_finite(gpu_3do_matrix34 const &m)
    {
        for(float v:m) if(!std::isfinite(v)) return false;
        return true;
    }
    // Factor native world-joint matrices relative to the exact placement
    // passed to rdModel3_Draw. Invert the linear basis once per Thing,
    // not once per joint. Subtract translations before multiplying to
    // avoid cancellation in large-world coordinates.
    using gpu_3do_inverse_basis=std::array<double,9>; // row-major
    inline bool gpu_3do_invert_placement(gpu_3do_matrix34 const &p,
                                       gpu_3do_inverse_basis &out)
    {
        if(!gpu_3do_matrix_finite(p))return false;
        double const a=p[0],b=p[3],c=p[6],d=p[1],e=p[4],f=p[7],
                     g=p[2],h=p[5],i=p[8];
        gpu_3do_inverse_basis inv{{e*i-f*h,c*h-b*i,b*f-c*e,
                                   f*g-d*i,a*i-c*g,c*d-a*f,
                                   d*h-e*g,b*g-a*h,a*e-b*d}};
        double const det=a*inv[0]+b*inv[3]+c*inv[6];
        double scale=0;
        for(unsigned k=0;k<9;++k)if(std::abs(double(p[k]))>scale)scale=std::abs(double(p[k]));
        if(!std::isfinite(det) || scale==0 || std::abs(det)<=1e-10*scale*scale*scale)return false;
        for(double &v:inv) {v/=det;if(!std::isfinite(v))return false;}
        out=inv;
        return true;
    }
    inline bool gpu_3do_extract_local_joint(gpu_3do_matrix34 const &placement,
        gpu_3do_inverse_basis const &inverse,gpu_3do_matrix34 const &world,
        gpu_3do_matrix34 &local)
    {
        if(!gpu_3do_matrix_finite(world))return false;
        for(unsigned col=0;col<4;++col) {
            unsigned const k=col*3;
            double const x=double(world[k])-(col==3?double(placement[9]):0.0);
            double const y=double(world[k+1])-(col==3?double(placement[10]):0.0);
            double const z=double(world[k+2])-(col==3?double(placement[11]):0.0);
            for(unsigned row=0;row<3;++row)
                local[k+row]=float(inverse[row*3]*x+inverse[row*3+1]*y+inverse[row*3+2]*z);
        }
        return gpu_3do_matrix_finite(local);
    }
    inline gpu_3do_matrix34 gpu_3do_restore_world_joint(
        gpu_3do_matrix34 const &placement,gpu_3do_matrix34 const &local)
    {
        gpu_3do_matrix34 world{};
        for(unsigned col=0;col<4;++col)for(unsigned row=0;row<3;++row)
            world[col*3+row]=float(double(placement[row])*local[col*3]+
                double(placement[row+3])*local[col*3+1]+
                double(placement[row+6])*local[col*3+2]+
                (col==3?double(placement[row+9]):0.0));
        return world;
    }
    // Orthogonal unit columns (including mirrors) have the same direction
    // as their inverse-transpose. Reject scale/shear and invalid bases.
    // Use a small tolerance only for native floating-point rotation drift.
    inline bool gpu_3do_orthonormal_basis(gpu_3do_matrix34 const &m,
                                           float tolerance=0.001f)
    {
        for(int a=0;a<3;++a)for(int b=a;b<3;++b) {
            float const d=m[a*3]*m[b*3]+m[a*3+1]*m[b*3+1]+m[a*3+2]*m[b*3+2];
            if(!std::isfinite(d) || std::abs(d-(a==b?1.0f:0.0f))>tolerance)
                return false;
        }
        return true;
    }
    // Normal directions only depend on the shape of the basis, not its
    // absolute scale. A uniform-scale orthogonal basis (including mirrors)
    // is equivalent to its inverse-transpose after normalizing the result.
    // Accept small native animation/camera drift using the relative Gram
    // matrix error. Keep the strict unit test above for independent audits.
    inline constexpr float gpu_3do_normal_basis_tolerance=0.005f;
    inline bool gpu_3do_normal_basis_fast_path(gpu_3do_matrix34 const &m)
    {
        float const aa=m[0]*m[0]+m[1]*m[1]+m[2]*m[2];
        float const bb=m[3]*m[3]+m[4]*m[4]+m[5]*m[5];
        float const cc=m[6]*m[6]+m[7]*m[7]+m[8]*m[8];
        float const mean=(aa+bb+cc)*(1.0f/3.0f);
        // Extreme/invalid scales retain the existing cofactor/singular
        // fallback and its normalization guards.
        if(!std::isfinite(mean) || mean<1e-4f || mean>1e4f)
            return false;
        float const limit=mean*gpu_3do_normal_basis_tolerance;
        if(std::abs(aa-mean)>limit || std::abs(bb-mean)>limit ||
           std::abs(cc-mean)>limit)
            return false;
        float const ab=m[0]*m[3]+m[1]*m[4]+m[2]*m[5];
        float const ac=m[0]*m[6]+m[1]*m[7]+m[2]*m[8];
        float const bc=m[3]*m[6]+m[4]*m[7]+m[5]*m[8];
        return std::abs(ab)<=limit && std::abs(ac)<=limit &&
               std::abs(bc)<=limit;
    }
    inline std::array<float,3> gpu_3do_native_transform_point(
        gpu_3do_matrix34 const &m,std::array<float,3> const &v)
    {
        return {{
            (m[3]*v[1]+m[6]*v[2]+m[0]*v[0])+m[9],
            (m[4]*v[1]+m[7]*v[2]+m[1]*v[0])+m[10],
            (m[8]*v[2]+m[5]*v[1]+m[2]*v[0])+m[11]
        }};
    }
}
