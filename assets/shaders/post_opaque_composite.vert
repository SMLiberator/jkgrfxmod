#version 330 core
layout(location=0) in vec2 vertex_position;
uniform vec4 camera_right,camera_up;
out vec2 fog_ray_xy;
out vec2 vp_texcoords;
void main() {
    gl_Position=vec4(vertex_position,0.0,1.0);
    vp_texcoords=(vertex_position+1.0)*0.5;
    // Interpolate the unnormalized camera ray; length is nonlinear and
    // must remain per fragment for exact radial distance.
    fog_ray_xy=vertex_position*vec2(camera_right.w,camera_up.w);
}
