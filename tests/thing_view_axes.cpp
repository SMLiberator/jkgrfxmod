#include "renderer/thing_view_axes.hpp"
#include <cassert>
#include <cmath>
int main() {
    float matrix[12]={2,0,0,0,3,0,0,0,4,1,2,3};
    jkgm::thing_view::axes a; a.matrix=matrix;
    unsigned calls=0;
    auto normalize=[&](float* dst,float const* src) {
        ++calls; float len=std::sqrt(src[0]*src[0]+src[1]*src[1]+src[2]*src[2]);
        for(int i=0;i<3;++i)dst[i]=len?src[i]/len:src[i];
        return len;
    };
    for(int pass=0;pass<20;++pass)for(int axis=0;axis<3;++axis) {
        float out[3]{};a.normalize(out,matrix+axis*3,normalize);
        for(int k=0;k<3;++k)assert(out[k]==(k==axis?1.0f:0.0f));
    }
    assert(calls==3 && a.misses==3 && a.hits==57);
    float out[3]{};a.normalize(out,matrix+9,normalize);
    assert(calls==4 && a.hits==57);
    jkgm::thing_view::axes next;next.matrix=matrix;
    matrix[0]=-2;next.normalize(out,matrix,normalize);
    assert(out[0]==-1 && calls==5 && next.misses==1);
}
