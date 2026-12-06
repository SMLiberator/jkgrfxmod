#version 330 core
#include "gbuffer_normal_packed.glsl"
uniform sampler2DArray atlas_texture,atlas_depth,atlas_surface,atlas_emission;
uniform int use_depth,use_surface,use_emission,atlas_packing,validate_parallax;
uniform int fallback_limit;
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
    if(perspective) {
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
#ifdef JKGM_IMPOSTOR_FRAGMENT_DEPTH
    // Each accepted sample must retain its own capture-plane ray, including
    // a replacement from the alternative-view buffer.
    vec2 depth_q=atlas_uv-vec2(0.5);
    vec3 depth_planes=vec3(dot(v_depth_ray0.xy,depth_q),
                           dot(v_depth_ray1.xy,depth_q),dot(v_depth_ray2.xy,depth_q));
#endif
    if((validate_parallax&4)!=0 && v_view_weights.y>0.0 &&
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
    const float bayer[16]=float[16](0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5);
    ivec2 p=ivec2(gl_FragCoord.xy);
    bool fractional=fractional_coverage>0.5*texel.a;
    float threshold=fractional?(bayer[(p.y&3)*4+(p.x&3)]+0.5)/16.0:alpha_threshold;
    // On a coverage failure, query additional nearby captures from the
    // optional per-instance texture buffer. Only a surviving, validated
    // sample with enough alpha replaces the complete primary result.
    // Existing valid pixels incur no additional atlas texture reads.
    if(texel.a<threshold && fallback_limit>0 && use_depth!=0 &&
       v_depth_shift2.z>0.0 && (validate_parallax&1)!=0) {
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
            float required=fractional_fallback?
                (bayer[(p.y&3)*4+(p.x&3)]+0.5)/16.0:alpha_threshold;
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
