#pragma once
#include "reference/impostor_atlas.hpp"
namespace impostor_helper {
struct Reconstruction {
    float fade=0.0f,cutoff=0.0f,alpha=0.5f,bias=-0.8f;
    bool interpolate=true,parallax=true,perspective=true,weighting=true,validate=true,refine=true,depthFiltered=false;
};
// The CPU path is the actual renderer's portable billboard implementation.
// GLSL below adapts its inverse-warp/validation formulas to packed rectangles
// and the helper's diagnostic color + R8 depth attachments.
inline constexpr char billboardVS[]=R"(#version 330 core
uniform vec3 center,right,up;
uniform vec4 bounds;
uniform float focal,aspect,orthographic,distance;
out vec2 q;
void main(){
    vec2 corner=vec2(float(gl_VertexID&1),float((gl_VertexID>>1)&1));
    q=mix(bounds.xy,bounds.zw,corner)-0.5;
    vec3 p=center+q.x*right+q.y*up;
    float x=p.x*focal/aspect,y=p.z*focal;
    if(orthographic>0.5)gl_Position=vec4(x/distance,y/distance,p.y/100.0,1.0);
    else gl_Position=vec4(x,y,1.0004*p.y-0.020004,p.y);
})";
inline constexpr char billboardFS[]=R"(#version 330 core
uniform sampler2DArray atlas_color,atlas_depth;
uniform float side,page_side,fade,alpha_threshold,eye_ratio;
uniform int parallax,perspective,weighting,validate,refine;
uniform vec3 weights;
uniform vec4 maps[3],crops[3];
uniform vec3 placements[3],rays[3];
uniform vec2 shifts[3];
in vec2 q;
out vec4 color;
float threshold(){
    ivec2 p=ivec2(gl_FragCoord.xy)&ivec2(3);
    int lo=(((p.x^p.y)&1)<<1)|(p.y&1);
    int hi=((((p.x>>1)^(p.y>>1))&1)<<1)|((p.y>>1)&1);
    return (float(4*lo+hi)+0.5)/16.0;
}
bool validUV(vec2 uv,int k){
    vec2 p=uv*side;
    return all(greaterThanEqual(p,crops[k].xy))&&all(lessThan(p,crops[k].xy+crops[k].zw));
}
vec3 packedUV(vec2 uv,int k){
    vec2 p=clamp(uv*side-crops[k].xy,vec2(0.5),crops[k].zw-0.5);
    return vec3((placements[k].xy+p)/page_side,placements[k].z);
}
float depthAt(vec2 uv,int k){return validUV(uv,k)?textureLod(atlas_depth,packedUV(uv,k),0.0).r:1.0;}
vec4 colorAt(vec2 uv,int k){return validUV(uv,k)?textureLod(atlas_color,packedUV(uv,k),0.0):vec4(0);}
vec2 expected(vec2 mapped,int k,float z){
    float h=0.5-z*(255.0/254.0),s=1.0;
    if(perspective!=0){
        float plane=dot(rays[k].xy,q),denom=max(1.0-eye_ratio*plane,0.1);
        float t=clamp((h*rays[k].z-plane)/denom,-0.5,0.5);
        s=1.0-eye_ratio*t;
    }
    return vec2(0.5)+mapped*s+h*shifts[k];
}
vec4 sampleView(int k,out float rayDepth,out bool goodDepth){
    rayDepth=0.0;goodDepth=false;
    vec2 mapped=vec2(dot(maps[k].xy,q),dot(maps[k].zw,q));
    vec2 uv=vec2(0.5)+mapped;
    if(parallax!=0){
        if(perspective!=0&&1.0-eye_ratio*dot(rays[k].xy,q)<=0.1)return vec4(0);
        float z=depthAt(uv,k);
        if(perspective!=0&&z>=1.0){
            float plane=dot(rays[k].xy,q),denom=1.0-eye_ratio*plane;
            if(denom<=0.1)return vec4(0);
            float nearScale=1.0-0.5*eye_ratio;
            float nearH=(0.5+nearScale*plane)/rays[k].z;
            z=depthAt(vec2(0.5)+mapped*nearScale+shifts[k]*nearH,k);
        }
        if(z<1.0)uv=expected(mapped,k,z);
        else if(perspective!=0)return vec4(0);
    }
    vec4 c=colorAt(uv,k);
    if(weighting!=0||(validate!=0&&parallax!=0)){
        float z=depthAt(uv,k);
        if(validate!=0&&parallax!=0){
            if(z>=1.0)return vec4(0);
            vec2 e=expected(mapped,k,z),slope=shifts[k];
            if(perspective!=0){
                float denom=max(1.0-eye_ratio*dot(rays[k].xy,q),0.1);
                slope-=mapped*(eye_ratio*rays[k].z/denom);
            }
            vec2 tolerance=vec2(1.5/side)+(abs(slope)+abs(shifts[k]))/254.0;
            if(any(greaterThan(abs(e-uv),tolerance))){
                if(refine==0)return vec4(0);
                uv=e;z=depthAt(uv,k);
                if(z>=1.0||any(greaterThan(abs(expected(mapped,k,z)-uv),tolerance)))return vec4(0);
                c=colorAt(uv,k);
            }
        }
        if(z<1.0&&c.a>0.0){
            rayDepth=(0.5-z*(255.0/254.0))*rays[k].z-dot(rays[k].xy,q);
            if(perspective!=0)rayDepth/=max(1.0-eye_ratio*dot(rays[k].xy,q),0.1);
            goodDepth=true;
        }
    }
    return c;
}
float visibility(float z,bool valid,float other,bool otherValid,float coverage){
    if(!otherValid)return 1.0;
    float conflict=valid?smoothstep(0.025,0.075,other-z):1.0;
    return 1.0-conflict*smoothstep(0.0,0.25,coverage);
}
void main(){
    if(threshold()>=fade)discard;
    vec4 samples[3];float z[3];bool good[3];
    vec4 c=vec4(0);
    for(int k=0;k<3;++k){
        samples[k]=vec4(0);z[k]=0;good[k]=false;
        if(weights[k]>0.0)samples[k]=sampleView(k,z[k],good[k]);
        c+=samples[k]*weights[k];
    }
    if(c.a<alpha_threshold||c.a<=0.0)discard;
    vec3 pigment=c.rgb/c.a;
    if(weighting!=0&&weights.y>0.0){
        vec4 weighted=vec4(0);
        for(int k=0;k<3;++k){
            float w=weights[k];
            for(int j=0;j<3;++j)if(j!=k)w*=visibility(z[k],good[k],z[j],good[j],samples[j].a*weights[j]);
            weighted+=samples[k]*w;
        }
        if(weighted.a>0.00001)pigment=weighted.rgb/weighted.a;
    }
    color=vec4(pigment,1);
})";
}
