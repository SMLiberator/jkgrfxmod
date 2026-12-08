#version 330 core
#include "gbuffer_normal_packed.glsl"
uniform sampler2DArray atlas_texture,atlas_depth,atlas_surface,atlas_emission;
uniform int use_depth,use_surface,use_emission,atlas_packing,validate_parallax;
uniform float alpha_threshold;
uniform int impostor_debug_mode;
uniform int normal_reprojection_grid; // signed atlas axis, zero = off
uniform vec4 jk_color_filter,jk_color_tint,jk_color_add_fade;
uniform float jk_light_limit;
uniform vec4 projection;
flat in vec4 v_normal0,v_normal1;
flat in vec3 v_normal2,v_light_cmp,v_sector_tint;
flat in float v_transition;
// Identical screen-door partition to gpu_material_dither_threshold().
// Impostor keeps pixels where the outgoing 3DO discards, preserving depth.
float impostor_transition_threshold() {
    ivec2 p=ivec2(gl_FragCoord.xy)&ivec2(3);
    int lo=(((p.x^p.y)&1)<<1)|(p.y&1);
    int hi=((((p.x>>1)^(p.y>>1))&1)<<1)|((p.y>>1)&1);
    return (float(4*lo+hi)+0.5)/16.0;
}
flat in vec3 v_atlas_layers,v_view_weights;
flat in vec4 v_uv_map0,v_uv_map1,v_uv_map2,v_depth_shift01,v_depth_shift2;
flat in vec3 v_depth_ray0,v_depth_ray1,v_depth_ray2;
flat in float v_depth_eye_ratio;
in vec2 atlas_uv;
noperspective in vec2 billboard_corner;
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
// Reconstruct the same model-local capture basis as make_impostor_capture_view.
// Stored surface normals are model-local, not capture-space normals.
mat3 normal_capture_basis(int layer) {
    int axis=abs(normal_reprojection_grid);
    vec2 index=vec2(layer%axis,layer/axis);
    vec3 front;
    if(normal_reprojection_grid<0) {
        vec2 p=2.0*index/float(axis-1)-1.0;
        front=normalize(vec3(0.5*(p.x+p.y),0.5*(p.x-p.y),
                             1.0-max(abs(p.x),abs(p.y))));
    } else {
        vec2 p=2.0*(index+0.5)/float(axis)-1.0;
        front=gbuffer_oct_decode(p*0.5+0.5);
    }
    vec3 forward=-front;
    vec3 ref=abs(forward.z)>0.98?vec3(0,1,0):vec3(0,0,1);
    vec3 right=normalize(cross(forward,ref));
    vec3 up=cross(right,forward);
    return mat3(right,up,front);
}
vec3 decode_local_normal(vec4 packed_surface) {
    vec2 oct=packed_surface.rg;
    if((atlas_packing&2)!=0) {
        uvec3 bytes=uvec3(floor(packed_surface.rgb*255.0+0.5));
        uint code=bytes.x | (bytes.y<<8u) | (bytes.z<<16u);
        oct=vec2(float(code&63u),float((code>>6u)&63u))/63.0;
    }
    return gbuffer_oct_decode(oct);
}
// The current ray in normalized capture coordinates is (base+slope*h,h).
// Intersect it with the plane through the seed texel's measured position.
// Nearest depth/normal are paired even when optional bilinear depth is on.
// A measured destination depth must agree before accepting the prediction.
bool normal_reproject(vec2 seed,vec2 mapped,vec2 shift,vec3 ray,vec2 q,
                      int layer,bool perspective,out vec2 corrected) {
    if(normal_reprojection_grid==0 || use_surface==0)return false;
    if(any(lessThan(seed,vec2(0.0))) || any(greaterThan(seed,vec2(1.0))))return false;
    ivec2 size=textureSize(atlas_depth,0).xy;
    ivec2 at=clamp(ivec2(seed*vec2(size)),ivec2(0),size-1);
    ivec3 texel=ivec3(at,layer);
    float z=texelFetch(atlas_depth,texel,0).r;
    if(z>=1.0)return false;
    vec3 local=decode_local_normal(texelFetch(atlas_surface,texel,0));
    vec3 n=transpose(normal_capture_basis(layer))*local;
    vec2 seed_center=(vec2(at)+0.5)/vec2(size);
    float h0=0.5-z*(255.0/254.0);
    vec2 base=vec2(0.5)+mapped,slope=shift;
    float denom=1.0,plane=0.0;
    if(perspective) {
        plane=dot(ray.xy,q);
        denom=1.0-v_depth_eye_ratio*plane;
        if(denom<=0.1)return false;
        base=vec2(0.5)+mapped/denom;
        slope-=mapped*(v_depth_eye_ratio*ray.z/denom);
    }
    float incidence=dot(n,vec3(slope,1.0));
    // Avoid unstable intersections near a tangent ray.
    if(abs(incidence)<=0.15*length(vec3(slope,1.0)))return false;
    float h=(dot(n.xy,seed_center-base)+n.z*h0)/incidence;
    if(abs(h)>0.5)return false;
    if(perspective && abs((h*ray.z-plane)/denom)>0.5)return false;
    vec2 uv=base+slope*h;
    if(any(lessThan(uv,vec2(0.0))) || any(greaterThan(uv,vec2(1.0))))return false;
    // No extrapolation across empty space or large depth discontinuities.
    // Compare the predicted plane to the actual destination texel center,
    // allowing R8 quantization and a small texel-scale positional error.
    ivec2 dst=clamp(ivec2(uv*vec2(size)),ivec2(0),size-1);
    float measured=texelFetch(atlas_depth,ivec3(dst,layer),0).r;
    if(measured>=1.0)return false;
    vec2 dst_center=(vec2(dst)+0.5)/vec2(size);
    float actual_h=0.5-measured*(255.0/254.0);
    float residual=abs(dot(n,vec3(dst_center-seed_center,actual_h-h0)));
    float tolerance=2.0/254.0+dot(abs(n.xy),1.0/vec2(size));
    if(residual>tolerance)return false;
    vec2 expected=parallax_expected_uv(mapped,shift,ray,q,measured,perspective);
    vec2 uv_tolerance=1.5/vec2(size)+(abs(slope)+abs(shift))/254.0;
    if(any(greaterThan(abs(expected-uv),uv_tolerance)))return false;
    corrected=uv;
    return true;
}
// Per-view diagnostic codes. Only presentation modes 3..5 consume these;
// none of the return conditions or recovery decisions depend on the codes.
const int SAMPLE_OK=0, SAMPLE_SEED=1, SAMPLE_BOUNDS=2,
          SAMPLE_VALIDATE=3, SAMPLE_ALPHA=4, SAMPLE_GRAZING=5,
          SAMPLE_FINAL_DEPTH=6;
// Sample each source in its own projected coordinate frame, preserving
// premultiplied pigment and binary/fractional alpha classification.
vec4 view_sample(vec4 mapping,vec2 depth_shift,vec3 ray,int layer,
                 out float fractional,out float ray_depth,out bool valid_depth,
                 out vec4 surface,out vec3 emission,out bool rejected,out int status,
                 out int retry) {
    vec2 q=atlas_uv-vec2(0.5);
    vec2 mapped=vec2(dot(mapping.xy,q),dot(mapping.zw,q));
    vec2 uv=mapped+vec2(0.5);
    fractional=0.0;
    ray_depth=0.0;
    valid_depth=false;
    rejected=false;
    status=SAMPLE_OK;
    // Bit 0: retry attempted; bit 1: original covered rejection;
    // bit 2: retry passed validation (not necessarily nonzero alpha).
    retry=0;
    bool seed_missing=false;
    surface=vec4(0.0,0.0,0.0,-1.0);
    emission=vec3(0.0);
    bool perspective=use_depth!=0 && v_depth_shift2.z>1.5;
    if(perspective) {
        // Inverse project the current pixel's converging ray, not a
        // parallel ray. P=Q*(1-r*t)+d*span*t; r=span/eye distance.
        float plane=dot(ray.xy,q);
        float denom=1.0-v_depth_eye_ratio*plane;
        if(denom<=0.1){status=SAMPLE_GRAZING;return vec4(0.0);}
        float z=1.0;
        vec2 seed_uv=uv;
        if(all(greaterThanEqual(uv,vec2(0.0))) && all(lessThanEqual(uv,vec2(1.0))))
            z=texture(atlas_depth,vec3(uv,float(layer))).r;
        if(z>=1.0) {
            // A magnified near silhouette may extend beyond the original
            // footprint. Try a near-plane seed only when the first misses.
            float near_scale=1.0-0.5*v_depth_eye_ratio;
            float near_h=(0.5+near_scale*plane)/ray.z;
            vec2 seed=vec2(0.5)+mapped*near_scale+depth_shift*near_h;
            if(all(greaterThanEqual(seed,vec2(0.0))) && all(lessThanEqual(seed,vec2(1.0)))) {
                z=texture(atlas_depth,vec3(seed,float(layer))).r;
                seed_uv=seed;
            }
        }
        if(z>=1.0){status=SAMPLE_SEED;return vec4(0.0);}
        float h=0.5-z*(255.0/254.0);
        float t=clamp((h*ray.z-plane)/denom,-0.5,0.5);
        uv=vec2(0.5)+mapped*(1.0-v_depth_eye_ratio*t)+h*depth_shift;
        vec2 corrected;
        if(normal_reprojection_grid!=0 &&
           normal_reproject(seed_uv,mapped,depth_shift,ray,q,layer,true,corrected))
            uv=corrected;
        if(any(lessThan(uv,vec2(0.0))) || any(greaterThan(uv,vec2(1.0)))) {
            status=SAMPLE_BOUNDS;return vec4(0.0);
        }
    } else {
        if(any(lessThan(uv,vec2(0.0))) || any(greaterThan(uv,vec2(1.0)))) {
            status=SAMPLE_BOUNDS;return vec4(0.0);
        }
        if(use_depth!=0 && v_depth_shift2.z>0.0) {
            // Original parallel-ray inverse warp.
            float z=texture(atlas_depth,vec3(uv,float(layer))).r;
            if(z<1.0) {
                vec2 seed_uv=uv;
                uv+=(0.5-z*(255.0/254.0))*depth_shift;
                vec2 corrected;
                if(normal_reprojection_grid!=0 &&
                   normal_reproject(seed_uv,mapped,depth_shift,ray,q,layer,false,corrected))
                    uv=corrected;
                if(any(lessThan(uv,vec2(0.0))) || any(greaterThan(uv,vec2(1.0)))) {
                    status=SAMPLE_BOUNDS;return vec4(0.0);
                }
            } else seed_missing=true;
        }
    }
    vec4 texel=texture(atlas_texture,vec3(uv,float(layer)));
    bool need_ray_depth=v_depth_shift2.w>0.0;
    bool validate=(validate_parallax&1)!=0 && use_depth!=0 && v_depth_shift2.z>0.0;
    bool refine=validate && (validate_parallax&2)!=0;
#ifdef JKGM_IMPOSTOR_FRAGMENT_DEPTH
    need_ray_depth=need_ray_depth || v_depth_eye_ratio>0.0;
#endif
    if(use_depth!=0 && (need_ray_depth || validate) && (texel.a>0.0 || refine)) {
        // Read depth at the final (possibly parallax-corrected) UV, not
        // at the initial guess. Convert to distance along the common
        // current-view ray, in units of the capture span. Positive is near.
        float z=texture(atlas_depth,vec3(uv,float(layer))).r;
        if(validate) {
            // A color sample must agree with its own depth, not only
            // with the depth at the seed UV. Re-evaluate the same inverse
            // mapping with the destination depth and measure the residual
            // in source texels. Reject this VIEW, before alpha blending.
            if(z>=1.0){status=SAMPLE_FINAL_DEPTH;return vec4(0.0);}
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
                if(!refine){status=SAMPLE_VALIDATE;return vec4(0.0);}
                retry=1|(rejected?2:0);
                // One extra fixed-point iteration, only on failed samples.
                // Reuse the depth just read; sample the new UV's own depth
                // before accepting its pigment, normals or emission.
                if(any(lessThan(expected,vec2(0.0))) ||
                   any(greaterThan(expected,vec2(1.0)))) {
                    status=SAMPLE_BOUNDS;return vec4(0.0);
                }
                uv=expected;
                z=texture(atlas_depth,vec3(uv,float(layer))).r;
                if(z>=1.0){status=SAMPLE_FINAL_DEPTH;return vec4(0.0);}
                expected=parallax_expected_uv(mapped,depth_shift,ray,q,z,perspective);
                if(any(greaterThan(abs(expected-uv),tolerance))) {
                    status=SAMPLE_VALIDATE;return vec4(0.0);
                }
                texel=texture(atlas_texture,vec3(uv,float(layer)));
                retry|=4;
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
    if(texel.a<=0.0)status=seed_missing?SAMPLE_SEED:SAMPLE_ALPHA;
    return texel;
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
vec3 impostor_light_cap(vec3 value) {
    return jk_light_limit<=1.0?clamp(value,vec3(0.0),vec3(1.0)):max(value,vec3(0.0));
}
// Match cached 3DO ordering for neutral vertex RGB. Colored vertices
// bake their RGB into pigment, so nonlinear palette effects approximate.
vec3 impostor_light(float brightness,vec3 cmp,vec3 sector_tint) {
    if(jk_light_limit<=1.0)brightness=min(brightness,1.0);
    vec3 light=impostor_light_cap(vec3(pow(max(brightness,0.0),1.8))*cmp);
    if(jk_color_filter.w>0.5 || any(greaterThan(abs(sector_tint),vec3(0.00001)))) {
        vec3 v=pow(light,vec3(1.0/1.8));
        if(any(greaterThan(jk_color_filter.xyz,vec3(0.5))))
            v*=step(vec3(0.5),jk_color_filter.xyz);
        vec3 t=clamp(jk_color_tint.xyz+sector_tint,vec3(-4.0, -4.0, -4.0),vec3(4.0));
        v=impostor_light_cap(v*(vec3(1.0)+t-0.5*(t.yzx+t.zxy)));
        v=impostor_light_cap(v+jk_color_add_fade.xyz);
        v*=jk_color_add_fade.w;
        light=pow(impostor_light_cap(v),vec3(1.8));
    }
    return light;
}
void impostor_decode_surface(vec4 packed_surface,out vec2 oct,out float authored,
                             out float raw,out float extra) {
    if((atlas_packing&2)!=0) {
        uvec3 bytes=uvec3(floor(packed_surface.rgb*255.0+0.5));
        uint code=bytes.x | (bytes.y<<8u) | (bytes.z<<16u);
        oct=vec2(float(code&63u),float((code>>6u)&63u))/63.0;
        raw=float((code>>12u)&31u)*(2.0/31.0);
        extra=float((code>>17u)&31u)*(2.0/31.0);
        authored=float((code>>22u)&3u);
    } else {
        oct=packed_surface.rg;
        raw=packed_surface.b*2.0;
        int code=int(round(packed_surface.a*255.0));
        authored=float(code&3);
        extra=float(code>>2)*(2.0/63.0);
    }
}
// Diagnostics use the submitted plane depth even for absent atlas
// fragments. They are depth-tested against scene geometry, but deliberately
// do not reproduce per-fragment depth reconstruction or alpha discards.
void diagnostic_pixel(vec3 color) {
    out_color=vec4(0.0,0.0,0.0,1.0);
    out_emissive=vec4(color,0.0);
    out_normal=gbuffer_pack_normal(vec3(0.0),1.0,0.0);
    out_depth=vec4(32.0/max(gl_FragCoord.w,0.00000001),0.0,0.0,0.0);
    out_pigment=vec4(0.0,0.0,0.0,1.0);
#ifdef JKGM_IMPOSTOR_FRAGMENT_DEPTH
    gl_FragDepth=gl_FragCoord.z;
#endif
}
vec3 diagnostic_failure(int status) {
    if(status==SAMPLE_SEED)return vec3(0.05,0.15,1.0); // blue
    if(status==SAMPLE_BOUNDS)return vec3(0.0,1.0,1.0); // cyan
    if(status==SAMPLE_VALIDATE)return vec3(1.0,0.0,1.0); // magenta
    if(status==SAMPLE_ALPHA)return vec3(1.0,0.3,0.0); // orange
    if(status==SAMPLE_GRAZING)return vec3(1.0,0.0,0.0); // red
    if(status==SAMPLE_FINAL_DEPTH)return vec3(0.45,0.0,0.8); // violet
    return vec3(0.03);
}
vec3 recover_coverage(vec3 weights,vec3 alpha,bvec3 rejected) {
    if((validate_parallax&4)!=0 && v_view_weights.y>0.0 &&
       (rejected.x || rejected.y || rejected.z)) {
        // Transfer only the weight of failed covered reprojections. Keep
        // true background weight intact; do not manufacture any coverage
        // if every view misses, or only weak fractional samples survive.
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
    return weights;
}
bool diagnostic_coverage_pass(float alpha,float fractional_coverage,float ordered) {
    if(fractional_coverage>0.5*alpha) {
        float coverage=clamp(alpha,0.0,1.0);
        return ordered>=coverage*(1.0-v_transition) && ordered<coverage;
    }
    return alpha>=alpha_threshold && v_transition>=1.0-impostor_transition_threshold();
}
void main() {
    if(impostor_debug_mode==2) {
        // Real submitted quad perimeter, not atlas UV [0,1] or alpha
        // coverage. Draw before sampling, validation and transition
        // discards, so missing texels cannot hide the diagnostic border.
        vec2 edge=min(billboard_corner,vec2(1.0)-billboard_corner);
        vec2 pixel=edge/max(fwidth(billboard_corner),vec2(0.000001));
        if(min(pixel.x,pixel.y)<1.5) {
            // Emissive green and normal-exempt G-buffer class keep the
            // border readable in dark sectors. Use the actual plane depth.
            diagnostic_pixel(vec3(0.05,1.0,0.05));
            return;
        }
    }
    vec3 cls=vec3(0.0),z=vec3(0.0);
    bvec3 valid=bvec3(false),rejected=bvec3(false);
    ivec3 status=ivec3(SAMPLE_OK),retry=ivec3(0);
    vec4 sa=vec4(0,0,0,-1),sb=sa,sc=sa;
    vec3 ea=vec3(0.0),eb=ea,ec=ea;
    vec4 a=view_sample(v_uv_map0,v_depth_shift01.xy,v_depth_ray0,
                       int(v_atlas_layers.x),cls.x,z.x,valid.x,sa,ea,rejected.x,status.x,retry.x);
    vec4 b=vec4(0.0),c=vec4(0.0);
    if(v_view_weights.y>0.0)
        b=view_sample(v_uv_map1,v_depth_shift01.zw,v_depth_ray1,
                      int(v_atlas_layers.y),cls.y,z.y,valid.y,sb,eb,rejected.y,status.y,retry.y);
    if(v_view_weights.z>0.0)
        c=view_sample(v_uv_map2,v_depth_shift2.xy,v_depth_ray2,
                      int(v_atlas_layers.z),cls.z,z.z,valid.z,sc,ec,rejected.z,status.z,retry.z);
    vec3 weights=v_view_weights;
    const float bayer[16]=float[16](0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5);
    ivec2 p=ivec2(gl_FragCoord.xy);
    float ordered=(bayer[(p.y&3)*4+(p.x&3)]+0.5)/16.0;
#ifdef JKGM_IMPOSTOR_FRAGMENT_DEPTH
    // Per-view plane offsets for reconstructed scene depth.
    vec2 depth_q=atlas_uv-vec2(0.5);
    vec3 depth_planes=vec3(dot(v_depth_ray0.xy,depth_q),
                           dot(v_depth_ray1.xy,depth_q),dot(v_depth_ray2.xy,depth_q));
#endif
    weights=recover_coverage(weights,vec3(a.a,b.a,c.a),rejected);
    vec4 texel=a*weights.x+b*weights.y+c*weights.z;
    float fractional_coverage=dot(cls,weights);
    bool fractional=fractional_coverage>0.5*texel.a;
    if(impostor_debug_mode>=3) {
        // Use the very same alpha and recovered weights as normal coverage.
        // Diagnostic modes keep rejected/background pixels visible.
        float coverage=clamp(texel.a,0.0,1.0);
        vec3 contribution=weights*vec3(a.a,b.a,c.a);
        int count=0;
        for(int k=0;k<3;++k)if(contribution[k]>0.0)++count;
        if(impostor_debug_mode==3) {
            diagnostic_pixel(vec3(coverage));
        } else if(impostor_debug_mode==6) {
            // Reconstruct the exact pre-cutoff coverage decision without
            // the optional retry. A successful retry would otherwise
            // have returned zero; restore its original rejection flag so
            // optional coverage recovery also matches the no-retry path.
            vec3 before_alpha=vec3(a.a,b.a,c.a),before_cls=cls;
            bvec3 before_rejected=rejected;
            bool attempted=false,repaired=false;
            for(int k=0;k<3;++k) {
                if(v_view_weights[k]<=0.0 || (retry[k]&1)==0)continue;
                attempted=true;
                if((retry[k]&4)!=0) {
                    repaired=repaired || contribution[k]>0.0;
                    before_alpha[k]=0.0;
                    before_cls[k]=0.0;
                    before_rejected[k]=(retry[k]&2)!=0;
                }
            }
            vec3 before_weights=recover_coverage(v_view_weights,before_alpha,before_rejected);
            float before=before_alpha.x*before_weights.x+
                         before_alpha.y*before_weights.y+before_alpha.z*before_weights.z;
            bool was=diagnostic_coverage_pass(before,dot(before_cls,before_weights),ordered);
            bool now=diagnostic_coverage_pass(texel.a,fractional_coverage,ordered);
            vec3 color=vec3(0.015);
            if(now && !was)color=vec3(0.05,1.0,0.05); // saved pixel
            else if(was && !now)color=vec3(1.0,0.0,0.0); // newly lost
            else if(repaired)color=now?vec3(0.0,0.8,1.0):vec3(1.0,1.0,0.0);
            else if(attempted)color=vec3(1.0,0.0,1.0);
            else if(now)color=vec3(0.22);
            diagnostic_pixel(color);
        } else if(impostor_debug_mode==5) {
            // Coverage contributors before the optional pigment-only depth weighting.
            vec3 color=count==0?vec3(0.03):count==1?vec3(1.0,0.3,0.0):
                       count==2?vec3(0.0,0.7,1.0):vec3(0.05,1.0,0.05);
            diagnostic_pixel(color);
        } else {
            bool coverage_pass=fractional?ordered<coverage:texel.a>=alpha_threshold;
            bool transition_pass=fractional?ordered>=coverage*(1.0-v_transition):
                                  v_transition>=1.0-impostor_transition_threshold();
            vec3 color;
            if(coverage_pass && transition_pass)color=vec3(0.05,0.5,0.05);
            else if(coverage_pass)color=vec3(0.5);
            else if(count>0)color=vec3(1.0,1.0,0.0);
            else {
                // For a completely missing pixel, report the failure of
                // the most heavily weighted active source, not a zero-
                // weight unused slot. Ties are stable in atlas slot order.
                float best=-1.0;
                int reason=SAMPLE_ALPHA;
                for(int k=0;k<3;++k) {
                    if(status[k]!=SAMPLE_OK && v_view_weights[k]>0.0 &&
                       v_view_weights[k]>best) {
                        best=v_view_weights[k];reason=status[k];
                    }
                }
                color=diagnostic_failure(reason);
            }
            diagnostic_pixel(color);
        }
        return;
    }
    if(fractional) {
        // Complement the outgoing 3DO's alpha*(1-transition) interval.
        // With matching coverage, exactly one representation owns every
        // originally covered screen-door pixel throughout the handoff.
        float coverage=clamp(texel.a,0.0,1.0);
        float split=coverage*(1.0-v_transition);
        if(ordered<split || ordered>=coverage)discard;
    } else {
        if(texel.a<alpha_threshold)discard;
        if(v_transition<1.0-impostor_transition_threshold())discard;
    }
    // Premultiplied atlas coverage avoids dark filtering fringes.
    vec3 pigment=texel.rgb/max(texel.a,0.00001);
    vec3 w=weights;
    if(use_depth!=0 && v_depth_shift2.w>0.0 && v_view_weights.y>0.0) {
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
    // Unshaded impostors still receive global color effects.
    vec3 fallback=use_surface!=0
        ?impostor_light(v_normal1.w<0.5?1.0:v_normal0.w,v_light_cmp,v_sector_tint)
        :impostor_light(1.0,vec3(1.0),vec3(0.0));
    vec3 shaded=pigment*fallback;
    vec3 normal=vec3(0.0);
    float receiver_light=dot(fallback,vec3(0.2126,0.7152,0.0722));
    if(use_surface!=0) {
        vec4 surfaces[3]=vec4[3](sa,sb,sc);
        vec4 colors[3]=vec4[3](a,b,c);
        vec3 lit_sum=vec3(0.0),local_normal=vec3(0.0);
        float light_sum=0.0,total=0.0;
        // The live ambient/CMP is independent of the shared capture.
        // Surface values retain authored mode and static + extra light.
        for(int k=0;k<3;++k) {
            if(w[k]<=0.0 || colors[k].a<=0.0)continue;
            float coverage=colors[k].a*w[k];
            vec3 light=fallback;
            if(surfaces[k].a>=0.0) {
                vec2 oct;
                float authored,raw,extra;
                impostor_decode_surface(surfaces[k],oct,authored,raw,extra);
                float mode=min(authored,v_normal1.w);
                float bright=mode<0.5?1.0:max(mode>=2.5?raw:extra,v_normal0.w);
                light=impostor_light(bright,v_light_cmp,v_sector_tint);
                local_normal+=gbuffer_oct_decode(oct)*coverage;
            }
            // Missing nearest metadata must not become fullbright or
            // exclude a valid filtered color from the lighting average.
            lit_sum+=colors[k].rgb*w[k]*light;
            light_sum+=dot(light,vec3(0.2126,0.7152,0.0722))*coverage;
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
