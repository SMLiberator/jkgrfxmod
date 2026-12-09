#pragma once
#include "model.hpp"
#include <cstdint>
#include <limits>
namespace impostor_helper {
// The reference projection matches experimental's octahedral directions,
// pole basis and 2-pixel capture border. Cropping keeps that pixel grid.
struct Rect {int x=0,y=0,w=0,h=0;};
inline bool overlaps(Rect a,Rect b){return a.x<b.x+b.w&&b.x<a.x+a.w&&a.y<b.y+b.h&&b.y<a.y+a.h;}
inline bool contains(Rect a,Rect b){return a.x<=b.x&&a.y<=b.y&&a.x+a.w>=b.x+b.w&&a.y+a.h>=b.y+b.h;}
inline int area(Rect r){return r.w*r.h;}
struct AtlasView {Vec3 direction{},right{},up{};Rect crop{},packed{};int page=-1;};
struct AtlasLayout {
    int side=0,pageSide=0,pages=0,axis=0;bool upper=false;float span=0,radius=0;
    Vec3 center{};
    std::vector<AtlasView> views;
    uint64_t baselinePixels=0,occupiedPixels=0,allocatedPixels=0;
};
struct AtlasOptions {int axis=6,density=256,maximum=256,fixed=0,padding=2;bool upper=true,vertices=true,adaptive=true;};
inline int captureResolution(float diameter,int density,int maximum){
    int cap=16;while(cap<=maximum/2&&cap<512)cap*=2;
    int side=16;while(side<cap&&double(side)<double(diameter)*density)side*=2;
    return side;
}
inline Vec3 captureDirection(int i,int axis,bool upper){
    if(upper){
        float u=2.0f*(i%axis)/float(axis-1)-1,v=2.0f*(i/axis)/float(axis-1)-1;
        return unit({.5f*(u+v),.5f*(u-v),1-std::max(std::abs(u),std::abs(v))});
    }
    float x=2.0f*(float(i%axis)+.5f)/axis-1,y=2.0f*(float(i/axis)+.5f)/axis-1;
    float z=1-std::abs(x)-std::abs(y);
    if(z<0){float ox=x;x=(1-std::abs(y))*(x<0?-1:1);y=(1-std::abs(ox))*(y<0?-1:1);}
    return unit({x,y,z});
}
inline std::vector<Rect> splitFree(std::vector<Rect> const &free,Rect used){
    std::vector<Rect> next;
    for(auto r:free){
        if(!overlaps(r,used)){next.push_back(r);continue;}
        if(used.x>r.x)next.push_back({r.x,r.y,used.x-r.x,r.h});
        if(used.x+used.w<r.x+r.w)next.push_back({used.x+used.w,r.y,r.x+r.w-used.x-used.w,r.h});
        if(used.y>r.y)next.push_back({r.x,r.y,r.w,used.y-r.y});
        if(used.y+used.h<r.y+r.h)next.push_back({r.x,used.y+used.h,r.w,r.y+r.h-used.y-used.h});
    }
    // Remove contained free rectangles; keep the first identical rectangle.
    std::vector<Rect> clean;
    for(size_t i=0;i<next.size();++i){
        bool redundant=false;
        for(size_t j=0;j<next.size();++j)if(i!=j&&contains(next[j],next[i])&&
            (area(next[j])>area(next[i])||j<i)){redundant=true;break;}
        if(!redundant)clean.push_back(next[i]);
    }
    return clean;
}
inline void packViews(AtlasLayout &a,int pageSide){
    a.pageSide=pageSide;
    std::vector<size_t> order(a.views.size());
    for(size_t i=0;i<order.size();++i)order[i]=i;
    std::stable_sort(order.begin(),order.end(),[&](size_t i,size_t j){
        Rect x=a.views[i].crop,y=a.views[j].crop;
        if(std::max(x.w,x.h)!=std::max(y.w,y.h))return std::max(x.w,x.h)>std::max(y.w,y.h);
        return area(x)>area(y);
    });
    std::vector<std::vector<Rect>> free;
    for(auto i:order){
        auto &v=a.views[i];int page=-1,bestShort=std::numeric_limits<int>::max(),bestLong=bestShort;Rect placement{};
        for(int p=0;p<int(free.size());++p)for(auto r:free[p]){
            if(r.w<v.crop.w||r.h<v.crop.h)continue;
            int sh=std::min(r.w-v.crop.w,r.h-v.crop.h),ln=std::max(r.w-v.crop.w,r.h-v.crop.h);
            if(sh<bestShort||(sh==bestShort&&ln<bestLong)){page=p;bestShort=sh;bestLong=ln;placement={r.x,r.y,v.crop.w,v.crop.h};}
        }
        if(page<0){page=int(free.size());free.push_back({{0,0,pageSide,pageSide}});placement={0,0,v.crop.w,v.crop.h};}
        v.page=page;v.packed=placement;free[page]=splitFree(free[page],placement);
    }
    a.pages=int(free.size());a.allocatedPixels=uint64_t(a.pages)*pageSide*pageSide;
}
inline AtlasLayout makeLayout(Model const &model,AtlasOptions o){
    AtlasLayout a;
    if(model.triangles.empty())return a;
    o.axis=std::clamp(o.axis,2,16);o.padding=std::clamp(o.padding,0,8);
    a.axis=o.axis;a.upper=o.upper;
    a.center=mul(add(model.lo,model.hi),.5f);
    auto half=mul(sub(model.hi,model.lo),.5f);
    a.radius=std::sqrt(dot(half,half));
    if(!(a.radius>0)||!std::isfinite(a.radius))return a;
    a.side=o.fixed?captureResolution(1,o.fixed,o.fixed):captureResolution(2*a.radius,o.density,o.maximum);
    a.span=2*a.radius*float(a.side)/float(a.side-4);
    a.views.reserve(o.axis*o.axis);
    for(int i=0;i<o.axis*o.axis;++i){
        AtlasView v;v.direction=captureDirection(i,o.axis,o.upper);
        auto f=mul(v.direction,-1);
        v.right=unit(cross(f,std::abs(f[2])>.98f?Vec3{0,1,0}:Vec3{0,0,1}));
        v.up=cross(v.right,f);
        float xmin=0,xmax=0,ymin=0,ymax=0;
        if(o.vertices){
            xmin=ymin=std::numeric_limits<float>::infinity();xmax=ymax=-xmin;
            for(auto const &t:model.triangles)for(auto const &vert:t.vertices){
                auto p=sub(vert.position,a.center);
                float x=dot(p,v.right),y=dot(p,v.up);
                xmin=std::min(xmin,x);xmax=std::max(xmax,x);ymin=std::min(ymin,y);ymax=std::max(ymax,y);
            }
        }else{
            for(int k=0;k<3;++k){xmax+=std::abs(v.right[k])*half[k];ymax+=std::abs(v.up[k])*half[k];}
            xmin=-xmax;ymin=-ymax;
        }
        auto pixel=[&](float x){return (.5f+x/a.span)*a.side;};
        int x0=std::clamp(int(std::floor(pixel(xmin)))-o.padding,0,a.side-1);
        int y0=std::clamp(int(std::floor(pixel(ymin)))-o.padding,0,a.side-1);
        int x1=std::clamp(int(std::ceil(pixel(xmax)))+o.padding,x0+1,a.side);
        int y1=std::clamp(int(std::ceil(pixel(ymax)))+o.padding,y0+1,a.side);
        v.crop=o.adaptive?Rect{x0,y0,x1-x0,y1-y0}:Rect{0,0,a.side,a.side};
        a.occupiedPixels+=area(v.crop);a.views.push_back(v);
    }
    a.baselinePixels=uint64_t(a.side)*a.side*a.views.size();
    if(!o.adaptive){
        a.pageSide=a.side;a.pages=int(a.views.size());a.allocatedPixels=a.baselinePixels;
        for(int i=0;i<a.pages;++i){a.views[i].page=i;a.views[i].packed=a.views[i].crop;}
        return a;
    }
    // Test power-of-two page sizes, keep actual allocated texels minimal.
    // Starting with the old side guarantees we never allocate more than
    // the original square array, even for a completely filled atlas.
    AtlasLayout best=a;packViews(best,a.side);
    for(int s=a.side*2;s<=2048;s*=2){
        AtlasLayout candidate=a;packViews(candidate,s);
        if(candidate.allocatedPixels<best.allocatedPixels||
           (candidate.allocatedPixels==best.allocatedPixels&&candidate.pages<best.pages))best=std::move(candidate);
    }
    return best;
}
}
