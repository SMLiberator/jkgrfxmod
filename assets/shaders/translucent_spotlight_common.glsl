// Optional forward spotlights on genuinely blended receivers. The opaque
// composite already lights masked/dithered surfaces; NEVER relight them here.
// No geometry pass, framebuffer copy, shadow map or normal texture is needed.
uniform int translucent_spotlight_count;
uniform vec2 translucent_spotlight_resolution;
uniform vec4 translucent_spotlight_camera_origin;
uniform vec4 translucent_spotlight_camera_right;   // w = horizontal tan(FOV/2)
uniform vec4 translucent_spotlight_camera_forward;
uniform vec4 translucent_spotlight_camera_up;      // w = vertical tan(FOV/2)
uniform sampler2D translucent_spotlight_image_0;
uniform sampler2D translucent_spotlight_image_1;
uniform sampler2D translucent_spotlight_image_2;
uniform sampler2D translucent_spotlight_image_3;
uniform vec4 translucent_spotlight_origins[4];
uniform vec4 translucent_spotlight_rights[4];
uniform vec4 translucent_spotlight_ups[4];
uniform vec4 translucent_spotlight_forwards[4];
uniform vec2 translucent_spotlight_intensities[4];
uniform vec4 translucent_spotlight_bounds[4];

uniform int translucent_shadow_slot; // -1 disables shadow sampling
uniform sampler2DShadow translucent_shadow_image;
uniform vec2 translucent_shadow_near_range;
uniform float translucent_shadow_angle_bias_scale; // opt-in; 0=legacy

float translucent_shadow_visibility(vec2 uv,float distance,float facing,
                                    bool particle_scattering)
{
    float n=translucent_shadow_near_range.x;
    float f=translucent_shadow_near_range.y;
    if(distance<=n || distance>=f)return 1.0;
    float receiver=f/(f-n)-f*n/((f-n)*distance);
    float derivative=f*n/((f-n)*distance*distance);
    // The same geometric angle-dependent receiver bias as opaque spotlights.
    // No additional shadow-map samples or caster offset.
    // A particle is not a physical surface: use the fixed receiver bias.
    float grazing=particle_scattering?0.0:1.0-clamp(abs(facing),0.0,1.0);
    float world_bias=0.015+0.035*translucent_shadow_angle_bias_scale*
                     grazing*grazing;
    float bias=max(0.000025,derivative*world_bias);
    // One depth-comparison lookup (hardware filtering when enabled),
    // rather than the four-tap surface filter, for overlapping particles.
    if(particle_scattering)
        return texture(translucent_shadow_image,vec3(uv,receiver-bias));
    vec2 texel=1.0/vec2(textureSize(translucent_shadow_image,0));
    float visible=0.0;
    // Match the opaque spotlight's filtered depth comparison.
    for(int y=0;y<2;++y)
    for(int x=0;x<2;++x) {
        vec2 delta=(vec2(x,y)-vec2(0.5))*0.7*texel;
        visible+=texture(translucent_shadow_image,
                         vec3(uv+delta,receiver-bias));
    }
    return visible*0.25;
}

vec4 sample_translucent_spotlight(int i, vec2 uv)
{
    if(i == 0) return texture(translucent_spotlight_image_0, uv);
    if(i == 1) return texture(translucent_spotlight_image_1, uv);
    if(i == 2) return texture(translucent_spotlight_image_2, uv);
    return texture(translucent_spotlight_image_3, uv);
}

// Input depth is JK's view-space forward distance multiplied by 32.
vec3 translucent_spotlight_world_pos(float depth)
{
    vec2 ndc = gl_FragCoord.xy / translucent_spotlight_resolution * 2.0 - 1.0;
    return translucent_spotlight_camera_origin.xyz + (depth / 32.0) * (
        translucent_spotlight_camera_forward.xyz +
        ndc.x * translucent_spotlight_camera_right.w *
                translucent_spotlight_camera_right.xyz +
        ndc.y * translucent_spotlight_camera_up.w *
                translucent_spotlight_camera_up.xyz);
}

// View normals in JK's original projected-normal convention are corrected
// for the camera FOV before transforming into world axes.
vec3 translucent_spotlight_world_normal(vec3 normal)
{
    vec3 n = normalize(normal);
    return normalize(
        translucent_spotlight_camera_right.xyz *
            (n.x / max(translucent_spotlight_camera_right.w, 0.0001)) +
        translucent_spotlight_camera_up.xyz *
            (n.y / max(translucent_spotlight_camera_up.w, 0.0001)) +
        translucent_spotlight_camera_forward.xyz * n.z);
}

// Shared forward projector receiver for native and cached translucent geometry.
vec3 light_translucent_spotlight(float depth, vec3 view_normal,
                                vec3 unlit_pigment, float opacity,
                                bool particle_scattering)
{
    if(translucent_spotlight_count == 0 || opacity <= 0.001 ||
       depth <= 0.0 || depth >= 65500.0)
        return vec3(0.0);

    vec2 pixel_uv = gl_FragCoord.xy / translucent_spotlight_resolution;
    bool covered = false;
    for(int i = 0; i < 4; ++i) {
        if(i >= translucent_spotlight_count) break;
        vec4 box = translucent_spotlight_bounds[i];
        if(all(greaterThanEqual(pixel_uv, box.xy)) &&
           all(lessThanEqual(pixel_uv, box.zw))) {
            covered = true;
            break;
        }
    }
    if(!covered) return vec3(0.0);

    vec3 position = translucent_spotlight_world_pos(depth);
    vec3 normal = vec3(0.0), to_camera = vec3(0.0);
    bool have_normal = false;
    vec3 diffuse = vec3(0.0), additive = vec3(0.0);
    for(int i = 0; i < 4; ++i) {
        if(i >= translucent_spotlight_count) break;
        vec4 box = translucent_spotlight_bounds[i];
        if(any(lessThan(pixel_uv, box.xy)) ||
           any(greaterThan(pixel_uv, box.zw))) continue;
        vec3 relative = position - translucent_spotlight_origins[i].xyz;
        float distance = dot(relative, translucent_spotlight_forwards[i].xyz);
        float t = distance * translucent_spotlight_forwards[i].w;
        if(t <= 0.01 || t >= 1.0) continue;
        vec2 uv = vec2(
            dot(relative, translucent_spotlight_rights[i].xyz) *
                translucent_spotlight_rights[i].w / distance + 0.5,
            dot(relative, translucent_spotlight_ups[i].xyz) *
                translucent_spotlight_ups[i].w / distance + 0.5);
        if(any(lessThan(uv, vec2(0.0))) ||
           any(greaterThan(uv, vec2(1.0)))) continue;
        vec4 cookie = sample_translucent_spotlight(i, uv);
        if(cookie.a <= 0.001) continue;
        if(!have_normal) {
            if(particle_scattering)
                to_camera=normalize(translucent_spotlight_camera_origin.xyz-position);
            else
                normal = translucent_spotlight_world_normal(view_normal);
            have_normal = true;
        }
        float border = min(min(uv.x, 1.0-uv.x), min(uv.y, 1.0-uv.y));
        float edge = smoothstep(0.0, 0.02, border);
        float fade = smoothstep(0.01, 0.04, t) *
                     (1.0-smoothstep(0.35, 1.0, t));
        // Thin glass/sprites may face either way. Do not flip mesh normals
        // globally: the double-sided incidence is local to this lighting.
        vec3 light_to_receiver=normalize(relative);
        float facing=1.0;
        float incidence;
        if(particle_scattering) {
            // Cheap forward-scattering phase approximation. The direction
            // of light propagation points away from the projector. A light
            // behind a particle therefore brightens it toward the camera.
            float forward=max(dot(light_to_receiver,to_camera),0.0);
            incidence=0.5+1.5*forward*forward;
        } else {
            facing=abs(dot(normal,-light_to_receiver));
            incidence=0.25+0.75*facing;
        }
        float visibility=i==translucent_shadow_slot
            ? translucent_shadow_visibility(uv,distance,facing,particle_scattering) : 1.0;
        vec3 radiance = cookie.rgb * cookie.a * (edge * fade * incidence * visibility);
        diffuse += radiance * translucent_spotlight_intensities[i].x;
        additive += radiance * translucent_spotlight_intensities[i].y;
    }
    // Additive particle textures can encode coverage in RGB with alpha=1.
    // Tint BOTH projector channels by pigment so black texels never reveal
    // the rectangular quad. Premultiply by opacity exactly once.
    if(particle_scattering)
        return unlit_pigment*(diffuse+additive)*opacity;
    return (unlit_pigment * diffuse + additive) * opacity;
}

// Native and ordinary cached surfaces retain their existing response.
vec3 light_translucent_spotlight(float depth, vec3 view_normal,
                                vec3 unlit_pigment, float opacity)
{
    return light_translucent_spotlight(depth,view_normal,unlit_pigment,opacity,false);
}
