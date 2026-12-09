#pragma once
// CPU-only experimental six-view depth carving and Surface Nets.
#include "impostor_atlas.hpp"
#include <vector>
namespace jkgm {
struct mesh_impostor_depth_view {
    impostor_capture_view capture;
    unsigned side=0;
    std::vector<float> depth; // OpenGL bottom-left order; 1 = uncovered
};
struct mesh_impostor_geometry {
    std::vector<impostor_vec3> positions;
    std::vector<uint32_t> indices;
};
inline mesh_impostor_geometry carve_mesh_impostor(
    impostor_vec3 const &lo,impostor_vec3 const &hi,
    std::array<mesh_impostor_depth_view,6> const &views,unsigned resolution) {
    mesh_impostor_geometry out;
    if(resolution<4 || resolution>32)return out;
    float longest=0.0f;
    for(unsigned k=0;k<3;++k) {
        if(!std::isfinite(lo[k]) || !std::isfinite(hi[k]) || hi[k]<=lo[k])return out;
        longest=(std::max)(longest,hi[k]-lo[k]);
    }
    float const step=longest/float(resolution);
    if(!(step>0.0f) || !std::isfinite(step))return out;
    for(auto const &v:views) {
        if(!v.capture.valid || v.side<16 || v.depth.size()!=size_t(v.side)*v.side ||
           !(v.capture.far_plane>0.0f) || !(v.capture.span>0.0f) ||
           std::none_of(v.depth.begin(),v.depth.end(),[](float z){return z>=0 && z<1;}))
            return out;
    }
    // Isotropic voxels in a proportional bounding box with an empty border.
    std::array<int,3> n{};
    impostor_vec3 origin{};
    for(unsigned k=0;k<3;++k) {
        n[k]=int(std::ceil((hi[k]-lo[k])/step))+3;
        origin[k]=lo[k]-step;
    }
    auto at=[&](int x,int y,int z){return size_t(x)+size_t(n[0])*(size_t(y)+size_t(n[1])*size_t(z));};
    auto point=[&](int x,int y,int z) {
        return impostor_vec3{{origin[0]+x*step,origin[1]+y*step,origin[2]+z*step}};
    };
    size_t const size=size_t(n[0])*n[1]*n[2];
    std::vector<float> field(size,-step);
    // A voxel is allowed only behind all six nearest visible surfaces.
    // Half-cell tolerance avoids eroding features by sampling quantization.
    for(int z=1;z<n[2]-1;++z)for(int y=1;y<n[1]-1;++y)for(int x=1;x<n[0]-1;++x) {
        auto const p=point(x,y,z);
        float f=step;
        for(unsigned k=0;k<3;++k)
            f=(std::min)(f,(std::min)(p[k]-lo[k],hi[k]-p[k])+0.25f*step);
        if(f<=0){field[at(x,y,z)]=f;continue;}
        for(auto const &v:views) {
            auto const q=gpu_3do_native_transform_point(v.capture.matrix,p);
            float const u=0.5f+q[0]/v.capture.span,w=0.5f+q[2]/v.capture.span;
            if(u<0 || u>=1 || w<0 || w>=1){f=-step;break;}
            int const ix=int(u*v.side),iy=int(w*v.side);
            float const depth=v.depth[size_t(iy)*v.side+ix];
            if(!(depth>=0 && depth<1)){f=-step;break;}
            f=(std::min)(f,q[1]-depth*v.capture.far_plane+0.5f*step);
            if(f<=0)break;
        }
        field[at(x,y,z)]=f;
    }
    // One vertex per mixed-sign cell, averaging edge crossings.
    constexpr uint32_t missing=uint32_t(-1);
    std::vector<uint32_t> cells(size,missing);
    for(int z=0;z<n[2]-1;++z)for(int y=0;y<n[1]-1;++y)for(int x=0;x<n[0]-1;++x) {
        float values[8]{};
        unsigned mask=0;
        for(unsigned k=0;k<8;++k) {
            values[k]=field[at(x+int(k&1),y+int((k>>1)&1),z+int(k>>2))];
            if(values[k]>0)mask|=1U<<k;
        }
        if(mask==0 || mask==255)continue;
        impostor_vec3 sum{};
        unsigned count=0;
        for(unsigned k=0;k<8;++k)for(unsigned axis=0;axis<3;++axis) {
            unsigned const bit=1U<<axis;
            if(k&bit)continue;
            unsigned const other=k|bit;
            if((values[k]>0)==(values[other]>0))continue;
            float const frac=values[k]/(values[k]-values[other]);
            for(unsigned d=0;d<3;++d)sum[d]+=float((k>>d)&1)+(d==axis?frac:0);
            ++count;
        }
        if(!count)continue;
        auto p=point(x,y,z);
        for(unsigned k=0;k<3;++k)p[k]+=step*sum[k]/float(count);
        cells[at(x,y,z)]=uint32_t(out.positions.size());
        out.positions.push_back(p);
    }
    // Connect the four adjacent cells for each sign-changing lattice edge.
    for(int z=0;z<n[2]-1;++z)for(int y=0;y<n[1]-1;++y)for(int x=0;x<n[0]-1;++x)
        for(unsigned axis=0;axis<3;++axis) {
            std::array<int,3> p{{x,y,z}},end=p;
            ++end[axis];
            bool const inside=field[at(x,y,z)]>0;
            if(inside==(field[at(end[0],end[1],end[2])]>0))continue;
            unsigned const b=(axis+1)%3,c=(axis+2)%3;
            if(p[b]==0 || p[c]==0)continue;
            auto q=p;--q[b];--q[c];
            uint32_t v0=cells[at(q[0],q[1],q[2])];
            ++q[b];uint32_t v1=cells[at(q[0],q[1],q[2])];
            uint32_t v2=cells[at(x,y,z)];
            q=p;--q[b];uint32_t v3=cells[at(q[0],q[1],q[2])];
            if(v0==missing || v1==missing || v2==missing || v3==missing)continue;
            if(!inside)std::swap(v1,v3);
            out.indices.insert(out.indices.end(),{v0,v1,v2,v0,v2,v3});
        }
    if(out.indices.empty())out.positions.clear();
    return out;
}
} // namespace jkgm
