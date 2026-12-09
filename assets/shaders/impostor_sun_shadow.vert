#version 330 core
uniform vec3 shadow_origin,shadow_right,shadow_up,shadow_forward;
uniform vec3 shadow_limits;
uniform vec4 caster_data[128]; // 32 instances x four vectors
out vec2 atlas_uv;
flat out float layer,alpha_levels;
void main() {
    // Same winding and diagonal as the original triangle list.
    const vec2 corners[4]=vec2[4](vec2(1,0),vec2(1,1),vec2(0,0),vec2(0,1));
    int i=gl_InstanceID*4;
    vec4 center=caster_data[i],r=caster_data[i+1],u=caster_data[i+2];
    vec4 rect=caster_data[i+3];
    atlas_uv=mix(rect.xy,rect.zw,corners[gl_VertexID]);
    vec2 q=atlas_uv-0.5;
    vec3 relative=center.xyz+r.xyz*q.x+u.xyz*q.y-shadow_origin;
    gl_Position=vec4(2.0*dot(relative,shadow_right)/shadow_limits.x-1.0,
                     2.0*dot(relative,shadow_up)/shadow_limits.y-1.0,
                     2.0*dot(relative,shadow_forward)/shadow_limits.z-1.0,1.0);
    layer=center.w;
    alpha_levels=r.w;
}
