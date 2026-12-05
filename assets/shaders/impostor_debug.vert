#version 330 core
uniform vec3 billboard_center,billboard_right,billboard_up;
uniform vec4 uv_bounds,projection;
uniform int use_instances;
uniform vec3 atlas_layers,view_weights;
uniform vec4 uv_map0,uv_map1,uv_map2,depth_shift01,depth_shift2;
layout(location=0) in vec4 instance_center;
layout(location=1) in vec4 instance_right;
layout(location=2) in vec4 instance_up;
layout(location=3) in vec4 instance_bounds;
layout(location=4) in vec4 instance_layers;
layout(location=5) in vec4 instance_weights;
layout(location=6) in vec4 instance_map0;
layout(location=7) in vec4 instance_map1;
layout(location=8) in vec4 instance_map2;
layout(location=9) in vec4 instance_depth_shift01;
layout(location=10) in vec4 instance_depth_shift2;
out vec2 atlas_uv;
flat out vec3 v_atlas_layers,v_view_weights;
flat out vec4 v_uv_map0,v_uv_map1,v_uv_map2,v_depth_shift01,v_depth_shift2;
void main() {
    const vec2 corners[6]=vec2[6](vec2(0,0),vec2(1,0),vec2(1,1),
                                 vec2(0,0),vec2(1,1),vec2(0,1));
    bool instanced=use_instances!=0;
    vec4 bounds=instanced?instance_bounds:uv_bounds;
    vec3 center=instanced?instance_center.xyz:billboard_center;
    vec3 right=instanced?instance_right.xyz:billboard_right;
    vec3 up=instanced?instance_up.xyz:billboard_up;
    v_atlas_layers=instanced?instance_layers.xyz:atlas_layers;
    v_view_weights=instanced?instance_weights.xyz:view_weights;
    v_uv_map0=instanced?instance_map0:uv_map0;
    v_uv_map1=instanced?instance_map1:uv_map1;
    v_uv_map2=instanced?instance_map2:uv_map2;
    v_depth_shift01=instanced?instance_depth_shift01:depth_shift01;
    v_depth_shift2=instanced?instance_depth_shift2:depth_shift2;
    atlas_uv=mix(bounds.xy,bounds.zw,corners[gl_VertexID]);
    vec2 q=atlas_uv-vec2(0.5);
    vec3 p=center+q.x*right+q.y*up;
    float h=max(projection.x,0.0001);
    float v=h/max(projection.y,0.0001);
    gl_Position=vec4(p.x/h,p.z/v,-projection.z,p.y);
}
