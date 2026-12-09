#version 330 core
uniform vec3 billboard_center,billboard_right,billboard_up;
uniform vec4 uv_bounds,projection;
uniform int use_instances;
uniform vec3 atlas_layers,view_weights;
uniform vec4 uv_map0,uv_map1,uv_map2,depth_shift01,depth_shift2;
uniform vec4 depth_ray0,depth_ray1,depth_ray2;
uniform vec4 normal_basis0,normal_basis1;
uniform vec3 normal_basis2,light_cmp;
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
layout(location=11) in vec4 instance_depth_ray0;
layout(location=12) in vec4 instance_depth_ray1;
layout(location=13) in vec4 instance_depth_ray2;
layout(location=14) in vec4 instance_normal0;
layout(location=15) in vec4 instance_normal1;
out vec2 atlas_uv;
noperspective out vec2 billboard_corner;
flat out vec3 v_atlas_layers,v_view_weights;
flat out vec4 v_uv_map0,v_uv_map1,v_uv_map2,v_depth_shift01,v_depth_shift2;
flat out vec3 v_depth_ray0,v_depth_ray1,v_depth_ray2;
flat out float v_depth_eye_ratio;
flat out vec4 v_normal0,v_normal1;
flat out vec3 v_normal2,v_light_cmp,v_sector_tint;
flat out float v_transition;
void main() {
    // Same winding and diagonal as the original triangle list.
    const vec2 corners[4]=vec2[4](vec2(1,0),vec2(1,1),vec2(0,0),vec2(0,1));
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
    vec4 ray0=instanced?instance_depth_ray0:depth_ray0;
    v_depth_ray0=ray0.xyz;
    v_depth_eye_ratio=ray0.w;
    v_depth_ray1=(instanced?instance_depth_ray1:depth_ray1).xyz;
    vec4 ray2=instanced?instance_depth_ray2:depth_ray2;
    v_depth_ray2=ray2.xyz;
    // The spare float carries exact RGB8 sector tint; convert the JK
    // palette-space scale to linear lighting once per billboard vertex.
    uint packed_tint=uint(ray2.w);
    vec3 t=vec3(float(packed_tint&255u),float((packed_tint>>8u)&255u),
                float((packed_tint>>16u)&255u))*(1.0/255.0);
    v_sector_tint=t;
    v_normal0=instanced?instance_normal0:normal_basis0;
    v_normal1=instanced?instance_normal1:normal_basis1;
    // Light mode is integral (0..3); its spare fractional bits carry the
    // transition without increasing the 16-attribute instance ABI.
    v_transition=clamp(fract(v_normal1.w)*4.0,0.0,1.0);
    v_normal1.w=floor(v_normal1.w+0.00001);
    v_normal2=instanced?vec3(instance_center.w,instance_right.w,instance_up.w):normal_basis2;
    v_light_cmp=instanced?vec3(instance_layers.w,instance_weights.w,instance_depth_ray1.w):light_cmp;
    billboard_corner=corners[gl_VertexID];
    atlas_uv=mix(bounds.xy,bounds.zw,billboard_corner);
    vec2 q=atlas_uv-vec2(0.5);
    vec3 p=center+q.x*right+q.y*up;
    float h=max(projection.x,0.0001);
    float v=h/max(projection.y,0.0001);
    gl_Position=vec4(p.x/h,p.z/v,-projection.z,p.y);
}
