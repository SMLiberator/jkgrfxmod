#version 330 core
// Lightweight planar capture. World lighting uses the SAME per-vertex
// JK gamma/CMP/sector color math as world_cache.vert, before interpolation.
layout(location=0) in vec3 local_position;
layout(location=1) in vec2 local_uv;
layout(location=2) in vec4 model_face_normal_mode; // packed 2-bit mode lives in W
layout(location=3) in vec3 native_light;
layout(location=4) in vec3 native_light_state; // world light state / model normal
layout(location=5) in vec3 native_sector_tint; // world tint / model face anchor
layout(location=6) in vec2 native_uv_offset; // world UV offset / model face extra
layout(location=7) in vec3 native_cmp_or_mode; // world CMP / model light mode
layout(location=8) in vec3 native_vertex_rgb; // 3DO only
uniform vec4 view_right,view_forward,view_up,view_origin;
uniform vec4 projection;
uniform int is_model;
uniform int capture_sky_mode; // world aperture at far depth
uniform int capture_unlit; // CameraToMatEx: skip native/JK baked lighting
uniform int packed_vertex_format;
uniform int world_surface_descriptor_mode;
uniform samplerBuffer world_surface_descriptors;
uniform samplerBuffer world_sector_descriptors;
uniform vec4 clip_plane_view;
uniform vec4 jk_color_filter,jk_color_tint,jk_color_add_fade;
uniform float jk_light_limit;
uniform float model_ambient,model_effective_light_mode;
uniform vec3 model_cmp_tint,model_sector_tint;
uniform vec3 radial_clip;
// 24 instances * six vec4s, below the GL 3.3 minimum vertex uniform limit.
// First four vectors contain the original affine columns; the first two W
// components carry ambient and effective light mode. Last two carry tints.
uniform int capture_instance_count;
uniform vec4 capture_instance_data[144];
#ifdef JKGM_INSTANCE_SSBO
layout(std430,binding=1) readonly buffer CaptureInstanceStorage {
    vec4 capture_instance_texels[];
};
uniform int capture_instance_offset; // negative selects the original uniform array
#endif
vec4 capture_instance_fetch(int i) {
#ifdef JKGM_INSTANCE_SSBO
    if(capture_instance_offset>=0)
        return capture_instance_texels[capture_instance_offset+i];
#ifdef JKGM_OPAQUE_GROUP_MDI
    if(capture_instance_offset==-2)return capture_instance_texels[i];
#endif
#endif
    return capture_instance_data[i];
}
out vec2 pixel_uv;
out vec3 baked_light;
out float clip_side;
out vec3 capture_view_position;
out vec3 capture_local_normal;
out float capture_static_light;
out float capture_extra_light;
out vec3 capture_vertex_rgb;
flat out float capture_authored_mode;
flat out vec3 capture_radial_clip;
vec3 jk_capture_color(vec3 raw,vec3 cmp,vec3 sector_tint) {
    vec3 initial=raw*cmp;
    vec3 capped=jk_light_limit<=1.0
        ?clamp(initial,vec3(0.0),vec3(1.0)):max(initial,vec3(0.0));
    vec3 v=pow(capped,vec3(1.0/1.8));
    if(any(greaterThan(jk_color_filter.xyz,vec3(0.5))))
        v*=step(vec3(0.5),jk_color_filter.xyz);
    vec3 t=clamp(jk_color_tint.xyz+sector_tint,vec3(-4.0),vec3(4.0));
    vec3 scale=vec3(1.0)+t-0.5*(t.yzx+t.zxy);
    v=jk_light_limit<=1.0
        ?clamp(v*scale,vec3(0.0),vec3(1.0)):max(v*scale,vec3(0.0));
    v=jk_light_limit<=1.0
        ?clamp(v+jk_color_add_fade.xyz,vec3(0.0),vec3(1.0))
        :max(v+jk_color_add_fade.xyz,vec3(0.0));
    v*=jk_color_add_fade.w;
    v=jk_light_limit<=1.0
        ?clamp(v,vec3(0.0),vec3(1.0)):max(v,vec3(0.0));
    return pow(v,vec3(1.8));
}
void main() {
    vec4 basis_r=view_right,basis_f=view_forward,basis_u=view_up,basis_o=view_origin;
    float ambient=model_ambient,effective_mode=model_effective_light_mode;
    vec3 cmp=model_cmp_tint,sector_tint=model_sector_tint;
    capture_radial_clip=radial_clip;
    if(is_model!=0 && capture_instance_count>0) {
        int i=6*gl_InstanceID;
#if defined(JKGM_INSTANCE_SSBO) && defined(JKGM_OPAQUE_GROUP_MDI)
        if(capture_instance_offset==-2) {
            vec4 ids=capture_instance_texels[gl_BaseInstance+gl_InstanceID/4];
            i=6*int(ids[gl_InstanceID%4]);
        }
#endif
        basis_r=capture_instance_fetch(i);
        basis_f=capture_instance_fetch(i+1);
        basis_u=capture_instance_fetch(i+2);
        basis_o=capture_instance_fetch(i+3);
        ambient=basis_r.w;
        effective_mode=basis_f.w;
        vec4 cmp_data=capture_instance_fetch(i+4);
        cmp=cmp_data.xyz;
        sector_tint=capture_instance_fetch(i+5).xyz;
        // Three previously unused W components, identical for uniform and SSBO instances.
        capture_radial_clip=vec3(basis_u.w,basis_o.w,cmp_data.w);
    }
    vec3 p=local_position.x*basis_r.xyz+
           local_position.y*basis_f.xyz+
           local_position.z*basis_u.xyz+basis_o.xyz;
    float half_h=max(projection.x,0.0001);
    float half_v=half_h/max(projection.y,0.0001);
    // W=1 selects orthographic projection. W=0 retains planar perspective.
    if(projection.w>0.5)
        gl_Position=vec4(p.x/half_h,p.z/half_v,
                         2.0*p.y*projection.z-1.0,1.0);
    else gl_Position=vec4(p.x/half_h,p.z/half_v,
        capture_sky_mode!=0 && is_model==0
            ?p.y*(1.0-0.000002):-projection.z,p.y);
    capture_view_position=p;
    capture_local_normal=vec3(0,0,1);
    capture_static_light=0.0;
    capture_extra_light=0.0;
    capture_vertex_rgb=vec3(1.0);
    capture_authored_mode=0.0;
    if(is_model!=0 && capture_unlit!=0) {
        vec3 n=native_light_state;
        if(packed_vertex_format!=0) {
            vec3 c=round(n*1023.0)-512.0;
            n=max(c,vec3(0.0))/511.0+min(c,vec3(0.0))/512.0;
        }
        capture_local_normal=n;
        capture_authored_mode=packed_vertex_format!=0?round(model_face_normal_mode.w*3.0):native_cmp_or_mode.x;
        if(capture_authored_mode>3.5)capture_authored_mode=1.0;
        capture_static_light=clamp((capture_authored_mode>=2.5?native_light.x:0.0)+native_uv_offset.x,0.0,2.0);
        // Store the ExtraLight-only floor separately for live mode caps.
        capture_extra_light=clamp(native_uv_offset.x,0.0,2.0);
        capture_vertex_rgb=max(native_vertex_rgb,vec3(0.0));
    }
    vec4 world_d0=vec4(0.0),world_d1=vec4(0.0),world_d2=vec4(0.0);
    if(is_model==0 && world_surface_descriptor_mode!=0) {
        // World cache attribute 8 is the face ID; model attribute 8 is RGB.
        int world_id=int(native_vertex_rgb.x+0.5);
        if(world_surface_descriptor_mode==2) {
            world_d0=texelFetch(world_surface_descriptors,2*world_id);
            world_d1=texelFetch(world_surface_descriptors,2*world_id+1);
            int sector_id=int(world_d1.y+0.5);
            vec4 sector_tint=texelFetch(world_sector_descriptors,2*sector_id);
            vec4 sector_cmp=texelFetch(world_sector_descriptors,2*sector_id+1);
            world_d2=sector_cmp;
            float scroll_y=world_d1.x;
            world_d1.xyz=sector_tint.xyz;
            world_d1.w=scroll_y;
        } else {
            world_d0=texelFetch(world_surface_descriptors,3*world_id);
            world_d1=texelFetch(world_surface_descriptors,3*world_id+1);
            world_d2=texelFetch(world_surface_descriptors,3*world_id+2);
        }
    }
    pixel_uv=local_uv+(is_model!=0 ? vec2(0.0):
        world_surface_descriptor_mode!=0
            ?vec2(world_d0.w,world_d1.w):native_uv_offset);
    if(capture_unlit!=0) {
        // Preserve material albedo/tint while ignoring world, vertex,
        // colormap and sector lighting (including ambient attenuation).
        baked_light=vec3(1.0);
    } else if(is_model==0) {
        baked_light=jk_capture_color(native_light,
            world_surface_descriptor_mode!=0?world_d2.xyz:native_cmp_or_mode,
            world_surface_descriptor_mode!=0?world_d1.xyz:native_sector_tint);
    } else {
        // Model attributes 3,6,7,8 match gpu_3do_preview.vert. Preserve
        // its authored light-mode/ambient floor, without expensive point lights.
        float authored_mode=packed_vertex_format!=0
            ?round(model_face_normal_mode.w*3.0):native_cmp_or_mode.x;
        float mode=min(authored_mode,effective_mode);
        if(mode>3.5)mode=1.0;
        float raw=clamp((mode>=2.5 ? native_light.x:0.0)+
                        native_uv_offset.x,
                        0.0,jk_light_limit);
        float bright=mode<0.5 ? 1.0:max(raw,ambient);
        if(jk_light_limit<=1.0)bright=min(bright,1.0);
        baked_light=jk_capture_color(
            vec3(pow(max(bright,0.0),1.8))*native_vertex_rgb,
            cmp,sector_tint);
    }
    clip_side=dot(clip_plane_view,vec4(p,1.0));
}
