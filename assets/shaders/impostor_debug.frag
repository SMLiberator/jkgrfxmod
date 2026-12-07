#version 330 core
#include "gbuffer_normal_packed.glsl"
uniform sampler2DArray atlas_texture,atlas_depth,atlas_surface,atlas_emission;
uniform int use_depth,use_surface,use_emission,atlas_packing,validate_parallax;
uniform int fallback_limit,parallax_steps,ray_depth_blending,atlas_upper,six_view_mode;
uniform int six_view_pixel_selection;
uniform float alpha_threshold;
uniform samplerBuffer fallback_records;
flat in int v_fallback_index;
uniform vec4 projection;
flat in vec4 v_normal0,v_normal1;
flat in vec3 v_normal2,v_light_cmp,v_sector_light_scale;
flat in vec3 v_atlas_layers,v_view_weights;
flat in vec4 v_uv_map0,v_uv_map1,v_uv_map2,v_depth_shift01,v_depth_shift2;
flat in vec3 v_depth_ray0,v_depth_ray1,v_depth_ray2;
flat in float v_depth_eye_ratio;
in vec2 atlas_uv;
layout(location=0) out vec4 out_color;
layout(location=1) out vec4 out_emissive;
layout(location=2) out vec4 out_normal;
layout(location=3) out vec4 out_depth;
layout(location=4) out vec4 out_pigment;
// Re-evaluate the inverse mapping using the destination depth. Keep the
// tolerance identical for the original validation and the refinement retry.
vec2 parallax_expected_uv(vec2 mapped,vec2 depth_shift,vec3 ray,vec2 q,
                         float z,bool perspective) {
    float h=0.5-z*(255.0/254.0);
    float scale=1.0;
    if(perspective) {
        float plane=dot(ray.xy,q);
        float denom=max(1.0-v_depth_eye_ratio*plane,0.1);
        float t=clamp((h*ray.z-plane)/denom,-0.5,0.5);
        scale=1.0-v_depth_eye_ratio*t;
    }
    return vec2(0.5)+mapped*scale+h*depth_shift;
}
// Intersect a current-view ray with the source's single-layer height field.
// For signed current-view depth t, h(t) is capture-normal depth and UV(t)
// is affine, including converging perspective rays. Visit the nearest
// texels first. A foreground discontinuity is not itself a valid hit.
bool march_capture(vec2 mapped,vec2 shift,vec3 ray,vec2 q,int layer,
                   bool perspective,out vec2 hit_uv,out float hit_t) {
    float plane=dot(ray.xy,q);
    float ratio=perspective?v_depth_eye_ratio:0.0;
    float denom=1.0-ratio*plane;
    if(ray.z<=0.0 || denom<=0.1)return false;
    vec2 origin=vec2(0.5)+mapped+shift*(plane/ray.z);
    vec2 slope=shift*(denom/ray.z)-mapped*ratio;
    float lo=-0.5,hi=0.5;
    // Clip the ray to the capture image before spending any texture reads.
    for(int k=0;k<2;++k) {
        if(abs(slope[k])<1e-7) {
            if(origin[k]<0.0 || origin[k]>1.0)return false;
        } else {
            float a=-origin[k]/slope[k],b=(1.0-origin[k])/slope[k];
            lo=max(lo,min(a,b));hi=min(hi,max(a,b));
        }
    }
    if(lo>hi)return false;
    ivec2 size=textureSize(atlas_depth,0).xy;
    vec2 dims=vec2(size);
    vec2 start=(origin+slope*hi)*dims;
    vec2 delta=slope*(lo-hi)*dims;
    // Exact grid traversal for short rays. If the budget cannot cover
    // every crossed cell, distribute the probes across the entire ray
    // instead of blindly truncating the search at the near end.
    int budget=clamp(parallax_steps,1,128);
    bool exact=ceil(abs(delta.x))+ceil(abs(delta.y))+1.0<=float(budget);
    ivec2 cell=clamp(ivec2(floor(start+sign(delta)*0.0001)),ivec2(0),size-1);
    ivec2 step_dir=ivec2(sign(delta));
    vec2 next_edge=vec2(cell)+vec2(delta.x>0.0?1.0:0.0,delta.y>0.0?1.0:0.0);
    vec2 crossing=vec2(1e20),stride=vec2(1e20);
    for(int k=0;k<2;++k)if(abs(delta[k])>1e-7) {
        crossing[k]=max(0.0,(next_edge[k]-start[k])/delta[k]);
        stride[k]=1.0/abs(delta[k]);
    }
    // R8 quantization can move a reconstructed point across a cell edge.
    // Allow at most a quarter source texel, never a full neighboring cell.
    vec2 tolerance=min(vec2(0.25),abs(slope*dims)*(0.5/254.0*ray.z/denom))+vec2(0.0001);
    float depth_tolerance=0.5/254.0*ray.z/denom;
    float entry=0.0;
    for(int i=0;i<128;++i) {
        if(i>=budget)break;
        if(!exact) {
            float s=budget==1?0.5:float(i)/float(budget-1);
            cell=clamp(ivec2(floor(start+delta*s)),ivec2(0),size-1);
        }
        float exit_s=exact?min(1.0,min(crossing.x,crossing.y)):1.0;
        float z=texelFetch(atlas_depth,ivec3(cell,layer),0).r;
        if(z<1.0) {
            float h=0.5-z*(255.0/254.0);
            float t=(h*ray.z-plane)/denom;
            vec2 p=(origin+slope*t)*dims;
            vec2 lower=vec2(cell),upper=lower+vec2(1.0);
            // Validate the intersection against its own texel. For exact
            // traversal also check the ray interval through that cell.
            bool interval_ok=!exact ||
                (t<=mix(hi,lo,entry)+depth_tolerance &&
                 t>=mix(hi,lo,exit_s)-depth_tolerance);
            if(interval_ok && t>=lo-depth_tolerance && t<=hi+depth_tolerance &&
               all(greaterThanEqual(p,lower-tolerance)) &&
               all(lessThanEqual(p,upper+tolerance))) {
                hit_t=clamp(t,lo,hi);
                // Keep nearest depth/normal/alpha classification in the
                // accepted cell even at an exact texel boundary.
                hit_uv=clamp((origin+slope*hit_t)*dims,
                    lower+vec2(0.001),upper-vec2(0.001))/dims;
                return true;
            }
        }
        if(exact) {
            if(exit_s>=1.0)break;
            bvec2 advance=lessThanEqual(crossing,vec2(exit_s+1e-7));
            for(int k=0;k<2;++k)if(advance[k]) {
                cell[k]+=step_dir[k];crossing[k]+=stride[k];
            }
            if(any(lessThan(cell,ivec2(0))) || any(greaterThanEqual(cell,size)))break;
            entry=exit_s;
        }
    }
    return false;
}
// Sample each source in its own projected coordinate frame, preserving
// premultiplied pigment and binary/fractional alpha classification.
vec4 view_sample(vec4 mapping,vec2 depth_shift,vec3 ray,int layer,
                 out float fractional,out float ray_depth,out bool valid_depth,
                 out vec4 surface,out vec3 emission,out bool rejected) {
    vec2 q=atlas_uv-vec2(0.5);
    vec2 mapped=vec2(dot(mapping.xy,q),dot(mapping.zw,q));
    vec2 uv=mapped+vec2(0.5);
    fractional=0.0;
    ray_depth=0.0;
    valid_depth=false;
    rejected=false;
    surface=vec4(0.0,0.0,0.0,-1.0);
    emission=vec3(0.0);
    bool perspective=use_depth!=0 && v_depth_shift2.z>1.5;
    bool march=use_depth!=0 && v_depth_shift2.z>0.0 && parallax_steps>0;
    if(march) {
        if(!march_capture(mapped,depth_shift,ray,q,layer,perspective,uv,ray_depth))
            return vec4(0.0);
        valid_depth=true;
    } else if(perspective) {
        // Inverse project the current pixel's converging ray, not a
        // parallel ray. P=Q*(1-r*t)+d*span*t; r=span/eye distance.
        float plane=dot(ray.xy,q);
        float denom=1.0-v_depth_eye_ratio*plane;
        if(denom<=0.1)return vec4(0.0);
        float z=1.0;
        if(all(greaterThanEqual(uv,vec2(0.0))) && all(lessThanEqual(uv,vec2(1.0))))
            z=texture(atlas_depth,vec3(uv,float(layer))).r;
        if(z>=1.0) {
            // A magnified near silhouette may extend beyond the original
            // footprint. Try a near-plane seed only when the first misses.
            float near_scale=1.0-0.5*v_depth_eye_ratio;
            float near_h=(0.5+near_scale*plane)/ray.z;
            vec2 seed=vec2(0.5)+mapped*near_scale+depth_shift*near_h;
            if(all(greaterThanEqual(seed,vec2(0.0))) && all(lessThanEqual(seed,vec2(1.0))))
                z=texture(atlas_depth,vec3(seed,float(layer))).r;
        }
        if(z>=1.0)return vec4(0.0);
        float h=0.5-z*(255.0/254.0);
        float t=clamp((h*ray.z-plane)/denom,-0.5,0.5);
        uv=vec2(0.5)+mapped*(1.0-v_depth_eye_ratio*t)+h*depth_shift;
        if(any(lessThan(uv,vec2(0.0))) || any(greaterThan(uv,vec2(1.0))))
            return vec4(0.0);
    } else {
        if(any(lessThan(uv,vec2(0.0))) || any(greaterThan(uv,vec2(1.0))))
            return vec4(0.0);
        if(use_depth!=0 && v_depth_shift2.z>0.0) {
            // Original parallel-ray inverse warp.
            float z=texture(atlas_depth,vec3(uv,float(layer))).r;
            if(z<1.0) {
                uv+=(0.5-z*(255.0/254.0))*depth_shift;
                if(any(lessThan(uv,vec2(0.0))) || any(greaterThan(uv,vec2(1.0))))
                    return vec4(0.0);
            }
        }
    }
    vec4 texel=texture(atlas_texture,vec3(uv,float(layer)));
    bool need_ray_depth=v_depth_shift2.w>0.0 || six_view_mode!=0;
    bool validate=(validate_parallax&1)!=0 && use_depth!=0 && v_depth_shift2.z>0.0;
    bool refine=validate && (validate_parallax&2)!=0;
#ifdef JKGM_IMPOSTOR_FRAGMENT_DEPTH
    need_ray_depth=need_ray_depth || v_depth_eye_ratio>0.0;
#endif
    if(march) {
        valid_depth=texel.a>0.0;
    } else if(use_depth!=0 && (need_ray_depth || validate) && (texel.a>0.0 || refine)) {
        // Read depth at the final (possibly parallax-corrected) UV, not
        // at the initial guess. Convert to distance along the common
        // current-view ray, in units of the capture span. Positive is near.
        float z=texture(atlas_depth,vec3(uv,float(layer))).r;
        if(validate) {
            // A color sample must agree with its own depth, not only
            // with the depth at the seed UV. Re-evaluate the same inverse
            // mapping with the destination depth and measure the residual
            // in source texels. Reject this VIEW, before alpha blending.
            if(z>=1.0)return vec4(0.0);
            vec2 expected=parallax_expected_uv(mapped,depth_shift,ray,q,z,perspective);
            vec2 slope=depth_shift;
            if(perspective) {
                float plane=dot(ray.xy,q);
                float denom=max(1.0-v_depth_eye_ratio*plane,0.1);
                slope-=mapped*(v_depth_eye_ratio*ray.z/denom);
            }
            // Allow 1.5 texels plus one R8 depth step. Near discontinuities
            // this intentionally prefers holes over duplicated surfaces.
            vec2 tolerance=1.5/vec2(textureSize(atlas_texture,0).xy)
                          +(abs(slope)+abs(depth_shift))/254.0;
            if(any(greaterThan(abs(expected-uv),tolerance))) {
                // Only a covered candidate with a real depth that fails
                // consistency is recoverable. Initial misses, background
                // and out-of-bounds samples never set this flag.
                rejected=texel.a>0.0;
                if(!refine)return vec4(0.0);
                // One extra fixed-point iteration, only on failed samples.
                // Reuse the depth just read; sample the new UV's own depth
                // before accepting its pigment, normals or emission.
                if(any(lessThan(expected,vec2(0.0))) ||
                   any(greaterThan(expected,vec2(1.0))))return vec4(0.0);
                uv=expected;
                z=texture(atlas_depth,vec3(uv,float(layer))).r;
                if(z>=1.0)return vec4(0.0);
                expected=parallax_expected_uv(mapped,depth_shift,ray,q,z,perspective);
                if(any(greaterThan(abs(expected-uv),tolerance)))return vec4(0.0);
                texel=texture(atlas_texture,vec3(uv,float(layer)));
                rejected=false;
            }
        }
        if(z<1.0 && need_ray_depth && texel.a>0.0) {
            float plane=dot(ray.xy,q);
            ray_depth=(0.5-z*(255.0/254.0))*ray.z-plane;
            if(perspective)ray_depth/=max(1.0-v_depth_eye_ratio*plane,0.1);
            valid_depth=true;
        }
    }
    ivec2 size=textureSize(atlas_texture,0).xy;
    ivec2 at=clamp(ivec2(uv*vec2(size)),ivec2(0),size-1);
    float alpha_code=texelFetch(atlas_texture,ivec3(at,layer),0).a;
    float levels=(atlas_packing&1)!=0?15.0:255.0;
    fractional=alpha_code>0.0 && alpha_code<(levels-0.5)/levels?texel.a:0.0;
    if(use_surface!=0 && alpha_code>0.0)
        surface=texelFetch(atlas_surface,ivec3(at,layer),0);
    if(use_emission!=0 && texel.a>0.0)
        emission=texture(atlas_emission,vec3(uv,float(layer))).rgb;
    return texel;
}
// Source directions use precisely the same atlas grid as the CPU capture.
vec3 capture_direction(int layer) {
    int n=int(round(sqrt(float(textureSize(atlas_depth,0).z))));
    vec2 p=vec2(float(layer%n),float(layer/n));
    if(atlas_upper!=0) {
        p=2.0*p/float(max(n-1,1))-1.0;
        return normalize(vec3(0.5*(p.x+p.y),0.5*(p.x-p.y),
                              1.0-max(abs(p.x),abs(p.y))));
    }
    return gbuffer_oct_decode((p+vec2(0.5))/float(n));
}
struct ray_hit {
    vec4 color,surface;
    vec3 emission;
    float cls,z,plane,quality,facing;
};
ray_hit make_ray_hit(vec4 color,vec4 surface,vec3 emission,float cls,float z,
                     bool valid,vec4 mapping,vec2 shift,vec3 ray,int layer) {
    ray_hit h;
    h.color=color;h.surface=surface;h.emission=emission;
    h.cls=cls;h.z=z;h.plane=0.0;h.quality=0.0;h.facing=1.0;
    if(!valid || color.a<=0.0 || ray.z<=0.0)return h;
    vec2 q=atlas_uv-vec2(0.5);
    h.plane=dot(ray.xy,q);
    float ratio=v_depth_shift2.z>1.5?v_depth_eye_ratio:0.0;
    float dh=(1.0-ratio*h.plane)/ray.z;
    if(dh<=0.0)return h;
    vec2 mapped=vec2(dot(mapping.xy,q),dot(mapping.zw,q));
    vec2 slope=shift*dh-mapped*ratio;
    vec3 source=capture_direction(layer);
    vec3 ref=abs(source.z)>0.98?vec3(0,1,0):vec3(0,0,1);
    vec3 right=normalize(cross(-source,ref));
    vec3 up=cross(right,-source);
    vec3 current=normalize(right*slope.x+up*slope.y+source*dh);
    float angle=max(0.01,dot(source,current));
    h.quality=angle*angle;
    if(use_surface!=0 && surface.a>=0.0) {
        vec3 normal=gbuffer_oct_decode(surface.rg);
        float source_facing=dot(normal,source);
        // The stored normal may be smooth or belong to a two-sided face.
        // Only use its sign when the source actually sees its front.
        if(source_facing>0.15) {
            h.facing=dot(normal,current);
            h.quality*=mix(0.15,1.0,smoothstep(0.0,1.0,source_facing));
            h.quality*=mix(0.05,1.0,smoothstep(-0.15,0.5,h.facing));
        }
    }
    return h;
}
// Select the best three compatible surface hits from the entire per-instance
// candidate set. All attachments retain the selected view and ray coordinate.
void select_ray_hits(in ray_hit hits[11],int count,out ivec3 selected,out vec3 weights) {
    bool front=false,strong=false;
    for(int i=0;i<count;++i)if(hits[i].quality>0.0 && hits[i].facing>=-0.05)front=true;
    for(int i=0;i<count;++i)if(hits[i].quality>0.0 &&
        (!front || hits[i].facing>=-0.05) && hits[i].color.a>=0.5)strong=true;
    float nearest=-2.0;
    for(int i=0;i<count;++i)if(hits[i].quality>0.0 &&
        (!front || hits[i].facing>=-0.05) && (!strong || hits[i].color.a>=0.5))
        nearest=max(nearest,hits[i].z);
    selected=ivec3(0);weights=vec3(0.0);
    for(int i=0;i<count;++i) {
        if(hits[i].quality<=0.0 || (front && hits[i].facing< -0.05))continue;
        float score=hits[i].quality*(1.0-smoothstep(0.015,0.05,nearest-hits[i].z));
        if(score<=0.0)continue;
        for(int k=0;k<3;++k)if(score>weights[k]) {
            for(int j=2;j>k;--j){weights[j]=weights[j-1];selected[j]=selected[j-1];}
            weights[k]=score;selected[k]=i;break;
        }
    }
    float sum=weights.x+weights.y+weights.z;
    if(sum>0.0)weights/=sum;
}
// Soft pairwise occlusion: a nearer, well-supported surface suppresses
// a conflicting farther one. A vanishing angular weight cannot cause a pop.
// The tolerance is in object-local span units, not raw capture depth codes.
float surface_weight(float z,bool valid,float other_z,bool other_valid,
                     float other_coverage) {
    if(!other_valid)return 1.0;
    float conflict=valid?smoothstep(0.025,0.075,other_z-z):1.0;
    return 1.0-conflict*smoothstep(0.0,0.25,other_coverage);
}
void main() {
    vec3 cls=vec3(0.0),z=vec3(0.0);
    bvec3 valid=bvec3(false),rejected=bvec3(false);
    vec4 sa=vec4(0,0,0,-1),sb=sa,sc=sa;
    vec3 ea=vec3(0.0),eb=ea,ec=ea;
    vec4 a=view_sample(v_uv_map0,v_depth_shift01.xy,v_depth_ray0,
                       int(v_atlas_layers.x),cls.x,z.x,valid.x,sa,ea,rejected.x);
    vec4 b=vec4(0.0),c=vec4(0.0);
    if(v_view_weights.y>0.0)
        b=view_sample(v_uv_map1,v_depth_shift01.zw,v_depth_ray1,
                      int(v_atlas_layers.y),cls.y,z.y,valid.y,sb,eb,rejected.y);
    if(v_view_weights.z>0.0)
        c=view_sample(v_uv_map2,v_depth_shift2.xy,v_depth_ray2,
                      int(v_atlas_layers.z),cls.z,z.z,valid.z,sc,ec,rejected.z);
    vec3 weights=v_view_weights;
    const float bayer[16]=float[16](0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5);
    ivec2 p=ivec2(gl_FragCoord.xy);
    float ordered=(bayer[(p.y&3)*4+(p.x&3)]+0.5)/16.0;
#ifdef JKGM_IMPOSTOR_FRAGMENT_DEPTH
    // Each accepted sample must retain its own capture-plane ray, including
    // a replacement from the alternative-view buffer.
    vec2 depth_q=atlas_uv-vec2(0.5);
    vec3 depth_planes=vec3(dot(v_depth_ray0.xy,depth_q),
                           dot(v_depth_ray1.xy,depth_q),dot(v_depth_ray2.xy,depth_q));
#endif
    // Six cardinal views are already sorted by angular relevance on the
    // CPU. Prefer the dominant valid projection instead of always choosing
    // the largest reconstructed depth (which often belongs to an unrelated
    // side surface). A weaker view fills a missing primary, or blends only
    // where its projected surface agrees with the chosen one.
    // The final depth has already been read in view_sample(); enabling
    // parallax validation only adds arithmetic unless refinement retries.
    if(six_view_mode!=0 && use_depth!=0) {
        if(six_view_pixel_selection!=0) {
            // Pick a single complete capture hit per pixel. No colors,
            // normals, emission, or fragment depths from unrelated surfaces
            // are ever blended. Validation has already rejected inconsistent
            // reprojections inside view_sample().
            vec3 alpha=vec3(a.a,b.a,c.a);
            vec3 available=vec3(
                valid.x && weights.x>0.0 && (alpha.x>=alpha_threshold || cls.x>0.0)
                    && abs(z.x)<=0.55?weights.x:0.0,
                valid.y && weights.y>0.0 && (alpha.y>=alpha_threshold || cls.y>0.0)
                    && abs(z.y)<=0.55?weights.y:0.0,
                valid.z && weights.z>0.0 && (alpha.z>=alpha_threshold || cls.z>0.0)
                    && abs(z.z)<=0.55?weights.z:0.0);
            float nearest=-2.0;
            for(int k=0;k<3;++k)
                if(available[k]>0.0)nearest=max(nearest,z[k]);
            int first=-1,second=-1;
            float first_score=-1.0,second_score=-1.0;
            for(int k=0;k<3;++k) {
                if(available[k]<=0.0)continue;
                // Angular relevance is the main criterion. A restrained
                // depth preference helps plausible front surfaces win, but
                // cannot veto a differently oriented side or roof.
                float behind=max(0.0,nearest-z[k]);
                float score=available[k]*
                    (1.0-0.4*smoothstep(0.03,0.18,behind));
                if(score>first_score) {
                    second=first;second_score=first_score;
                    first=k;first_score=score;
                } else if(score>second_score) {
                    second=k;second_score=score;
                }
            }
            int chosen=first;
            if(first>=0 && second>=0 &&
               alpha[first]>=alpha_threshold &&
               alpha[second]>=alpha_threshold) {
                // Only a narrow angular/depth-score tie needs a transition.
                // Dither WHICH complete surface is used, never its geometry
                // or attributes. This costs no additional texture reads.
                float total=first_score+second_score;
                float gap=(first_score-second_score)/max(total,0.00001);
                float transition=1.0-smoothstep(0.03,0.28,gap);
                float alternate=transition*second_score/max(total,0.00001);
                if(ordered<alternate)chosen=second;
            }
            weights=vec3(0.0);
            if(chosen>=0)weights[chosen]=1.0;
        } else {
            // Original six-view depth-consistent weighted blending (A/B).
            vec3 alpha=vec3(a.a,b.a,c.a);
            vec3 available=vec3(valid.x && alpha.x>0.0?weights.x:0.0,
                                valid.y && alpha.y>0.0?weights.y:0.0,
                                valid.z && alpha.z>0.0?weights.z:0.0);
            int primary=-1;
            for(int k=0;k<3;++k)
                if(primary<0 && available[k]>0.0 && alpha[k]>=alpha_threshold)
                    primary=k;
            if(primary<0)for(int k=0;k<3;++k)
                if(primary<0 && available[k]>0.0 && cls[k]>0.0)
                    primary=k;
            if(primary<0)for(int k=0;k<3;++k)
                if(primary<0 && available[k]>0.0)
                    primary=k;
            if(primary>=0) {
                float primary_depth=z[primary];
                for(int k=0;k<3;++k)
                    if(k!=primary)
                        available[k]*=1.0-smoothstep(0.025,0.075,
                                                    abs(z[k]-primary_depth));
                available[primary]*=2.0;
                float total=available.x+available.y+available.z;
                weights=total>0.0?available/total:vec3(0.0);
            } else weights=vec3(0.0);
        }
    }
    bool expanded=ray_depth_blending!=0 && parallax_steps>0 && use_depth!=0 &&
                  v_depth_shift2.z>0.0 && fallback_limit>0;
    if(expanded) {
        ray_hit hits[11];
        hits[0]=make_ray_hit(a,sa,ea,cls.x,z.x,valid.x && weights.x>0.0,
                            v_uv_map0,v_depth_shift01.xy,v_depth_ray0,int(v_atlas_layers.x));
        hits[1]=make_ray_hit(b,sb,eb,cls.y,z.y,valid.y && weights.y>0.0,
                            v_uv_map1,v_depth_shift01.zw,v_depth_ray1,int(v_atlas_layers.y));
        hits[2]=make_ray_hit(c,sc,ec,cls.z,z.z,valid.z && weights.z>0.0,
                            v_uv_map2,v_depth_shift2.xy,v_depth_ray2,int(v_atlas_layers.z));
        int count=3;
        for(int i=0;i<8;++i) {
            if(i>=fallback_limit)break;
            int offset=(v_fallback_index*8+i)*3;
            vec4 info=texelFetch(fallback_records,offset+1);
            if(info.w<0.5)break;
            vec4 mapping=texelFetch(fallback_records,offset);
            vec3 ray=texelFetch(fallback_records,offset+2).xyz;
            float fc,fz;bool fv,fr;vec4 fs;vec3 fe;
            vec4 color=view_sample(mapping,info.xy,ray,int(info.z),fc,fz,fv,fs,fe,fr);
            hits[count++]=make_ray_hit(color,fs,fe,fc,fz,fv,mapping,info.xy,ray,int(info.z));
        }
        // If the CPU has no usable extra capture, keep the ordinary blend.
        if(count>3) {
            ivec3 chosen;vec3 selected_weights;
            select_ray_hits(hits,count,chosen,selected_weights);
            if(dot(selected_weights,vec3(1.0))>0.0) {
                ray_hit h0=hits[chosen.x],h1=hits[chosen.y],h2=hits[chosen.z];
                a=h0.color;b=h1.color;c=h2.color;
                sa=h0.surface;sb=h1.surface;sc=h2.surface;
                ea=h0.emission;eb=h1.emission;ec=h2.emission;
                cls=vec3(h0.cls,h1.cls,h2.cls);z=vec3(h0.z,h1.z,h2.z);
                weights=selected_weights;valid=greaterThan(weights,vec3(0.0));
#ifdef JKGM_IMPOSTOR_FRAGMENT_DEPTH
                depth_planes=vec3(h0.plane,h1.plane,h2.plane);
#endif
            } else {
                a=vec4(0.0);b=a;c=a;weights=vec3(0.0);valid=bvec3(false);
            }
        } else expanded=false;
    }
    bool ray_blend=expanded || (ray_depth_blending!=0 && parallax_steps>0 && use_depth!=0 &&
                   v_depth_shift2.z>0.0 && (v_view_weights.y>0.0 || v_view_weights.z>0.0));
    if(expanded) {
        // Selected hit weights already include depth and angular agreement.
    } else if(ray_blend) {
        // A ray miss is not evidence of transparency in other captures.
        // Normalize over valid intersections, retaining their actual alpha.
        // Select a nearest well-covered cluster (or any hit if all are faint).
        vec3 alpha=vec3(a.a,b.a,c.a);
        vec3 hits=vec3(valid.x?weights.x:0.0,valid.y?weights.y:0.0,valid.z?weights.z:0.0);
        float nearest=-2.0;
        for(int k=0;k<3;++k)if(hits[k]>0.0 && alpha[k]>=0.5)nearest=max(nearest,z[k]);
        if(nearest< -1.0)
            for(int k=0;k<3;++k)if(hits[k]>0.0)nearest=max(nearest,z[k]);
        for(int k=0;k<3;++k)hits[k]*=1.0-smoothstep(0.015,0.05,nearest-z[k]);
        float total=hits.x+hits.y+hits.z;
        if(total>0.0)weights=hits/total;
    } else if(six_view_mode==0 && (validate_parallax&4)!=0 && v_view_weights.y>0.0 &&
       (rejected.x || rejected.y || rejected.z)) {
        // Transfer only the weight of failed covered reprojections. Keep
        // true background weight intact; do not manufacture any coverage
        // if every view misses, or only weak fractional samples survive.
        vec3 alpha=vec3(a.a,b.a,c.a);
        vec3 lost=vec3(rejected.x?weights.x:0.0,
                       rejected.y?weights.y:0.0,
                       rejected.z?weights.z:0.0);
        vec3 surviving=vec3(alpha.x>0.0?weights.x:0.0,
                            alpha.y>0.0?weights.y:0.0,
                            alpha.z>0.0?weights.z:0.0);
        float total=surviving.x+surviving.y+surviving.z;
        if(total>0.00001 && max(alpha.x,max(alpha.y,alpha.z))>=0.5) {
            float recover=lost.x+lost.y+lost.z;
            weights=weights-lost+surviving*(recover/total);
        }
    }
    vec4 texel=a*weights.x+b*weights.y+c*weights.z;
    float fractional_coverage=dot(cls,weights);
    bool fractional=fractional_coverage>0.5*texel.a;
    float threshold=fractional?ordered:alpha_threshold;
    // On a coverage failure, query additional nearby captures from the
    // optional per-instance texture buffer. Only a surviving, validated
    // sample with enough alpha replaces the complete primary result.
    // Existing valid pixels incur no additional atlas texture reads.
    if(!expanded && texel.a<threshold && fallback_limit>0 && use_depth!=0 &&
       v_depth_shift2.z>0.0 && ((validate_parallax&1)!=0 || parallax_steps>0)) {
        for(int i=0;i<8;++i) {
            if(i>=fallback_limit)break;
            int offset=(v_fallback_index*8+i)*3;
            vec4 info=texelFetch(fallback_records,offset+1);
            if(info.w<0.5)break;
            vec4 map=texelFetch(fallback_records,offset);
            vec4 ray=texelFetch(fallback_records,offset+2);
            float fc=0.0,fz=0.0;
            bool fv=false,fr=false;
            vec4 fs=vec4(0.0,0.0,0.0,-1.0);
            vec3 fe=vec3(0.0);
            vec4 candidate=view_sample(map,info.xy,ray.xyz,int(info.z),
                                       fc,fz,fv,fs,fe,fr);
            bool fractional_fallback=fc>0.5*candidate.a;
            float required=fractional_fallback?ordered:alpha_threshold;
            if(candidate.a<required)continue;
            // A fallback is a single surviving surface, not an extra
            // interpolated layer. Keep every downstream attachment aligned.
            a=candidate;b=vec4(0.0);c=vec4(0.0);
            cls=vec3(fc,0.0,0.0);
            z=vec3(fz,0.0,0.0);
            valid=bvec3(fv,false,false);
#ifdef JKGM_IMPOSTOR_FRAGMENT_DEPTH
            depth_planes.x=dot(ray.xy,depth_q);
#endif
            sa=fs;sb=vec4(0.0,0.0,0.0,-1.0);sc=sb;
            ea=fe;eb=vec3(0.0);ec=vec3(0.0);
            weights=vec3(1.0,0.0,0.0);
            texel=candidate;
            fractional_coverage=fc;
            threshold=required;
            break;
        }
    }
    if(texel.a<threshold)discard;
    // Premultiplied atlas coverage avoids dark filtering fringes.
    vec3 pigment=texel.rgb/max(texel.a,0.00001);
    vec3 w=weights;
    if(six_view_mode==0 && !ray_blend && use_depth!=0 &&
       v_depth_shift2.w>0.0 && v_view_weights.y>0.0) {
        vec3 coverage=vec3(a.a,b.a,c.a)*weights;
        w.x*=surface_weight(z.x,valid.x,z.y,valid.y,coverage.y)
            *surface_weight(z.x,valid.x,z.z,valid.z,coverage.z);
        w.y*=surface_weight(z.y,valid.y,z.x,valid.x,coverage.x)
            *surface_weight(z.y,valid.y,z.z,valid.z,coverage.z);
        w.z*=surface_weight(z.z,valid.z,z.x,valid.x,coverage.x)
            *surface_weight(z.z,valid.z,z.y,valid.y,coverage.y);
        vec4 weighted=a*w.x+b*w.y+c*w.z;
        // Normalize by surviving premultiplied alpha. Depth weighting
        // still changes pigment only, not the recovered coverage/mask.
        if(weighted.a>0.00001)pigment=weighted.rgb/weighted.a;
        else w=weights;
    }
    vec3 shaded=pigment;
    vec3 normal=vec3(0.0);
    float receiver_light=1.0;
    if(use_surface!=0) {
        vec4 surfaces[3]=vec4[3](sa,sb,sc);
        vec4 colors[3]=vec4[3](a,b,c);
        vec3 lit_sum=vec3(0.0),local_normal=vec3(0.0);
        float light_sum=0.0,total=0.0;
        // The live ambient/CMP is independent of the shared capture.
        // Surface values retain authored mode and static + extra light.
        for(int k=0;k<3;++k) {
            if(surfaces[k].a<0.0 || w[k]<=0.0)continue;
            float authored=round(surfaces[k].a*3.0);
            float mode=min(authored,v_normal1.w);
            float raw=surfaces[k].b*2.0;
            if((atlas_packing&2)!=0) {
                int code=int(round(surfaces[k].b*255.0));
                authored=float(code&3);
                mode=min(authored,v_normal1.w);
                raw=float(code>>2)*(2.0/63.0);
            }
            float bright=mode<0.5?1.0:max(raw,v_normal0.w);
            // The ambient may be overbright; preserve authored 0..2
            // data. Color cap follows the configured baked-light policy.
            float limit=use_surface==2?2.0:1.0;
            vec3 light=max(vec3(pow(clamp(bright,0.0,limit),1.8))*v_light_cmp,vec3(0.0));
            if(use_surface==1)light=min(light,vec3(1.0));
            light*=v_sector_light_scale;
            if(use_surface==1)light=min(light,vec3(1.0));
            float coverage=colors[k].a*w[k];
            lit_sum+=colors[k].rgb*w[k]*light;
            light_sum+=dot(light,vec3(0.2126,0.7152,0.0722))*coverage;
            local_normal+=gbuffer_oct_decode(surfaces[k].rg)*coverage;
            total+=coverage;
        }
        if(total>0.00001) {
            shaded=lit_sum/total;
            receiver_light=light_sum/total;
            vec3 vn=mat3(v_normal0.xyz,v_normal1.xyz,v_normal2)*local_normal;
            float h=max(projection.x,0.0001);
            float v=h/max(projection.y,0.0001);
            vec3 projected=vec3(vn.x*h,vn.z*v,vn.y);
            if(dot(projected,projected)>1e-16)normal=normalize(projected);
        }
    }
    out_color=vec4(shaded,1.0);
    float emission_coverage=dot(w,vec3(a.a,b.a,c.a));
    vec3 emission=(ea*w.x+eb*w.y+ec*w.z)/max(emission_coverage,0.00001);
    out_emissive=vec4(emission,receiver_light);
    out_normal=gbuffer_pack_normal(normal,1.0,receiver_light);
    float forward_depth=1.0/max(gl_FragCoord.w,0.00000001);
#ifdef JKGM_IMPOSTOR_FRAGMENT_DEPTH
    // Match the perspective convention in impostor_debug.vert:
    // clip.z=-reciprocal_far, clip.w=view_forward. Use the very same
    // reconstructed forward distance for hardware and G-buffer depth.
    gl_FragDepth=gl_FragCoord.z;
    if(use_depth!=0 && v_depth_eye_ratio>0.0) {
        // Convert parallel-ray estimates to the actual perspective ray
        // through this billboard pixel. Sampling UVs is still approximate.
        // Perspective-corrected samples already report converging-ray depth.
        vec3 denom=v_depth_shift2.z>1.5?vec3(1.0):
            vec3(1.0)-v_depth_eye_ratio*depth_planes;
        vec3 dw=w*vec3(a.a,b.a,c.a);
        for(int k=0;k<3;++k) {
            if(!valid[k] || denom[k]<=0.1)dw[k]=0.0;
        }
        float total=dw.x+dw.y+dw.z;
        if(total>0.00001) {
            // Bound the inferred surface to the padded local capture span.
            vec3 t=clamp(z/max(denom,vec3(0.1)),vec3(-0.5),vec3(0.5));
            float offset=dot(dw,t)/total;
            forward_depth*=1.0-v_depth_eye_ratio*offset;
            if(forward_depth<=max(projection.z,0.00001))discard;
            float ndc_z=-projection.z/forward_depth;
            gl_FragDepth=clamp(gl_DepthRange.near+
                (0.5+0.5*ndc_z)*gl_DepthRange.diff,0.0,1.0);
        }
    }
#endif
    out_depth=vec4(32.0*forward_depth,pigment);
    out_pigment=vec4(pigment,1.0);
}
