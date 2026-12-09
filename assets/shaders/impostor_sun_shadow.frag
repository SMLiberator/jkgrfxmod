#version 330 core
uniform sampler2DArray atlas_texture;
uniform float alpha_threshold;
in vec2 atlas_uv;
flat in float layer,alpha_levels;
void main() {
    float alpha=texture(atlas_texture,vec3(atlas_uv,layer)).a;
    if(alpha<=0.0)discard;
    ivec2 size=textureSize(atlas_texture,0).xy;
    ivec2 at=clamp(ivec2(atlas_uv*vec2(size)),ivec2(0),size-1);
    float code=texelFetch(atlas_texture,ivec3(at,int(layer)),0).a;
    // Same reserved opaque/fractional encoding as the presentation atlas.
    if(code>0.0 && code<(alpha_levels-0.5)/alpha_levels) {
        const float bayer[16]=float[16](0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5);
        ivec2 p=ivec2(gl_FragCoord.xy);
        if((bayer[(p.y&3)*4+(p.x&3)]+0.5)/16.0>=alpha)discard;
    } else if(alpha<alpha_threshold)discard;
}
