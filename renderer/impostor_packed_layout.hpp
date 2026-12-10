#pragma once
#include "impostor_atlas.hpp"
#include <vector>
#include <limits>
namespace jkgm {
struct impostor_rect {int x=0,y=0,w=0,h=0;};
inline int impostor_rect_area(impostor_rect r){return r.w*r.h;}
inline bool impostor_rect_overlaps(impostor_rect a,impostor_rect b){
    return a.x<b.x+b.w && b.x<a.x+a.w && a.y<b.y+b.h && b.y<a.y+a.h;
}
inline bool impostor_rect_contains(impostor_rect a,impostor_rect b){
    return a.x<=b.x && a.y<=b.y && a.x+a.w>=b.x+b.w && a.y+a.h>=b.y+b.h;
}
inline std::vector<impostor_rect> impostor_split_free(std::vector<impostor_rect> const &free,impostor_rect used){
    std::vector<impostor_rect> next;
    for(auto r:free){
        if(!impostor_rect_overlaps(r,used)){next.push_back(r);continue;}
        if(used.x>r.x)next.push_back({r.x,r.y,used.x-r.x,r.h});
        if(used.x+used.w<r.x+r.w)next.push_back({used.x+used.w,r.y,r.x+r.w-used.x-used.w,r.h});
        if(used.y>r.y)next.push_back({r.x,r.y,r.w,used.y-r.y});
        if(used.y+used.h<r.y+r.h)next.push_back({r.x,used.y+used.h,r.w,r.y+r.h-used.y-used.h});
    }
    std::vector<impostor_rect> clean;
    for(size_t i=0;i<next.size();++i){
        bool redundant=false;
        for(size_t j=0;j<next.size();++j)if(i!=j && impostor_rect_contains(next[j],next[i]) &&
            (impostor_rect_area(next[j])>impostor_rect_area(next[i]) || j<i)){redundant=true;break;}
        if(!redundant)clean.push_back(next[i]);
    }
    return clean;
}
struct impostor_packed_view {impostor_rect crop{},placed{};int page=0;};
struct impostor_packed_layout {
    int side=0,pages=0;
    std::vector<impostor_packed_view> views;
    uint64_t pixels() const{return uint64_t(side)*side*pages;}
};
inline impostor_packed_layout impostor_pack_views(std::vector<impostor_rect> const &crops,int side){
    impostor_packed_layout a{};a.side=side;a.views.resize(crops.size());
    std::vector<size_t> order(crops.size());
    for(size_t i=0;i<order.size();++i)order[i]=i;
    std::stable_sort(order.begin(),order.end(),[&](size_t i,size_t j){
        auto x=crops[i],y=crops[j];
        int xx=(std::max)(x.w,x.h),yy=(std::max)(y.w,y.h);
        return xx!=yy?xx>yy:impostor_rect_area(x)>impostor_rect_area(y);
    });
    std::vector<std::vector<impostor_rect>> free;
    for(auto i:order){
        auto c=crops[i];int page=-1,best=(std::numeric_limits<int>::max)(),longest=best;
        impostor_rect place{};
        for(int p=0;p<int(free.size());++p)for(auto r:free[p]){
            if(r.w<c.w || r.h<c.h)continue;
            int sh=(std::min)(r.w-c.w,r.h-c.h),ln=(std::max)(r.w-c.w,r.h-c.h);
            if(sh<best || (sh==best && ln<longest)){page=p;best=sh;longest=ln;place={r.x,r.y,c.w,c.h};}
        }
        if(page<0){page=int(free.size());free.push_back({{0,0,side,side}});place={0,0,c.w,c.h};}
        a.views[i]={c,place,page};free[page]=impostor_split_free(free[page],place);
    }
    a.pages=int(free.size());return a;
}
inline impostor_packed_layout impostor_choose_layout(std::vector<impostor_rect> const &crops,int reference,int maximum){
    impostor_packed_layout best{};best.side=reference;best.pages=int(crops.size());
    for(size_t i=0;i<crops.size();++i)best.views.push_back({{0,0,reference,reference},{0,0,reference,reference},int(i)});
    for(int s=reference;s<=maximum;s*=2){
        auto candidate=impostor_pack_views(crops,s);
        if(candidate.pixels()<best.pixels() ||
           (candidate.pixels()==best.pixels() && candidate.pages<best.pages))best=std::move(candidate);
    }
    return best;
}
inline impostor_rect impostor_crop_rect(float xmin,float ymin,float xmax,float ymax,int side,int pad){
    int x=std::clamp(int(std::floor(xmin))-pad,0,side-1);
    int y=std::clamp(int(std::floor(ymin))-pad,0,side-1);
    int r=std::clamp(int(std::ceil(xmax))+pad,x+1,side);
    int t=std::clamp(int(std::ceil(ymax))+pad,y+1,side);
    return {x,y,r-x,t-y};
}
}
