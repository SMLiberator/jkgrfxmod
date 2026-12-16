// Only forward programs can use both indices of color attachment zero.
// The second output is a blend factor, not a second render target.
#ifdef JKGM_DUAL_MULTIPLY
layout(location=0,index=0) out vec4 out_color;
layout(location=0,index=1) out vec4 out_multiplier;

void multiply_fog(vec3 tint, float coverage, float fog_amount, vec3 fog_rgb)
{
    // ONE, SRC1_COLOR gives D*M + F*(1-M). Keep the intervening fog
    // F in the destination even when the multiplier M is black.
    vec3 m=mix(vec3(1.0),tint,coverage);
    out_color=vec4(fog_rgb*fog_amount*(vec3(1.0)-m),0.0);
    out_multiplier=vec4(m,0.0);
}
#else
layout(location=0) out vec4 out_color;
#endif
