#version 330 core
#include "material_sampling.glsl"
#include "gbuffer_normal_packed.glsl"
in vec2 pixel_uv;
in vec3 baked_light;
in float clip_side;
in vec3 capture_view_position;
in vec3 capture_local_normal;
in float capture_static_light;
in float capture_extra_light;
in vec3 capture_vertex_rgb;
flat in float capture_authored_mode;
flat in vec3 capture_radial_clip;
uniform sampler2D albedo_map;
uniform sampler2D emissive_map;
uniform sampler2D impostor_metal_surface;
uniform vec3 impostor_metal_params; // effective metalness, reflection strength, has surface map
uniform vec2 uv_scale,uv_scroll,emissive_scroll;
uniform vec4 material_tint,emissive_factor;
uniform int use_albedo,has_emissive,emissive_only;
uniform float alpha_cutoff;
uniform vec4 fog_params; // start, end, opacity, exp2 density
uniform vec3 fog_color;
uniform vec4 clip_plane_view;
uniform int clip_enabled,orthographic_mode;
uniform float capture_thing_opacity;
uniform int capture_thing_mode; // 0 full, 1 premultiplied alpha, 2 dither, 3 impostor fractional, 4 impostor mask, 5 unquantized compositing
uniform int capture_sky_mode; // 0=world, 1=JK horizon, 2=JK ceiling
uniform vec4 capture_sky_horizon; // x=distance*tanHalfFOV,y=pixelsPerRevolution,z=tanHalfFOV
uniform vec3 capture_sky_angles;
uniform vec3 capture_sky_camera_origin,capture_sky_camera_right;
uniform vec3 capture_sky_camera_forward,capture_sky_camera_up;
uniform float capture_sky_ceiling_height;
uniform vec2 capture_sky_offset,capture_sky_face_offset,capture_sky_viewport;
layout(location=0) out vec4 out_color;
layout(location=1) out float out_impostor_depth;
layout(location=2) out vec4 out_impostor_surface;
layout(location=3) out vec4 out_impostor_emission;
uniform vec2 impostor_depth_encoding;
uniform int impostor_packing; // bit 0 RGBA4, bit 1 RGB8 packed light/mode

float capture_fog_fraction(float depth) {
    return (1.0-exp2(-max(depth,0.0)*fog_params.w))*fog_params.z;
}

void main() {
    // Same conservative reciprocal-depth interval as the main camera.
    // Sky apertures and unrestricted captures never enter the radial test.
    if(capture_sky_mode==0 && capture_radial_clip.x>0.0) {
        float inv_depth=gl_FragCoord.w;
        if(inv_depth<capture_radial_clip.z)discard;
        if((capture_radial_clip.y<=0.0 || inv_depth<capture_radial_clip.y) &&
           dot(capture_view_position,capture_view_position)>capture_radial_clip.x)discard;
    }
    out_impostor_surface=vec4(0.0);
    out_impostor_emission=vec4(0.0);
    // R8 code 255 is reserved for uncovered texels. The normal capture
    // depth attachment still resolves the visible surface at full precision.
    out_impostor_depth=clamp(gl_FragCoord.z*impostor_depth_encoding.x+
        impostor_depth_encoding.y,0.0,1.0)*(254.0/255.0);
    if(capture_sky_mode!=0) {
        // Mirror the normal GPU-world sky UV mapping. Sky polygons are
        // visible apertures, not ordinary world-textured geometry, and
        // never receive object lighting, fog, or receiver clip-plane tests.
        vec2 ndc=gl_FragCoord.xy*2.0/max(capture_sky_viewport,vec2(1.0))-1.0;
        vec2 uv;
        if(capture_sky_mode==1) {
            float h=capture_sky_horizon.x;
            vec2 screen=vec2(ndc.x*h,
                -ndc.y*h*capture_sky_viewport.y/capture_sky_viewport.x);
            float roll=radians(capture_sky_angles.z);
            float cr=cos(roll),sr=sin(roll);
            uv=vec2(screen.x*cr-screen.y*sr,
                    screen.y*cr+screen.x*sr);
            uv-=capture_sky_angles.yx*(capture_sky_horizon.y/360.0);
        } else {
            float hfov=capture_sky_horizon.z;
            vec3 ray=capture_sky_camera_forward+
                capture_sky_camera_right*(ndc.x*hfov)+
                capture_sky_camera_up*(ndc.y*hfov*
                    capture_sky_viewport.y/capture_sky_viewport.x);
            vec3 dir=normalize(ray);
            float distance_to_sky=1000.0;
            if(abs(dir.z)>0.000001) {
                float t=(capture_sky_ceiling_height-
                         capture_sky_camera_origin.z)/dir.z;
                if(t>=0.0 && t<=1000.0)distance_to_sky=t;
            }
            uv=(capture_sky_camera_origin.xy+
                dir.xy*distance_to_sky)*16.0;
        }
        uv+=capture_sky_offset+capture_sky_face_offset;
        vec4 texel=use_albedo!=0 ?
            JKGM_MATERIAL_SAMPLE(albedo_map,uv*uv_scale+uv_scroll):vec4(1.0);
        if(texel.a*material_tint.a<alpha_cutoff)discard;
        out_color=vec4(texel.rgb*material_tint.rgb,1.0);
        return;
    }
    // The reflected ray only retains the observer's side of the plane.
    if(clip_enabled!=0 && clip_side<0.0001)discard;
    vec2 tex_uv=pixel_uv*uv_scale;
    vec4 albedo=use_albedo!=0
        ?JKGM_MATERIAL_SAMPLE(albedo_map,tex_uv+uv_scroll):vec4(1.0);
    // Impostor bake: retain fractional coverage for translucent/dithered
    // material instead of freezing a capture-pixel Bayer pattern.
    if(capture_thing_mode==3 || capture_thing_mode==4 || capture_thing_mode==5) {
        float source_alpha=clamp(albedo.a*material_tint.a,0.0,1.0);
        if(source_alpha<=0.0 || source_alpha<alpha_cutoff)discard;
        // Alpha 255 identifies binary coverage. Fractional coverage reserves
        // 1..254; zero is empty. No separate mode texture is needed.
        float levels=(impostor_packing&1)!=0?15.0:255.0;
        // Quantize coverage explicitly before premultiplying color/emission.
        // The maximum code is reserved for binary coverage in both formats.
        float coverage=capture_thing_mode==4?1.0:
            (capture_thing_mode==5?clamp(source_alpha*capture_thing_opacity,0.0,1.0):
             min(floor(source_alpha*capture_thing_opacity*levels+0.5),levels-1.0)/levels);
        if(coverage<=0.0)discard;
        vec3 pigment=albedo.rgb*material_tint.rgb;
        // Cheap, lighting-relative metallic approximation. The real 3DO
        // loses its metallic diffuse fraction and receives reflected light.
        // Fold a neutral reflected contribution into that fraction rather
        // than baking a transient environment or adding live shader work.
        if(impostor_metal_params.x>0.0) {
            vec3 surf=impostor_metal_params.z>0.5
                ?JKGM_MATERIAL_SAMPLE(impostor_metal_surface,tex_uv+uv_scroll).rgb
                :vec3(1.0);
            float strength=max(impostor_metal_params.y*surf.r,0.0);
            if(strength>0.0) {
                float metal=clamp(impostor_metal_params.x*surf.b,0.0,1.0);
                const float neutral_reflection=0.35;
                pigment*=mix(1.0,neutral_reflection*strength,metal);
            }
        }
        out_color=vec4(pigment*capture_vertex_rgb*coverage,coverage);
        vec3 emitted=emissive_factor.rgb;
        if(has_emissive!=0)
            emitted*=JKGM_MATERIAL_SAMPLE(emissive_map,tex_uv+emissive_scroll).rgb;
        out_impostor_emission=vec4(max(emitted,vec3(0.0))*coverage,coverage);
        vec3 n=dot(capture_local_normal,capture_local_normal)>1e-8?
            normalize(capture_local_normal):vec3(0,0,1);
        float mode=clamp(round(capture_authored_mode),0.0,3.0);
        float light=clamp(capture_static_light*0.5,0.0,1.0);
        float extra=clamp(capture_extra_light*0.5,0.0,1.0);
        vec2 oct=gbuffer_oct_encode(n);
        if((impostor_packing&2)!=0) {
            // RGB8: oct XY 6+6, combined light 5, extra-only light 5,
            // authored mode 2.
            uvec2 normal_code=uvec2(floor(clamp(oct,0.0,1.0)*63.0+0.5));
            uint code=normal_code.x | (normal_code.y<<6u) |
                (uint(floor(light*31.0+0.5))<<12u) |
                (uint(floor(extra*31.0+0.5))<<17u) | (uint(mode)<<22u);
            out_impostor_surface=vec4(vec3(float(code&255u),
                float((code>>8u)&255u),float((code>>16u)&255u))/255.0,1.0);
        } else {
            out_impostor_surface=vec4(oct,light,
                (floor(extra*63.0+0.5)*4.0+mode)/255.0);
        }
        return;
    }
    // Emission is independent of albedo pigment/opacity, as in JK's
    // primary world and 3DO shaders. Alpha-zero emissive-only surfaces
    // will be submitted in a separate additive, depth-tested pass.
    vec3 emitted=emissive_factor.rgb;
    if(has_emissive!=0)
        emitted*=JKGM_MATERIAL_SAMPLE(emissive_map,tex_uv+emissive_scroll).rgb;
    if(emissive_only==0 &&
       albedo.a*material_tint.a<alpha_cutoff)discard;
    if(emissive_only!=0 &&
       max(max(emitted.r,emitted.g),emitted.b)<=0.00001)discard;
    if(capture_thing_opacity<=0.0)discard;
    if(emissive_only==0 && capture_thing_mode==2) {
        // Stable coverage in reflected-camera pixels, preserving depth.
        ivec2 p=ivec2(gl_FragCoord.xy);
        const float bayer[16]=float[16](
             0.0, 8.0, 2.0,10.0,
            12.0, 4.0,14.0, 6.0,
             3.0,11.0, 1.0, 9.0,
            15.0, 7.0,13.0, 5.0);
        if(capture_thing_opacity<=
           (bayer[(p.y&3)*4+(p.x&3)]+0.5)/16.0)discard;
    }

    // The mirrored camera's depth contains BOTH optical legs: camera ->
    // receiver and receiver -> reflected scene. The primary water pass
    // already applies fog on the first leg. Decompose its existing fog
    // transmittance so the two contributions reconstruct the total rather
    // than fogging the near leg twice.
    float fog_far=0.0;
    if(fog_params.z!=0.0) {
        float total_depth=32.0*(orthographic_mode!=0
            ?max(capture_view_position.y,0.0):length(capture_view_position));
        // The main view already fogs the near leg of a planar ray.
        // Preserve the opacity ceiling when decomposing transmittance.
        if(clip_enabled!=0) {
            float plane_fraction=clamp(
                -clip_plane_view.w/max(clip_side-clip_plane_view.w,0.0001),
                0.0,1.0);
            float fog_total=capture_fog_fraction(total_depth);
            float fog_near=capture_fog_fraction(total_depth*plane_fraction);
            fog_far=clamp((fog_total-fog_near)/
                          max(1.0-fog_near,0.00001),0.0,1.0);
        } else {
            fog_far=capture_fog_fraction(total_depth);
        }
    }

    if(emissive_only!=0) {
        // Match primary-camera emission: add it after distance fog.
        // Do not add fog-colored quads in the emission-only overlay.
        out_color=vec4(emitted*capture_thing_opacity,1.0);
    } else {
        // Fog attenuates ordinary pigment, not authored emission. Preserve
        // receiver-side fog, depth/coverage and premultiplied alpha.
        vec3 lit=albedo.rgb*material_tint.rgb*baked_light;
        out_color=vec4(mix(lit,fog_color,fog_far)+emitted,1.0);
        // Capture RGBA is premultiplied; receiver unpremultiplies before
        // mixing against its environment fallback using capture alpha.
        if(capture_thing_mode==1)
            out_color*=capture_thing_opacity;
    }
}
