#pragma once
#include "reference/impostor_atlas.hpp"
namespace impostor_helper {
struct Reconstruction {
    float fade=0.0f,cutoff=0.0f,alpha=0.5f,bias=-0.8f;
    bool interpolate=true,parallax=true,perspective=true,weighting=true,validate=true,refine=true,depthFiltered=false;
    bool recover=false,foldAware=true;
    int holeMode=0,debugMode=0,iterations=1,boundsMode=0;
    float boundsPadding=2.0f;
    float tolerance=1.5f,alignmentMin=0.1f,alignmentFade=0.1f,denomMin=0.1f;
    float conflictStart=0.025f,conflictEnd=0.075f,coverageThreshold=0.25f;
    float recoveryMin=0.5f,holeMin=0.25f,holeSupport=0.20f,holeRadius=1.0f;
};
// The CPU path is the actual renderer's portable billboard implementation.
// GLSL below adapts its inverse-warp/validation formulas to packed rectangles
// and the helper's diagnostic color + R8 depth attachments.
inline constexpr char billboardVS[]=R"(#version 330 core
uniform vec3 center,right,up;
uniform vec4 bounds;
uniform float focal,aspect,orthographic,distance;
out vec2 q;
noperspective out vec2 billboard_corner;
void main(){
    vec2 corner=vec2(float(gl_VertexID&1),float((gl_VertexID>>1)&1));
    billboard_corner=corner;
    q=mix(bounds.xy,bounds.zw,corner)-0.5;
    vec3 p=center+q.x*right+q.y*up;
    float x=p.x*focal/aspect,y=p.z*focal;
    if(orthographic>0.5)gl_Position=vec4(x/distance,y/distance,p.y/100.0,1.0);
    else gl_Position=vec4(x,y,1.0004*p.y-0.020004,p.y);
})";
inline constexpr char billboardFS[]=R"(#version 330 core
uniform sampler2DArray atlas_color,atlas_depth;
uniform float side,page_side,fade,alpha_threshold,eye_ratio;
uniform int parallax,perspective,weighting,validate,refine,recover,hole_mode,debug_mode,iterations;
uniform float tolerance_texels,denom_min,conflict_start,conflict_end,coverage_threshold,recovery_min,hole_min,hole_support,hole_radius;
uniform vec3 weights;
uniform vec4 maps[3],crops[3];
uniform vec3 placements[3],rays[3];
uniform vec2 shifts[3];
in vec2 q;
noperspective in vec2 billboard_corner;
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
const int OK=0,SEED=1,BOUNDS=2,VALIDATE=3,ALPHA=4,GRAZING=5,FINAL_DEPTH=6;
struct Sample {
    vec4 c;
    float z;
    bool good,rejected;
    int status,retry;
    vec4 rejectedColor;
    vec3 rejectedUVZ;
};
Sample emptySample(){
    return Sample(vec4(0),0.0,false,false,OK,0,vec4(0),vec3(-1));
}
vec2 mappedAt(vec2 p,int k){return vec2(dot(maps[k].xy,p),dot(maps[k].zw,p));}
vec2 expected(vec2 mapped,vec2 p,int k,float z){
    float h=0.5-z*(255.0/254.0),s=1.0;
    if(perspective!=0){
        float plane=dot(rays[k].xy,p),denom=max(1.0-eye_ratio*plane,denom_min);
        float t=clamp((h*rays[k].z-plane)/denom,-0.5,0.5);
        s=1.0-eye_ratio*t;
    }
    return vec2(0.5)+mapped*s+h*shifts[k];
}
void sampleDepth(inout Sample a,vec2 p,int k,float depth){
    float plane=dot(rays[k].xy,p);
    float denom=perspective!=0?1.0-eye_ratio*plane:1.0;
    if(depth<1.0&&a.c.a>0.0&&denom>denom_min){
        a.z=((0.5-depth*(255.0/254.0))*rays[k].z-plane)/denom;
        a.good=true;
    }
}
Sample sampleView(vec2 p,int k){
    Sample a=emptySample();
    vec2 mapped=mappedAt(p,k),uv=vec2(0.5)+mapped;
    bool seedMissing=false;
    if(parallax!=0){
        if(perspective!=0&&1.0-eye_ratio*dot(rays[k].xy,p)<=denom_min){a.status=GRAZING;return a;}
        float z=depthAt(uv,k);
        if(perspective!=0&&z>=1.0){
            float plane=dot(rays[k].xy,p);
            float nearScale=1.0-0.5*eye_ratio;
            float nearH=(0.5+nearScale*plane)/rays[k].z;
            z=depthAt(vec2(0.5)+mapped*nearScale+shifts[k]*nearH,k);
        }
        if(z<1.0)uv=expected(mapped,p,k,z);
        else if(perspective!=0){a.status=SEED;return a;}
        else seedMissing=true;
    }
    if(!validUV(uv,k)){a.status=BOUNDS;return a;}
    vec4 c=colorAt(uv,k);
    if(weighting!=0||(validate!=0&&parallax!=0)){
        float z=depthAt(uv,k);
        if(validate!=0&&parallax!=0){
            if(z>=1.0){
                a.rejectedColor=c;a.rejectedUVZ=vec3(uv,z);a.status=FINAL_DEPTH;return a;
            }
            vec2 e=expected(mapped,p,k,z),slope=shifts[k];
            if(perspective!=0){
                float denom=max(1.0-eye_ratio*dot(rays[k].xy,p),denom_min);
                slope-=mapped*(eye_ratio*rays[k].z/denom);
            }
            vec2 tolerance=vec2(tolerance_texels/side)+(abs(slope)+abs(shifts[k]))/254.0;
            if(any(greaterThan(abs(e-uv),tolerance))){
                a.rejected=c.a>0.0;a.rejectedColor=c;a.rejectedUVZ=vec3(uv,z);
                if(refine==0||iterations==0){a.status=VALIDATE;return a;}
                a.retry=1|(a.rejected?2:0);
                bool accepted=false;
                for(int n=0;n<iterations;++n){
                    uv=e;
                    if(!validUV(uv,k)){a.status=BOUNDS;return a;}
                    z=depthAt(uv,k);
                    if(z>=1.0){a.status=FINAL_DEPTH;return a;}
                    e=expected(mapped,p,k,z);
                    if(all(lessThanEqual(abs(e-uv),tolerance))){accepted=true;break;}
                }
                if(!accepted){a.status=VALIDATE;return a;}
                c=colorAt(uv,k);a.retry|=4;a.rejected=false;
            }
        }
        a.c=c;sampleDepth(a,p,k,z);
    }else a.c=c;
    if(c.a<=0.0)a.status=seedMissing?SEED:ALPHA;
    return a;
}
vec3 recoverWeights(vec3 alpha,bvec3 rejected){
    if(recover==0||weights.y<=0.0)return weights;
    vec3 lost=vec3(rejected.x?weights.x:0.0,rejected.y?weights.y:0.0,rejected.z?weights.z:0.0);
    vec3 surviving=vec3(alpha.x>0.0?weights.x:0.0,alpha.y>0.0?weights.y:0.0,alpha.z>0.0?weights.z:0.0);
    float total=dot(surviving,vec3(1));
    if(total>0.00001&&max(alpha.x,max(alpha.y,alpha.z))>=recovery_min)
        return weights-lost+surviving*(dot(lost,vec3(1))/total);
    return weights;
}
vec3 alphas(Sample a[3]){return vec3(a[0].c.a,a[1].c.a,a[2].c.a);}
bvec3 rejectedFlags(Sample a[3]){return bvec3(a[0].rejected,a[1].rejected,a[2].rejected);}
vec4 blendSamples(Sample a[3],vec3 w){return a[0].c*w.x+a[1].c*w.y+a[2].c*w.z;}
bool passes(float a){return a>0.0&&a>=alpha_threshold;}
const vec2 neighbors[4]=vec2[4](vec2(-1,0),vec2(1,0),vec2(0,-1),vec2(0,1));
Sample rawSample(vec2 uv,int k,vec4 c,float z){
    Sample a=emptySample();a.c=c;
    if(c.a>0.0&&validUV(uv,k))sampleDepth(a,q,k,z>=0.0?z:depthAt(uv,k));
    return a;
}
// Repair only missing contributions, and only when the reference mask
// supports coverage at the center and an opposing pair of neighbors.
int fillHole(inout Sample a[3],inout vec3 w){
    if(hole_mode==0||parallax==0)return 0;
    vec4 raw[3];float stepUV=hole_radius/side;
    vec4 support=vec4(0);
    for(int k=0;k<3;++k){
        raw[k]=vec4(0);
        if(weights[k]<=0.0)continue;
        raw[k]=colorAt(vec2(0.5)+mappedAt(q,k),k);
    }
    float alpha=dot(weights,vec3(raw[0].a,raw[1].a,raw[2].a));
    if(alpha<=0.0)return 0;
    if(alpha<hole_min||!passes(alpha))return 3;
    for(int k=0;k<3;++k)if(weights[k]>0.0)
        for(int n=0;n<4;++n)
            support[n]+=weights[k]*colorAt(vec2(0.5)+mappedAt(q+neighbors[n]*stepUV,k),k).a;
    if(max(min(support.x,support.y),min(support.z,support.w))<max(hole_support,alpha*0.5))return 3;
    Sample fixedSamples[3];bool repaired=false;
    for(int k=0;k<3;++k){
        fixedSamples[k]=a[k];
        if(weights[k]<=0.0||a[k].c.a>0.0||raw[k].a<=0.0)continue;
        Sample replacement=emptySample();
        vec2 uv=vec2(0.5)+mappedAt(q,k);
        if(hole_mode==1)replacement=rawSample(uv,k,raw[k],-1.0);
        else if(hole_mode==2)replacement=rawSample(a[k].rejectedUVZ.xy,k,a[k].rejectedColor,a[k].rejectedUVZ.z);
        else{
            float best=0.0;
            for(int n=0;n<4;++n){
                Sample s;
                if(hole_mode==3){
                    vec2 u=uv+neighbors[n]*stepUV;s=rawSample(u,k,colorAt(u,k),-1.0);
                }else{
                    vec2 p=q+neighbors[n]*stepUV;s=sampleView(p,k);
                    if(s.good){
                        float oldPlane=dot(rays[k].xy,p),newPlane=dot(rays[k].xy,q);
                        float oldDenom=perspective!=0?1.0-eye_ratio*oldPlane:1.0;
                        float newDenom=perspective!=0?1.0-eye_ratio*newPlane:1.0;
                        if(newDenom>denom_min)s.z=(s.z*oldDenom+oldPlane-newPlane)/newDenom;
                        else s.good=false;
                    }
                }
                replacement.c+=s.c*0.25;
                if(s.c.a>best){best=s.c.a;replacement.z=s.z;replacement.good=s.good;}
            }
        }
        if(replacement.c.a<=0.0)continue;
        replacement.c*=min(1.0,raw[k].a/replacement.c.a);
        fixedSamples[k]=replacement;repaired=true;
    }
    if(!repaired)return 2;
    vec3 newWeights=recoverWeights(alphas(fixedSamples),rejectedFlags(fixedSamples));
    if(!passes(dot(newWeights,alphas(fixedSamples))))return 2;
    for(int k=0;k<3;++k)a[k]=fixedSamples[k];
    w=newWeights;return 1;
}
float visibility(float z,bool valid,float other,bool otherValid,float coverage){
    if(!otherValid)return 1.0;
    float conflict=valid?smoothstep(conflict_start,max(conflict_start+0.00001,conflict_end),other-z):1.0;
    return 1.0-conflict*smoothstep(0.0,max(0.00001,coverage_threshold),coverage);
}
vec3 failureColor(int reason){
    if(reason==SEED)return vec3(.05,.15,1);
    if(reason==BOUNDS)return vec3(0,1,1);
    if(reason==VALIDATE)return vec3(1,0,1);
    if(reason==ALPHA)return vec3(1,.3,0);
    if(reason==GRAZING)return vec3(1,0,0);
    if(reason==FINAL_DEPTH)return vec3(.45,0,.8);
    return vec3(.03);
}
void main(){
    if(debug_mode==2){
        vec2 edge=min(billboard_corner,vec2(1)-billboard_corner);
        vec2 pixels=edge/max(fwidth(billboard_corner),vec2(.000001));
        if(min(pixels.x,pixels.y)<1.5){color=vec4(.05,1,.05,1);return;}
    }
    bool transitionPass=threshold()<fade;
    // Keep discarded areas visible in diagnostics, as in the game.
    if(debug_mode<=2&&!transitionPass)discard;
    Sample a[3];
    for(int k=0;k<3;++k){
        a[k]=emptySample();
        if(weights[k]>0.0)a[k]=sampleView(q,k);
    }
    vec3 w=recoverWeights(alphas(a),rejectedFlags(a));
    vec4 c=blendSamples(a,w);
    bool originalPass=passes(c.a);
    int filled=0;
    if((debug_mode<=2||debug_mode==7)&&!originalPass)filled=fillHole(a,w);
    if(filled==1)c=blendSamples(a,w);
    if(debug_mode==7){
        color=vec4(originalPass?vec3(.22):filled==1?vec3(.05,1,.05):filled==2?vec3(1,1,0):filled==3?vec3(1,0,1):vec3(.015),1);return;
    }
    if(debug_mode>=3){
        vec3 result=vec3(.015);
        int count=0;
        for(int k=0;k<3;++k)if(w[k]*a[k].c.a>0.0)++count;
        if(debug_mode==3)result=vec3(clamp(c.a,0.0,1.0));
        else if(debug_mode==5)result=count==0?vec3(.03):count==1?vec3(1,.3,0):count==2?vec3(0,.7,1):vec3(.05,1,.05);
        else if(debug_mode==6){
            vec3 before=alphas(a);bvec3 rejected=rejectedFlags(a);
            bool attempted=false,repaired=false;
            for(int k=0;k<3;++k)if((a[k].retry&1)!=0){
                attempted=true;
                if((a[k].retry&4)!=0){repaired=repaired||w[k]*a[k].c.a>0.0;before[k]=0.0;rejected[k]=(a[k].retry&2)!=0;}
            }
            bool was=passes(dot(before,recoverWeights(before,rejected)))&&transitionPass;
            bool now=passes(c.a)&&transitionPass;
            result=now&&!was?vec3(.05,1,.05):was&&!now?vec3(1,0,0):repaired?(now?vec3(0,.8,1):vec3(1,1,0)):attempted?vec3(1,0,1):now?vec3(.22):vec3(.015);
        }else{
            if(passes(c.a))result=transitionPass?vec3(.05,.5,.05):vec3(.5);
            else if(count>0)result=vec3(1,1,0);
            else{
                float best=-1.0;int reason=ALPHA;
                for(int k=0;k<3;++k)if(weights[k]>0.0&&weights[k]>best&&a[k].status!=OK){best=weights[k];reason=a[k].status;}
                result=failureColor(reason);
            }
        }
        color=vec4(result,1);return;
    }
    if(!passes(c.a))discard;
    vec3 pigment=c.rgb/c.a;
    if(weighting!=0&&weights.y>0.0){
        vec4 weighted=vec4(0);
        for(int k=0;k<3;++k){
            float wk=w[k];
            for(int j=0;j<3;++j)if(j!=k)wk*=visibility(a[k].z,a[k].good,a[j].z,a[j].good,a[j].c.a*w[j]);
            weighted+=a[k].c*wk;
        }
        if(weighted.a>0.00001)pigment=weighted.rgb/weighted.a;
    }
    color=vec4(pigment,1);
})";
}
