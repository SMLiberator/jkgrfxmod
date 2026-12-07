#version 330 core
uniform sampler2D source_color,source_depth,source_surface,source_emission,source_binary;
uniform float alpha_levels;
layout(location=0) out vec4 out_color;
layout(location=1) out float out_depth;
layout(location=2) out vec4 out_surface;
layout(location=3) out vec3 out_emission;
void main() {
    ivec2 p=ivec2(gl_FragCoord.xy);
    vec4 color=texelFetch(source_color,p,0);
    // Only an actual binary fragment may own the reserved maximum code.
    // The marker stores its depth (<1), or 1 for an empty binary pass.
    bool binary=texelFetch(source_binary,p,0).r<1.0;
    float alpha=clamp(color.a,0.0,1.0);
    float q=binary?1.0:min(floor(alpha*alpha_levels+0.5),alpha_levels-1.0)/alpha_levels;
    if(q<=0.0 || alpha<=0.0) {
        out_color=vec4(0.0);
        out_depth=1.0;
        out_surface=vec4(0.0);
        out_emission=vec3(0.0);
        return;
    }
    float scale=q/alpha;
    out_color=vec4(color.rgb*scale,q);
    out_depth=texelFetch(source_depth,p,0).r;
    out_surface=texelFetch(source_surface,p,0);
    out_emission=texelFetch(source_emission,p,0).rgb*scale;
}
