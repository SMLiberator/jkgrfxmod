#version 330 core
#include "gbuffer_normal_packed.glsl"
in vec3 view_position;
flat in float transition;
layout(location=0) out vec4 out_color;
layout(location=1) out vec4 out_emissive;
layout(location=2) out vec4 out_normal;
layout(location=3) out vec4 out_depth;
layout(location=4) out vec4 out_pigment;
void main() {
    if(transition<1.0) {
        ivec2 p=ivec2(gl_FragCoord.xy)&ivec2(3);
        int lo=(((p.x^p.y)&1)<<1)|(p.y&1);
        int hi=((((p.x>>1)^(p.y>>1))&1)<<1)|((p.y>>1)&1);
        if(transition<1.0-(float(4*lo+hi)+0.5)/16.0)discard;
    }
    vec3 n=normalize(cross(dFdx(view_position),dFdy(view_position)));
    vec3 pigment=vec3(0.32,0.52,0.62);
    float light=0.40+0.60*abs(dot(n,normalize(vec3(0.3,0.7,0.6))));
    out_color=vec4(pigment*light,1.0);
    out_emissive=vec4(0.0,0.0,0.0,light);
    out_normal=gbuffer_pack_normal(n,1.0,light);
    out_depth=vec4(32.0/max(gl_FragCoord.w,0.00000001),pigment);
    out_pigment=vec4(pigment,1.0);
}
