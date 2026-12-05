#version 330 core
uniform vec3 billboard_center,billboard_right,billboard_up;
uniform vec4 uv_bounds,projection;
out vec2 atlas_uv;
void main() {
    const vec2 corners[6]=vec2[6](vec2(0,0),vec2(1,0),vec2(1,1),
                                 vec2(0,0),vec2(1,1),vec2(0,1));
    atlas_uv=mix(uv_bounds.xy,uv_bounds.zw,corners[gl_VertexID]);
    vec2 q=atlas_uv-vec2(0.5);
    vec3 p=billboard_center+q.x*billboard_right+q.y*billboard_up;
    float h=max(projection.x,0.0001);
    float v=h/max(projection.y,0.0001);
    gl_Position=vec4(p.x/h,p.z/v,-projection.z,p.y);
}
