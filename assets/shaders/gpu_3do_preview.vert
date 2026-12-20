#version 330 core
// View-space transform is composed on CPU exactly once per 3DO instance,
// matching JK rdMatrix_Multiply34(camera.orient, meshPlacement).
// Local mesh data remains permanently GPU resident; only 12 floats change.
layout(location=0) in vec3 local_position;
layout(location=1) in vec2 local_uv;
layout(location=2) in vec4 local_face_normal_mode; // float XYZ or UNORM10 XYZ + 2-bit mode
layout(location=3) in float local_static_light;
layout(location=4) in vec3 local_light_normal_input;
layout(location=5) in vec3 local_face_anchor;
layout(location=6) in float local_extra_light;
layout(location=7) in float local_light_mode;
layout(location=8) in vec3 local_vertex_rgb;
#ifdef JKGM_ARTICULATED_JOINTS
layout(location=9) in uint local_joint;
layout(std430,binding=12) readonly buffer ArticulatedJointStorage {
    vec4 articulated_joint_rows[];
};
uniform int articulated_pose_base; // zero = ordinary transform
#endif
uniform int packed_vertex_format;
uniform float ambient_light;
uniform float jk_light_limit; // authored cap; 1 restores vanilla saturation
uniform float effective_light_mode; // captured per Thing
#if defined(JKGM_HUD_ONLY) || defined(JKGM_EMISSION_ONLY)
// Both specializations consume no interpolated JK lighting.
const int camera_hud_thing=1;
#else
uniform int camera_hud_thing; // SithThing type=camera: unlit textured 3DO
#endif
uniform int rigid_normal_transform;
// Native JK applies these to RGB8 *vertex colors* before texturing.
uniform vec3 colormap_tint; // nonidentity CMP header RGB multiplier
uniform vec4 jk_color_filter; // XYZ selected channel mask, W active
uniform vec4 jk_color_tint;
uniform vec3 thing_sector_tint_delta; // own SithSector - camera SithSector
uniform vec4 jk_color_add_fade; // RGB additive/255, A fade
uniform float attenuation_min;
uniform int num_lights;
#if defined(JKGM_DIFFUSE_ONLY) || defined(JKGM_SINGLE_SECTOR_GGX)
const int pixel_dynamic_lighting=0;
#else
uniform int pixel_dynamic_lighting; // fragment handles JK diffuse when enabled
#endif
uniform int nonrigid_light_transform; // use transformed distances for scaled R/L/U
// A shared packet list uses native-view positions and a per-joint mask.
// Ordinary mesh-local lighting never consults the mask.
uniform int view_space_lights,light_mask_low,light_mask_high;
bool packet_light_enabled(int i) {
    return view_space_lights==0 ||
        ((uint(i<32?light_mask_low:light_mask_high) &
          (1u<<uint(i&31)))!=0u);
}
uniform vec4 light_position_radius[64]; // local XYZ and JK light radius
uniform float light_intensity[64];

// Native D3D applies the RGB multiplier to each *vertex* after gamma
// conversion, then rasterization interpolates the combined RGB. Multiplying
// separately interpolated light and tint per pixel gives incorrect gradients.
out vec3 jk_lit_rgb;
out vec3 local_fragment_position;
out vec3 local_fragment_normal;
// Raw JK vertex attributes for opt-in smooth per-fragment light response.
// Separate from jk_lit_rgb so native Gouraud remains the default/fallback.
out vec3 pixel_light_face_anchor;
out vec3 pixel_light_face_normal;
out vec3 pixel_light_vertex_rgb;
out vec3 pixel_light_state; // static light, face extra light, mode
uniform vec4 view_right, view_forward, view_up, view_origin;
// Visible SPRs: GL 3.3 gl_InstanceID selects one cached quad transform
// from a packed uniform array. Ordinary models continue to use view_*.
uniform int sprite_instance_count;
#ifdef JKGM_INSTANCE_SSBO
layout(std430,binding=0) readonly buffer ModelInstanceStorage {
    vec4 model_instance_texels[];
};
vec4 model_instance_fetch(int i) { return model_instance_texels[i]; }
#else
uniform samplerBuffer gpu_3do_instance_data;
vec4 model_instance_fetch(int i) { return texelFetch(gpu_3do_instance_data,i); }
#endif
uniform int buffered_instance_offset; // negative disables indexed buffer path
uniform vec4 sprite_instance_matrix[128]; // 32 instances * (right, forward, up, origin)
uniform vec4 projection; // tan(half horizontal FOV), aspect, inverse far
uniform float sprite_depth_bias; // authored Y, affects clip-space Z only
uniform vec4 sprite_flare_center; // W selects center-only depth visibility
uniform int procedural_sprite;
uniform vec4 procedural_sprite_uv; // native pixel left,right,top,bottom
uniform vec2 procedural_sprite_light; // face extra light, effective light mode
out vec2 pixel_uv;
out vec3 view_normal;
// Both the uniform and buffered instance paths select their own affine
// basis above. Flat columns are constant within each primitive; position
// is perspective-correct interpolated, including for mirrored/scaled nodes.
flat out vec3 fragment_basis_right;
flat out vec3 fragment_basis_forward;
flat out vec3 fragment_basis_up;
out vec3 fragment_native_view_position;
// Decals reuse the existing light-anchor (xyz) and extra-light (w)
// attributes as normalized projector coordinates and smooth angular alpha.
uniform int decal_receiver_lighting;
out vec4 decal_coverage;
// Four-way sector crossing is opt-in and only active on models actually
// overlapping multiple native Adjoin-linked sectors. The ordinary
// single-sector path stays bit-for-bit unchanged.
#if defined(JKGM_DIFFUSE_ONLY) || defined(JKGM_SINGLE_SECTOR_GGX)
const int sector_crossing_count=0;
#else
uniform int sector_crossing_count;
#endif
uniform int sector_crossing_per_vertex; // 0 fragment, 1 vertex, 2 portal distance
uniform samplerBuffer sector_crossing_planes;
uniform vec3 sector_crossing_camera_origin;
uniform vec3 camera_right_axis,camera_forward_axis,camera_up_axis;
uniform vec4 sector_crossing_info[4]; // x: ambient; y,z: planes; w: inner-box shortcut
uniform vec4 sector_crossing_bounds_min[4];
uniform vec4 sector_crossing_bounds_max[4];
uniform vec4 sector_crossing_inner_min[4];
uniform vec4 sector_crossing_inner_max[4];
uniform vec4 sector_crossing_cmp[4];  // xyz: CMP RGB multiplier
uniform vec4 sector_crossing_tint[4]; // xyz: sector-only color tint delta
out vec3 sector_crossing_lit[4];
out float sector_portal_distance;
// The fragment program uses the linearly interpolated CMP/tint for colored
// pixel point lights, matching the per-vertex selected baked color.
out vec3 sector_vertex_cmp;
out vec3 sector_vertex_tint;

// Identical owner-first bounds/plane semantics to the previous fragment
// classifier. Running this at each transformed vertex avoids a potentially
// expensive 96-plane loop at every covered pixel.
// Restore native RGB saturation when baked overbright is disabled.
// The HDR path retains the existing untethered post-tint/dynamic color.
vec3 jk_light_color_cap(vec3 value)
{
    return jk_light_limit<=1.0
        ? clamp(value,vec3(0.0),vec3(1.0)) : max(value,vec3(0.0));
}

int select_sector_crossing_vertex(vec3 view_position)
{
    vec3 world=sector_crossing_camera_origin+
        camera_right_axis*view_position.x+
        camera_forward_axis*view_position.y+
        camera_up_axis*view_position.z;
    for(int i=0;i<4;++i) {
        if(i>=sector_crossing_count)break;
        vec3 lo=sector_crossing_bounds_min[i].xyz;
        vec3 hi=sector_crossing_bounds_max[i].xyz;
        if(any(lessThan(world,lo-vec3(0.0001))) ||
           any(greaterThan(world,hi+vec3(0.0001))))continue;
        if(sector_crossing_info[i].w>0.5 &&
           all(greaterThan(world,sector_crossing_inner_min[i].xyz)) &&
           all(lessThan(world,sector_crossing_inner_max[i].xyz)))
            return i;
        int begin_plane=int(sector_crossing_info[i].y+0.5);
        int count=int(sector_crossing_info[i].z+0.5);
        if(count<1 || count>96)continue;
        bool inside=true;
        for(int j=0;j<96;++j) {
            if(j>=count)break;
            vec4 plane=texelFetch(sector_crossing_planes,begin_plane+j);
            if(dot(plane.xyz,world)+plane.w < -0.0001) {
                inside=false;break;
            }
        }
        if(inside)return i;
    }
    return 0; // preserve native owning Thing sector if no candidate matches
}
// Decode zero-preserving centered UNORM10. Unlike linear -1..1 decoding,
// code 512 maps exactly to zero. This preserves zero-length and non-unit
// native normals without creating spurious normalized directions.
vec3 decode_packed_normal(vec3 input_codes) {
    vec3 centered=round(input_codes*1023.0)-512.0;
    return max(centered,vec3(0.0))*(1.0/511.0)+
           min(centered,vec3(0.0))*(1.0/512.0);
}

void main() {
    // GPU-decode packed unsigned 10:10:10:2 normalized attributes.
    // Legacy attributes retain their native floats with w=1.
    vec3 local_normal=packed_vertex_format!=0
        ?decode_packed_normal(local_face_normal_mode.xyz):local_face_normal_mode.xyz;
    vec3 local_light_normal=packed_vertex_format!=0
        ?decode_packed_normal(local_light_normal_input):local_light_normal_input;
    float decoded_light_mode=packed_vertex_format!=0
        ?round(local_face_normal_mode.w*3.0):local_light_mode;
    vec4 model_right=view_right;
    vec4 model_forward=view_forward;
    vec4 model_up=view_up;
    vec4 model_origin=view_origin;
    #ifdef JKGM_ARTICULATED_JOINTS
    int pose_base=articulated_pose_base;
    vec4 root_right=view_right,root_forward=view_forward,root_up=view_up,root_origin=view_origin;
#ifdef JKGM_OPAQUE_GROUP_MDI
    if(pose_base==-1)pose_base=int(gl_BaseInstance);
    else if(pose_base==-2147483647) {
        // BaseInstance points at a transient root record in the reserved
        // tail of the persistent joint buffer, not at the joint palette.
        int root_base=int(gl_BaseInstance)*3;
        vec4 a=articulated_joint_rows[root_base];
        vec4 b=articulated_joint_rows[root_base+1];
        vec4 c=articulated_joint_rows[root_base+2];
        root_right=vec4(a.x,b.x,c.x,0.0);
        root_forward=vec4(a.y,b.y,c.y,0.0);
        root_up=vec4(a.z,b.z,c.z,0.0);
        root_origin=vec4(a.w,b.w,c.w,1.0);
        pose_base=-int(articulated_joint_rows[root_base+3].x)-2;
    }
#endif
    bool local_palette=pose_base<=-2;
    if(pose_base>0 || local_palette) {
        int slot=local_palette?-pose_base-2:pose_base-1;
        int base=(slot+int(local_joint))*3;
        vec4 r0=articulated_joint_rows[base];
        vec4 r1=articulated_joint_rows[base+1];
        vec4 r2=articulated_joint_rows[base+2];
        model_right=vec4(r0.x,r1.x,r2.x,0.0);
        model_forward=vec4(r0.y,r1.y,r2.y,0.0);
        model_up=vec4(r0.z,r1.z,r2.z,0.0);
        model_origin=vec4(r0.w,r1.w,r2.w,1.0);
        if(local_palette) {
            mat3 root=mat3(root_right.xyz,root_forward.xyz,root_up.xyz);
            model_right=vec4(root*model_right.xyz,0.0);
            model_forward=vec4(root*model_forward.xyz,0.0);
            model_up=vec4(root*model_up.xyz,0.0);
            model_origin=vec4(root*model_origin.xyz+root_origin.xyz,1.0);
        }
    } else
    #endif
    if(buffered_instance_offset>=0) {
        int membership_offset=buffered_instance_offset;
#ifdef JKGM_OPAQUE_GROUP_MDI
        // Base instance is expressed in vec4 texels, not instance IDs.
        // Non-indirect and ordinary instanced draws have baseInstance zero.
        membership_offset+=gl_BaseInstance;
#endif
        vec4 ids=model_instance_fetch(membership_offset+gl_InstanceID/4);
        int base=int(ids[gl_InstanceID%4])*3;
        vec4 r0=model_instance_fetch(base);
        vec4 r1=model_instance_fetch(base+1);
        vec4 r2=model_instance_fetch(base+2);
        model_right=vec4(r0.x,r1.x,r2.x,0.0);
        model_forward=vec4(r0.y,r1.y,r2.y,0.0);
        model_up=vec4(r0.z,r1.z,r2.z,0.0);
        model_origin=vec4(r0.w,r1.w,r2.w,1.0);
    } else if(sprite_instance_count>0 && procedural_sprite!=2) {
        int base=gl_InstanceID*4;
        model_right=sprite_instance_matrix[base];
        model_forward=sprite_instance_matrix[base+1];
        model_up=sprite_instance_matrix[base+2];
        model_origin=sprite_instance_matrix[base+3];
    }
    vec3 sprite_vertex_position=local_position;
    vec2 sprite_vertex_uv=local_uv;
    vec3 sprite_vertex_anchor=local_face_anchor;
    vec3 sprite_vertex_rgb=local_vertex_rgb;
    float sprite_vertex_extra=local_extra_light;
    float sprite_vertex_static=local_static_light;
    if(procedural_sprite!=0) {
        int corner=gl_VertexID & 3;
        bool right=(corner==1 || corner==2);
        bool top=corner>=2;
        sprite_vertex_position=vec3(right?1.0:-1.0,0.0,top?1.0:-1.0);
        sprite_vertex_uv=vec2(
            right?procedural_sprite_uv.y:procedural_sprite_uv.x,
            top?procedural_sprite_uv.z:procedural_sprite_uv.w);
        sprite_vertex_anchor=vec3(0.0);
        sprite_vertex_rgb=vec3(1.0);
        sprite_vertex_extra=procedural_sprite_light.x;
        sprite_vertex_static=0.0;
        local_normal=vec3(0.0,-1.0,0.0);
        if(procedural_sprite==2) {
            // Unlike ordinary SPR instancing, these are cloud-local quad
            // records; retain the original cloud model/view transform.
            int base=gl_InstanceID*4;
            vec3 half_right=sprite_instance_matrix[base].xyz;
            vec3 half_up=sprite_instance_matrix[base+2].xyz;
            sprite_vertex_position=sprite_instance_matrix[base+3].xyz+
                half_right*sprite_vertex_position.x+half_up*sprite_vertex_position.z;
            sprite_vertex_anchor=sprite_instance_matrix[base+1].xyz;
            local_normal=normalize(cross(half_right,half_up));
        }
        local_light_normal=local_normal;
        decoded_light_mode=procedural_sprite_light.y;
    }
    decal_coverage=decal_receiver_lighting!=0
        ? vec4(sprite_vertex_anchor,sprite_vertex_extra)
        : vec4(0.5,0.5,0.5,1.0);
    // Preserve rdMatrix_TransformPoint34's additive operand order.
    float x = (model_forward.x*sprite_vertex_position.y+
               model_up.x*sprite_vertex_position.z+
               model_right.x*sprite_vertex_position.x)+model_origin.x;
    float y = (model_forward.y*sprite_vertex_position.y+
               model_up.y*sprite_vertex_position.z+
               model_right.y*sprite_vertex_position.x)+model_origin.y;
    float z = (model_up.z*sprite_vertex_position.z+
               model_forward.z*sprite_vertex_position.y+
               model_right.z*sprite_vertex_position.x)+model_origin.z;
    // Constant across each instance: reuse the cofactors already needed
    // by the G-buffer and vertex lighting. No extra varying bandwidth.
    vec3 r=model_right.xyz,f=model_forward.xyz,u=model_up.xyz;
    vec3 cr=vec3(0.0),cf=vec3(0.0),cu=vec3(0.0);
    float det=1.0;
    mat3 normal_transform=mat3(r,f,u);
    if(rigid_normal_transform==0 || nonrigid_light_transform!=0) {
        cr=cross(f,u);cf=cross(u,r);cu=cross(r,f);
        det=dot(r,cr);
        if(abs(det)>1e-8)
            normal_transform=mat3(sign(det)*cr,sign(det)*cf,sign(det)*cu);
    }
    // Nonrigid point-light distances still require raw affine columns.
    // That uncommon path reconstructs its normal transform in fragments.
    fragment_basis_right=nonrigid_light_transform!=0?r:normal_transform[0];
    fragment_basis_forward=nonrigid_light_transform!=0?f:normal_transform[1];
    fragment_basis_up=nonrigid_light_transform!=0?u:normal_transform[2];
    fragment_native_view_position=vec3(x,y,z);
    float h=max(projection.x,0.0001);
    float v=h/max(projection.y,0.0001);
    gl_Position=vec4(x/h,z/v,-projection.z,y);
    // Keep X/Y/W unchanged: the billboard's pixel center and apparent
    // dimensions do not move when authored SPR Y changes. Only Z changes.
    // Flare depth bias is applied exactly once in the center-depth test.
    // Never use the biased depth to clip the billboard's vertices.
    if(sprite_depth_bias!=0.0 && sprite_flare_center.w<=0.5) {
        float effective_y=y+sprite_depth_bias;
        gl_Position.z=effective_y>0.0001
            ?-projection.z*y/effective_y : -2.0*y;
    }
    // GPU fog/SSAO depth is recovered per-fragment from gl_FragCoord.w.
    // Never clamp depth here: vertices of huge faces can lie behind the
    // camera, and clamping before interpolation distorts nearby fog.
    pixel_uv=sprite_vertex_uv;
    local_fragment_position=sprite_vertex_position;
    local_fragment_normal=local_light_normal;
    pixel_light_face_anchor=sprite_vertex_anchor;
    pixel_light_face_normal=local_normal;
    pixel_light_vertex_rgb=sprite_vertex_rgb;
    pixel_light_state=vec3(sprite_vertex_static,sprite_vertex_extra,decoded_light_mode);
    sector_portal_distance=0.0;
    sector_vertex_cmp=colormap_tint;
    sector_vertex_tint=thing_sector_tint_delta;
    // A Camera-type Thing is a HUD overlay: no native ambient/dynamic
    // lighting, colormap tint, palette fade or per-camera color effects.
    if(camera_hud_thing!=0) {
        jk_lit_rgb=vec3(1.0);
    } else {
    // Always compute the baked/static vertex result here, including the
    // nonlinear gamma/color effects BEFORE raster interpolation. Moving
    // this work to the fragment shader changes baked lighting on distant
    // models even when a point light makes no actual contribution.
    // Pixel mode suppresses only the dynamic-light loop below.
    // JK: FullyLit=0, NotLit=1, Diffuse=2, Gouraud=3.
    // Per-face ExtraLight and the camera's ambient floor are evaluated
    // before the gamma-1.8 vertex conversion (like the native D3D path).
    float mode=decoded_light_mode>3.5 ? 1.0
        : min(decoded_light_mode,effective_light_mode);
    float l=mode>=2.5 ? sprite_vertex_static : 0.0;
    float dynamic_added=0.0;
    if(mode>=1.5 && num_lights>0 && pixel_dynamic_lighting==0) {
        vec3 anchor=mode>=2.5 ? sprite_vertex_position : sprite_vertex_anchor;
        vec3 normal=mode>=2.5 ? local_light_normal : local_normal;
        // The local-space shortcut assumes orthonormal R/L/U. For scaled
        // animation nodes, evaluate distance and incidence in the camera's
        // rigid basis (a rotation of world space). Compute the inverse-
        // transpose normal once per vertex, not once per affecting light.
        if(nonrigid_light_transform!=0) {
            normal=normalize(sign(det)*
                (cr*normal.x+cf*normal.y+cu*normal.z));
        }
        vec3 view_anchor=anchor;
        if(view_space_lights!=0)
            view_anchor=mat3(r,f,u)*anchor+model_origin.xyz;
        for(int i=0;i<num_lights;i++) {
            if(!packet_light_enabled(i))continue;
            vec3 delta=light_position_radius[i].xyz-
                (view_space_lights!=0?view_anchor:anchor);
            if(view_space_lights==0 && nonrigid_light_transform!=0)
                delta=model_right.xyz*delta.x+
                      model_forward.xyz*delta.y+model_up.xyz*delta.z;
            // Disabled pixel lighting must reproduce JK-style vertex
            // Gouraud, independent of edits to jk_point_lighting.glsl.
            float dist=length(delta);
            float along=dot(normal,delta/max(dist,0.00001));
            float range_distance=mode>=2.5
                ? dist : abs(dot(normal,delta));
            if(range_distance<light_position_radius[i].w && along>0.0)
                dynamic_added+=max(light_intensity[i]-
                       range_distance*attenuation_min,0.0)*along;
        }
    }
    // Face ExtraLight may darken the authored vertex, but cannot produce
    // >1 baked brightness with the option off (or >2 with it on).
    float raw_light=clamp(l+sprite_vertex_extra,0.0,jk_light_limit);
    float bright=mode<0.5 ? 1.0
        : max(raw_light+dynamic_added,ambient_light);
    if(jk_light_limit<=1.0)bright=min(bright,1.0);
    jk_lit_rgb=vec3(pow(max(bright,0.0),1.8))*sprite_vertex_rgb;
    jk_lit_rgb*=colormap_tint; // before native hardware color effects
    jk_lit_rgb=jk_light_color_cap(jk_lit_rgb);
    if(jk_color_filter.w>0.5 ||
       any(greaterThan(abs(thing_sector_tint_delta),vec3(0.00001)))) {
        // Approximate the hardware rdCache per-vertex RGB8 color operation.
        vec3 v=pow(jk_light_color_cap(jk_lit_rgb),vec3(1.0/1.8));
        if(any(greaterThan(jk_color_filter.xyz,vec3(0.5))))
            v*=step(vec3(0.5),jk_color_filter.xyz);
        vec3 t=clamp(jk_color_tint.xyz+thing_sector_tint_delta,
                     vec3(-4.0),vec3(4.0));
        vec3 scale=vec3(1.0)+t-0.5*(t.yzx+t.zxy);
        v=jk_light_color_cap(v*scale);
        v=jk_light_color_cap(v+jk_color_add_fade.xyz);
        v*=jk_color_add_fade.w;
        jk_lit_rgb=pow(jk_light_color_cap(v),vec3(1.8));
    }
    // Re-run JK's vertex gamma/color effects ONLY for crossing Things,
    // once per candidate sector. This retains interpolation of gamma-
    // corrected vertex RGB, unlike recomputing baked brightness per pixel.
#if !defined(JKGM_DIFFUSE_ONLY) && !defined(JKGM_SINGLE_SECTOR_GGX)
    if(sector_crossing_count>1) {
        if(sector_crossing_per_vertex==2) {
            vec3 world=sector_crossing_camera_origin+
                camera_right_axis*x+camera_forward_axis*y+camera_up_axis*z;
            sector_portal_distance=dot(sector_crossing_bounds_min[0],vec4(world,1.0));
        }
        int selected_slot=sector_crossing_per_vertex==1
            ? select_sector_crossing_vertex(vec3(x,y,z)) : 0;
        for(int i=0;i<4;i++) {
            if(i>=sector_crossing_count)break;
            // The vertex mode only evaluates the chosen candidate's gamma
            // and color effects; the legacy fragment mode keeps all four.
            if(sector_crossing_per_vertex==1 && i!=selected_slot)continue;
            if(i==0) {sector_crossing_lit[i]=jk_lit_rgb;continue;}
            float sector_bright=mode<0.5 ? 1.0 :
                max(raw_light+dynamic_added,sector_crossing_info[i].x);
            if(jk_light_limit<=1.0)sector_bright=min(sector_bright,1.0);
            vec3 candidate=vec3(pow(
                max(sector_bright,0.0),1.8))*sprite_vertex_rgb;
            candidate*=sector_crossing_cmp[i].xyz;
            candidate=jk_light_color_cap(candidate);
            if(jk_color_filter.w>0.5 ||
               any(greaterThan(abs(sector_crossing_tint[i].xyz),
                               vec3(0.00001)))) {
                vec3 encoded=pow(jk_light_color_cap(candidate),
                                 vec3(1.0/1.8));
                if(any(greaterThan(jk_color_filter.xyz,vec3(0.5))))
                    encoded*=step(vec3(0.5),jk_color_filter.xyz);
                vec3 tint=clamp(jk_color_tint.xyz+
                                sector_crossing_tint[i].xyz,
                                vec3(-4.0),vec3(4.0));
                vec3 scale=vec3(1.0)+tint-0.5*(tint.yzx+tint.zxy);
                encoded=jk_light_color_cap(encoded*scale);
                encoded=jk_light_color_cap(encoded+jk_color_add_fade.xyz);
                encoded*=jk_color_add_fade.w;
                candidate=pow(jk_light_color_cap(encoded),vec3(1.8));
            }
            sector_crossing_lit[i]=candidate;
        }
        if(sector_crossing_per_vertex==1) {
            // Interpolate the SELECTED candidate RGB across the triangle,
            // not the sector index: no per-fragment branching or hard seam.
            jk_lit_rgb=sector_crossing_lit[selected_slot];
            sector_vertex_cmp=sector_crossing_cmp[selected_slot].xyz;
            sector_vertex_tint=sector_crossing_tint[selected_slot].xyz;
        }
    }
#endif
    }
    // Match the patched native 3DO normal sideband. Non-Gouraud faces can
    // still carry smooth vertex normals for SSAO; lighting-mode selection
    // must not force the AO G-buffer back to flat polygon normals.
    // An animated 3DO node can have non-unit R/L/U columns (including
    // per-axis scale and mirroring). Positions use the native affine matrix,
    // but normals must use its inverse transpose, never the raw columns.
    // The sign of the determinant preserves the orientation of reflected
    // node normals. Fall back for collapsed/singular nodes.
    vec3 vn=normal_transform[0]*local_light_normal.x+
            normal_transform[1]*local_light_normal.y+
            normal_transform[2]*local_light_normal.z;
    vec3 projected=vec3(vn.x*h,vn.z*v,vn.y);
    view_normal=dot(projected,projected)>1e-16
        ? normalize(projected) : vec3(0.0,0.0,1.0);
}
