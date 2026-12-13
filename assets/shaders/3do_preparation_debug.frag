#version 330 core
uniform int mode;
uniform sampler2D albedo_map,depth_or_mask;
uniform vec4 owner_tag,uv_params,alpha_params;
uniform vec2 uv_scroll;
in vec2 uv;
layout(location=0) out vec4 out_color;
vec3 route_color(int route) {
    if(route==1)return vec3(1.0,0.0,0.0);
    if(route==2)return vec3(1.0,1.0,0.0);
    return vec3(0.0,1.0,0.0);
}
vec4 read_tag(ivec2 p,ivec2 dims) {
    if(any(lessThan(p,ivec2(0))) || any(greaterThanEqual(p,dims)))
        return vec4(0.0);
    return texelFetch(depth_or_mask,p,0);
}
void main() {
    ivec2 p=ivec2(gl_FragCoord.xy);
    ivec2 dims=textureSize(depth_or_mask,0);
    if(mode==2) {
        out_color=vec4(route_color(int(owner_tag.b)),1.0);
        return;
    }
    if(mode==1) {
        vec4 tag=read_tag(p,dims);
        if(tag.a<0.5)discard;
        bool edge=false;
        // Distinguish adjacent Things even when their preparation class is
        // identical. Joint/material boundaries of one Thing are not edges.
        for(int i=1;i<=2;++i) {
            edge=edge || any(notEqual(tag,read_tag(p+ivec2(i,0),dims))) ||
                         any(notEqual(tag,read_tag(p-ivec2(i,0),dims))) ||
                         any(notEqual(tag,read_tag(p+ivec2(0,i),dims))) ||
                         any(notEqual(tag,read_tag(p-ivec2(0,i),dims)));
        }
        if(!edge)discard;
        out_color=vec4(route_color(int(tag.b)),1.0);
        return;
    }
    if(any(lessThan(p,ivec2(0))) || any(greaterThanEqual(p,dims)))discard;
    int policy=int(alpha_params.w);
    float alpha=alpha_params.z;
    if(alpha_params.x>0.5 && policy!=0)
        alpha*=texture(albedo_map,uv*uv_params.xy+uv_params.zw+uv_scroll).a;
    if(policy==2 && alpha<alpha_params.y)discard;
    if(policy!=0 && policy!=2 && alpha<=0.05)discard;
    float depth=32.0/max(gl_FragCoord.w,0.00000001);
    float opaque=texelFetch(depth_or_mask,p,0).r;
    float tolerance=max(0.05,depth*0.0015);
    // Opaque fragments must agree with the original main-view depth.
    // Transparent/dithered surfaces may sit in front of opaque depth.
    bool opaque_fragment=policy==0 || policy==2 || (policy==1 && alpha>=0.999);
    if(opaque_fragment) {
        if(opaque>=65500.0 || abs(depth-opaque)>tolerance)discard;
    } else if(opaque<65500.0 && depth>opaque+tolerance)discard;
    out_color=owner_tag;
}
