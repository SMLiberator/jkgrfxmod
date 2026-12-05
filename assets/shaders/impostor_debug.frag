#version 330 core
#include "gbuffer_normal_packed.glsl"
uniform sampler2DArray atlas_texture;
uniform int atlas_layer;
in vec2 atlas_uv;
layout(location=0) out vec4 out_color;
layout(location=1) out vec4 out_emissive;
layout(location=2) out vec4 out_normal;
layout(location=3) out vec4 out_depth;
layout(location=4) out vec4 out_pigment;
void main() {
    vec4 texel=texture(atlas_texture,vec3(atlas_uv,float(atlas_layer)));
    const float bayer[16]=float[16](0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5);
    ivec2 p=ivec2(gl_FragCoord.xy);
    // Read the nearest original coverage code independently of filtering.
    // Binary silhouette edges stay hard masked; only fractional source
    // pixels use screen-door coverage.
    ivec2 size=textureSize(atlas_texture,0).xy;
    ivec2 at=clamp(ivec2(atlas_uv*vec2(size)),ivec2(0),size-1);
    float source_alpha=texelFetch(atlas_texture,ivec3(at,atlas_layer),0).a;
    bool fractional=source_alpha>0.0 && source_alpha<254.5/255.0;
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
