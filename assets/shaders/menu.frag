#version 330 core

uniform sampler2D tex;
// Only the fullscreen menu presentation program sets a non-neutral exponent.
// The ordinary menu/HUD compositing program keeps the identity default.
uniform float display_gamma_exponent=1.0;
vec3 to_srgb(vec3 x) {
    x=clamp(x,0.0,1.0);
    return mix(x*12.92,1.055*pow(x,vec3(1.0/2.4))-0.055,
               step(vec3(0.0031308),x));
}

in vec2 vp_texcoords;

layout(location = 0) out vec4 out_color;

void main()
{
    out_color = texture(tex, vp_texcoords);
    if(display_gamma_exponent!=1.0)
        out_color.rgb=pow(to_srgb(out_color.rgb),vec3(display_gamma_exponent));
}
