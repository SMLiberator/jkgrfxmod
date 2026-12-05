#version 330 core
#include "gbuffer_normal_packed.glsl"
uniform sampler2DArray atlas_texture;
uniform vec3 atlas_layers,view_weights;
uniform vec4 uv_map0,uv_map1,uv_map2;
in vec2 atlas_uv;
layout(location=0) out vec4 out_color;
layout(location=1) out vec4 out_emissive;
layout(location=2) out vec4 out_normal;
layout(location=3) out vec4 out_depth;
layout(location=4) out vec4 out_pigment;
// Sample each source in its own projected coordinate frame, preserving
// premultiplied pigment and binary/fractional alpha classification.
vec4 view_sample(vec4 mapping,int layer,out float fractional) {
    vec2 q=atlas_uv-vec2(0.5);
    vec2 uv=vec2(dot(mapping.xy,q),dot(mapping.zw,q))+vec2(0.5);
    fractional=0.0;
    if(any(lessThan(uv,vec2(0.0))) || any(greaterThan(uv,vec2(1.0))))
        return vec4(0.0);
    vec4 texel=texture(atlas_texture,vec3(uv,float(layer)));
    ivec2 size=textureSize(atlas_texture,0).xy;
    ivec2 at=clamp(ivec2(uv*vec2(size)),ivec2(0),size-1);
    float alpha_code=texelFetch(atlas_texture,ivec3(at,layer),0).a;
    fractional=alpha_code>0.0 && alpha_code<254.5/255.0?texel.a:0.0;
    return texel;
}
void main() {
    float cls;
    vec4 texel=view_sample(uv_map0,int(atlas_layers.x),cls)*view_weights.x;
    float fractional_coverage=cls*view_weights.x;
    if(view_weights.y>0.0) {
        texel+=view_sample(uv_map1,int(atlas_layers.y),cls)*view_weights.y;
        fractional_coverage+=cls*view_weights.y;
    }
    if(view_weights.z>0.0) {
        texel+=view_sample(uv_map2,int(atlas_layers.z),cls)*view_weights.z;
        fractional_coverage+=cls*view_weights.z;
    }
    const float bayer[16]=float[16](0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5);
    ivec2 p=ivec2(gl_FragCoord.xy);
    bool fractional=fractional_coverage>0.5*texel.a;
    float threshold=fractional?(bayer[(p.y&3)*4+(p.x&3)]+0.5)/16.0:0.5;
    if(texel.a<threshold)discard;
    // Premultiplied atlas coverage avoids dark filtering fringes.
    vec3 pigment=texel.rgb/max(texel.a,0.00001);
    out_color=vec4(pigment,1.0);
    out_emissive=vec4(0.0,0.0,0.0,1.0);
    out_normal=gbuffer_pack_normal(vec3(0.0),1.0);
    out_depth=vec4(32.0/max(gl_FragCoord.w,0.00000001),pigment);
    out_pigment=vec4(pigment,1.0);
}
