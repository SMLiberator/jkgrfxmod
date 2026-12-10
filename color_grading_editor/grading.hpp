#pragma once
#include "lut_codec.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <utility>
#include <optional>

namespace grading {
using RGB=std::array<float,3>;
using Curve=std::vector<std::array<float,2>>;
inline float unit(float x){return std::clamp(x,0.f,1.f);}
inline float mix(float a,float b,float t){return a+(b-a)*t;}
inline float luma(RGB c){return .2126f*c[0]+.7152f*c[1]+.0722f*c[2];}
inline uint16_t quant(float x){return uint16_t(std::lround(unit(x)*65535.f));}
// Shape-preserving cubic Hermite interpolation. The weighted harmonic
// mean of adjacent secants is zero at a local extremum; the result never
// overshoots the two endpoint values, even for non-monotonic curves.
inline float curveSlope(Curve const& p,size_t i){
    auto sec=[&](size_t j){return (p[j+1][1]-p[j][1])/std::max(p[j+1][0]-p[j][0],.00001f);};
    if(i==0)return sec(0);
    if(i+1==p.size())return sec(i-1);
    float d0=sec(i-1),d1=sec(i);
    if(d0*d1<=0)return 0;
    float h0=p[i][0]-p[i-1][0],h1=p[i+1][0]-p[i][0];
    float w0=2*h1+h0,w1=h1+2*h0;
    return (w0+w1)/(w0/d0+w1/d1);
}
inline float curve(Curve const& points,float x,bool smooth=true){
    x=unit(x);
    if(!points.empty()&&x<=points.front()[0])return points.front()[1];
    for(size_t i=1;i<points.size();++i)if(x<=points[i][0]){
        auto const& a=points[i-1];auto const& b=points[i];
        float h=std::max(b[0]-a[0],.00001f),t=unit((x-a[0])/h);
        if(!smooth||points.size()==2)return mix(a[1],b[1],t);
        float t2=t*t,t3=t2*t;
        float y=(2*t3-3*t2+1)*a[1]+(t3-2*t2+t)*h*curveSlope(points,i-1)
               +(-2*t3+3*t2)*b[1]+(t3-t2)*h*curveSlope(points,i);
        return std::clamp(y,std::min(a[1],b[1]),std::max(a[1],b[1]));
    }
    return points.empty()?x:points.back()[1];
}
struct Adjustments {
    float brightness=0,contrast=1,saturation=1,vibrance=0,temperature=0,tint=0;
    RGB lift{0,0,0},gamma{1,1,1},gain{1,1,1};
    std::array<bool,4> smoothCurves{{true,true,true,true}};
    std::array<Curve,4> curves{{{{0,0},{1,1}},{{0,0},{1,1}},{{0,0},{1,1}},{{0,0},{1,1}}}};
};
inline RGB adjust(RGB c,Adjustments const& a){
    c[0]+=a.temperature*.10f+a.tint*.04f;
    c[1]-=a.tint*.08f;
    c[2]-=a.temperature*.10f-a.tint*.04f;
    for(int k=0;k<3;++k){
        float v=(c[k]+a.brightness-.5f)*a.contrast+.5f;
        v=unit(v+a.lift[k]*(1.f-unit(v)));
        c[k]=unit(std::pow(v,1.f/std::max(.05f,a.gamma[k]))*a.gain[k]);
    }
    float const y=luma(c);
    float const chroma=*std::max_element(c.begin(),c.end())-*std::min_element(c.begin(),c.end());
    float const sat=std::max(0.f,a.saturation+a.vibrance*(1.f-chroma));
    for(int k=0;k<3;++k)c[k]=unit(curve(a.curves[k+1],curve(a.curves[0],mix(y,c[k],sat),a.smoothCurves[0]),a.smoothCurves[k+1]));
    return c;
}
inline jkgm::color_lut_data identity(int n){
    if(n<2||n>128)throw std::runtime_error("Unsupported LUT size.");
    jkgm::color_lut_data out;out.size=n;out.rgba.resize(size_t(n)*n*n*4);
    for(int b=0;b<n;++b)for(int g=0;g<n;++g)for(int r=0;r<n;++r){
        size_t i=(size_t(b)*n*n+g*n+r)*4;
        out.rgba[i]=quant(float(r)/(n-1));out.rgba[i+1]=quant(float(g)/(n-1));
        out.rgba[i+2]=quant(float(b)/(n-1));out.rgba[i+3]=65535;
    }
    return out;
}
// Matches GL_LINEAR sampling on texel-centered normalized coordinates.
inline RGB sample(jkgm::color_lut_data const& lut,RGB c){
    int const n=lut.size;
    int a[3],b[3];float t[3];
    for(int k=0;k<3;++k){float p=unit(c[k])*(n-1);a[k]=int(p);b[k]=std::min(a[k]+1,n-1);t[k]=p-a[k];}
    RGB out{};
    for(int z=0;z<2;++z)for(int y=0;y<2;++y)for(int x=0;x<2;++x){
        float w=(x?t[0]:1-t[0])*(y?t[1]:1-t[1])*(z?t[2]:1-t[2]);
        size_t i=(size_t(z?b[2]:a[2])*n*n+(y?b[1]:a[1])*n+(x?b[0]:a[0]))*4;
        for(int k=0;k<3;++k)out[k]+=w*float(lut.rgba[i+k])/65535.f;
    }
    return out;
}
inline jkgm::color_lut_data bake(jkgm::color_lut_data const& base,Adjustments const& a,int n,int bits=16){
    auto out=identity(n);
    for(int b=0;b<n;++b)for(int g=0;g<n;++g)for(int r=0;r<n;++r){
        size_t i=(size_t(b)*n*n+g*n+r)*4;
        RGB c=adjust(sample(base,{float(r)/(n-1),float(g)/(n-1),float(b)/(n-1)}),a);
        for(int k=0;k<3;++k)out.rgba[i+k]=bits==8?uint16_t(std::lround(unit(c[k])*255.f)*257):quant(c[k]);
    }
    return out;
}
struct EditState {
    Adjustments adjustments;
    int resolution=32,bits=16;
    bool dirty=false;
};
struct Document {
    jkgm::color_lut_data base;
    Adjustments adjustments;
    int resolution=32,bits=16;
    bool dirty=false;
    std::optional<EditState> checkpoint;
    std::optional<jkgm::color_lut_data> savedLut;
    void revert(){if(checkpoint)restore(*checkpoint);else {adjustments={};resolution=base.size;bits=savedBits;}dirty=false;}
    int savedBits=16;
    EditState state()const{return {adjustments,resolution,bits,dirty};}
    void restore(EditState const& s){adjustments=s.adjustments;resolution=s.resolution;bits=s.bits;dirty=s.dirty;}
    jkgm::color_lut_data baked()const{return bake(base,adjustments,resolution,bits);}
    void accept(jkgm::color_lut_data value){savedLut=std::move(value);savedBits=bits;dirty=false;checkpoint=state();}
};
}
