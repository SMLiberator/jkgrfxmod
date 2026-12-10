#version 330 core
uniform sampler2DArray atlas_texture;

// Coordinates in all reconstruction math stay in the original square
// capture. Only texture access is remapped to a packed page. The explicit
// crop test and half-texel clamp prevent bleeding from adjacent views.
layout(std140) uniform ImpostorAtlasLayout {
    ivec4 layout_header; // reference side, physical page side, packed flag
    ivec4 layout_crop[256];
    ivec4 layout_place[256]; // x, y, page, unused
};
ivec2 atlas_reference_size(){return ivec2(layout_header.x);}
vec4 atlas_sample(sampler2DArray source,vec3 uv,vec4 background){
    if(layout_header.z==0)return textureLod(source,uv,0.0);
    int layer=int(uv.z);
    ivec4 crop=layout_crop[layer],place=layout_place[layer];
    vec2 p=uv.xy*float(layout_header.x)-vec2(crop.xy);
    if(any(lessThan(p,vec2(0.0))) || any(greaterThanEqual(p,vec2(crop.zw))))return background;
    p=clamp(p,vec2(0.5),vec2(crop.zw)-0.5);
    return textureLod(source,vec3((p+vec2(place.xy))/float(layout_header.y),float(place.z)),0.0);
}
vec4 atlas_fetch(sampler2DArray source,ivec3 at,vec4 background){
    if(layout_header.z==0)return texelFetch(source,at,0);
    ivec4 crop=layout_crop[at.z],place=layout_place[at.z];
    ivec2 p=at.xy-crop.xy;
    if(any(lessThan(p,ivec2(0))) || any(greaterThanEqual(p,crop.zw)))return background;
    return texelFetch(source,ivec3(p+place.xy,place.z),0);
}

uniform float alpha_threshold;
in vec2 atlas_uv;
flat in float layer,alpha_levels;
void main() {
    float alpha=atlas_sample(atlas_texture,vec3(atlas_uv,layer),vec4(0.0)).a;
    if(alpha<=0.0)discard;
    ivec2 size=atlas_reference_size();
    ivec2 at=clamp(ivec2(atlas_uv*vec2(size)),ivec2(0),size-1);
    float code=atlas_fetch(atlas_texture,ivec3(at,int(layer)),vec4(0.0)).a;
    // Same reserved opaque/fractional encoding as the presentation atlas.
    if(code>0.0 && code<(alpha_levels-0.5)/alpha_levels) {
        const float bayer[16]=float[16](0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5);
        ivec2 p=ivec2(gl_FragCoord.xy);
        if((bayer[(p.y&3)*4+(p.x&3)]+0.5)/16.0>=alpha)discard;
    } else if(alpha<alpha_threshold)discard;
}
