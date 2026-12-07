// Shared GPU material evaluation for cached SithWorld and 3DO geometry.
// Included verbatim into both GLSL 3.30 fragment shaders at load time.
// Keep geometry-specific lighting, sky projection and transforms outside.
// Texture inputs are normalized UV coordinates, independent of their source.
// Authored mapping and color-layer operations. The secondary layer must not
// change base alpha: shadow masks and opaque/transparent routing use it.
vec2 gpu_albedo_coordinates(vec2 uv,vec3 world_pos,vec3 local_pos,
                            int mapping,vec2 scale,vec2 offset)
{
    vec2 coords=mapping==1?world_pos.xy:(mapping==2?local_pos.xy:uv);
    return coords*scale+offset;
}
vec3 gpu_albedo_layer_blend(vec3 base,vec4 layer,vec4 factor,int blend)
{
    vec3 pigment=layer.rgb*factor.rgb;
    float weight=clamp(layer.a*factor.a,0.0,1.0);
    if(blend==1)return base*mix(vec3(1.0),2.0*pigment,weight);
    if(blend==2)return base+pigment*weight;
    if(blend==3)return mix(base,pigment,weight);
    return base*mix(vec3(1.0),pigment,weight);
}
// Mapping mode zero keeps the legacy UV path. The secondary sampler is
// optional on GPUs without a free fragment texture unit.
uniform int authored_albedo_primary_mode;
uniform vec4 authored_albedo_primary_transform;
#ifdef JKGM_AUTHORED_ALBEDO_LAYER
uniform sampler2D authored_albedo_map;
uniform int authored_albedo_secondary_mode,authored_albedo_secondary_blend;
uniform vec4 authored_albedo_secondary_transform,authored_albedo_secondary_factor;
#endif
bool gpu_authored_needs_world()
{
    if(authored_albedo_primary_mode==2)return true;
#ifdef JKGM_AUTHORED_ALBEDO_LAYER
    return authored_albedo_secondary_mode==2;
#else
    return false;
#endif
}
vec2 gpu_authored_primary_uv(vec2 uv,vec3 world_pos,vec3 local_pos)
{
    if(authored_albedo_primary_mode==0)return uv;
    return gpu_albedo_coordinates(uv,world_pos,local_pos,
        authored_albedo_primary_mode-1,authored_albedo_primary_transform.xy,
        authored_albedo_primary_transform.zw);
}
vec3 gpu_authored_secondary_rgb(vec3 base,vec2 uv,vec3 world_pos,vec3 local_pos)
{
#ifdef JKGM_AUTHORED_ALBEDO_LAYER
    if(authored_albedo_secondary_mode!=0) {
        vec2 coords=gpu_albedo_coordinates(uv,world_pos,local_pos,
            authored_albedo_secondary_mode-1,authored_albedo_secondary_transform.xy,
            authored_albedo_secondary_transform.zw);
        return gpu_albedo_layer_blend(base,JKGM_MATERIAL_SAMPLE(authored_albedo_map,coords),
                                     authored_albedo_secondary_factor,authored_albedo_secondary_blend);
    }
#endif
    return base;
}

vec4 gpu_material_sample_albedo(
    sampler2D base_image,sampler2D next_image,vec2 uv,vec2 scroll,
    int base_source,int next_source,float transition_weight)
{
    vec4 base=base_source==1 ? JKGM_MATERIAL_SAMPLE(base_image,uv+scroll) :
              (base_source==2 ? vec4(1.0) : vec4(1.0,0.05,0.65,1.0));
    if(transition_weight>0.0) {
        vec4 next=next_source==1 ? JKGM_MATERIAL_SAMPLE(next_image,uv+scroll) : vec4(1.0);
        base=mix(base,next,clamp(transition_weight,0.0,1.0));
    }
    return base;
}
// Optional source-indexed fullbright mask shares normal albedo UVs.
// No extra fragment lookup for materials without a valid source mask.
float gpu_material_palette_fullbright(
    sampler2D mask_image,vec2 albedo_uv,int enabled)
{
    return enabled!=0 ? JKGM_MATERIAL_SAMPLE(mask_image,albedo_uv).r : 0.0;
}
// Emission is independent of albedo opacity: essential for light sources
// with albedo_factor 0 0 0 0, and for emissive-only glass/GUI materials.
vec3 gpu_material_emission(
    sampler2D image,vec2 uv,vec2 scroll,vec3 intensity,int has_image)
{
    vec3 result=intensity;
    if(has_image!=0)result*=JKGM_MATERIAL_SAMPLE(image,uv+scroll).rgb;
    return result;
}
// Ordinary normal/Fluid emission is additive even through zero-alpha base
// texels in the native transparency shader. Do not apply this exception to
// additive/multiply blending, which has its own alpha-dependent semantics.
// A whole-material emissive_only override retains its existing behavior.
int gpu_material_emission_coverage(
    int emissive_only,int blend_mode,vec3 emission)
{
    if(emissive_only!=0)return 1;
    if(blend_mode!=0 && blend_mode!=3)return 0;
    return any(notEqual(emission,vec3(0.0))) ? 1 : 0;
}
float gpu_material_dither_threshold()
{
    ivec2 p=ivec2(gl_FragCoord.xy)&ivec2(3);
    int lo=(((p.x^p.y)&1)<<1)|(p.y&1);
    int hi=((((p.x>>1)^(p.y>>1))&1)<<1)|((p.y>>1)&1);
    return (float(4*lo+hi)+0.5)/16.0;
}
// Both caches use the same partition: solid coverage and masked/dithered
// pixels fill G-buffer; only fractional alpha or forced translucency
// enters forward alpha. Post-exempt Camera Things render all coverage once.
// In the forward/HUD pass the final argument protects actual per-pixel
// emission; opaque/masked/dithered coverage remains independent of emission.
bool gpu_material_discard(
    float alpha,int policy,float cutoff,int emission_only,
    bool transparent,bool post_exempt)
{
    if(post_exempt) {
        if(policy==2 && alpha<cutoff)return true;
        if(policy==4 && alpha<=gpu_material_dither_threshold())return true;
        // The Camera HUD pass promotes solid/masked/dithered coverage
        // to opaque *before* its zero-alpha rejection. Preserve native
        // behavior, including zero-alpha solid HUD elements.
        if(policy==0 || policy==2 || policy==4)alpha=1.0;
        return alpha<=0.001 && emission_only==0;
    }
    if(!transparent) {
        if(policy==3)return true;
        if(policy==1 && alpha<0.999)return true;
        if(policy==2 && alpha<cutoff)return true;
        if(policy==4 && alpha<=gpu_material_dither_threshold())return true;
        return false;
    }
    if(policy==0 || policy==2 || policy==4)return true;
    if(alpha<=0.001 && emission_only==0)return true;
    if(policy==1 && alpha>=0.999)return true;
    return false;
}
