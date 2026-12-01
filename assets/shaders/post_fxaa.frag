#version 330 core
// FXAA-style quality edge search in display-referred luminance. The source
// stores linear post-tonemap RGB; interpolate in linear light and preserve A.
// No G-buffer reads, MSAA, history, or extra render target allocation.
uniform sampler2D scene_image;
uniform vec4 grain_params; // effective amount, pixel size, seed, reserved
in vec2 vp_texcoords;
layout(location=0) out vec4 out_color;

float luma(vec3 rgb)
{
    // Approximate perceptual luminance without a pow for each edge tap.
    return sqrt(dot(clamp(rgb,0.0,1.0),vec3(0.299,0.587,0.114)));
}
float tap(vec2 uv) { return luma(texture(scene_image,uv).rgb); }

vec3 fxaa(vec2 uv,vec2 px,vec3 center)
{
    float m=luma(center);
    float n=tap(uv+vec2(0,px.y)),s=tap(uv-vec2(0,px.y));
    float e=tap(uv+vec2(px.x,0)),w=tap(uv-vec2(px.x,0));
    float low=min(m,min(min(n,s),min(e,w)));
    float high=max(m,max(max(n,s),max(e,w)));
    float range=high-low;
    // Conservative quality thresholds: avoid blurring low contrast texture detail.
    if(range<max(0.0625,high*0.166)) return center;

    float ne=tap(uv+px),nw=tap(uv+vec2(-px.x,px.y));
    float se=tap(uv+vec2(px.x,-px.y)),sw=tap(uv-px);
    float horizontal=2.0*abs(n+s-2.0*m)+abs(ne+se-2.0*e)+abs(nw+sw-2.0*w);
    float vertical=2.0*abs(e+w-2.0*m)+abs(ne+nw-2.0*n)+abs(se+sw-2.0*s);
    bool h=horizontal>=vertical;
    float a=h?n:e,b=h?s:w;
    bool positive=abs(a-m)>=abs(b-m);
    float other=positive?a:b;
    float gradient=abs(other-m);
    float edge_luma=0.5*(m+other);
    vec2 normal=h?vec2(0,px.y):vec2(px.x,0);
    if(!positive) normal=-normal;
    vec2 tangent=h?vec2(px.x,0):vec2(0,px.y);
    vec2 start=uv+0.5*normal;
    float threshold=0.25*gradient;

    // Search both directions for the end of the same edge.
    float d0=1.0,d1=1.0;
    float v0=tap(start-d0*tangent)-edge_luma;
    float v1=tap(start+d1*tangent)-edge_luma;
    const float steps[6]=float[6](1.0,1.5,2.0,2.0,4.0,8.0);
    for(int i=0;i<6;++i) {
        bool more0=abs(v0)<threshold,more1=abs(v1)<threshold;
        if(!more0 && !more1) break;
        if(more0) { d0+=steps[i]; v0=tap(start-d0*tangent)-edge_luma; }
        if(more1) { d1+=steps[i]; v1=tap(start+d1*tangent)-edge_luma; }
    }
    bool first=d0<d1;
    float end_delta=first?v0:v1;
    float distance_to_end=min(d0,d1);
    bool good_end=abs(end_delta)>=threshold &&
                  ((end_delta<0.0)!=(m-edge_luma<0.0));
    float edge_offset=good_end?max(0.0,0.5-distance_to_end/(d0+d1)):0.0;

    // Restrained subpixel term helps thin geometry without broad texture blur.
    float average=(2.0*(n+s+e+w)+ne+nw+se+sw)/12.0;
    float sub=clamp(abs(average-m)/range,0.0,1.0);
    sub=sub*sub*(3.0-2.0*sub);
    sub=sub*sub*0.5;
    float offset=max(edge_offset,sub);
    return texture(scene_image,uv+offset*normal).rgb;
}

// Same PCG and gamma-2.0 grain response used by the regular presentation
// shader. Apply after AA so intentional noise does not trigger edge searches.
uint pcg_hash(uint v)
{
    uint state=v*747796405u+2891336453u;
    uint word=((state>>((state>>28u)+4u))^state)*277803737u;
    return (word>>22u)^word;
}
vec3 film_grain(vec3 color)
{
    if(grain_params.x<=0.0) return color;
    ivec2 cell=ivec2(floor(gl_FragCoord.xy/max(grain_params.y,1.0)));
    uint h=pcg_hash(uint(cell.x)+pcg_hash(uint(cell.y)+pcg_hash(uint(int(grain_params.z)))));
    float noise=float(h)*(1.0/4294967295.0)-0.5;
    vec3 g=sqrt(max(color,vec3(0.0)));
    float lum=clamp(dot(g,vec3(0.299,0.587,0.114)),0.0,1.0);
    float response=mix(0.6,1.0,4.0*lum*(1.0-lum));
    g=max(g+noise*grain_params.x*0.5*response,vec3(0.0));
    return g*g;
}
void main()
{
    ivec2 pixel=ivec2(gl_FragCoord.xy);
    vec4 center=texelFetch(scene_image,pixel,0);
    vec2 px=1.0/vec2(textureSize(scene_image,0));
    vec2 uv=(vec2(pixel)+0.5)*px;
    out_color=vec4(film_grain(fxaa(uv,px,center.rgb)),center.a);
}
