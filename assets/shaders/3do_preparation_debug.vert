#version 330 core
// Debug-only geometry replay, fullscreen contour, and native bounds.
layout(location=0) in vec3 local_position;
layout(location=1) in vec2 local_uv;
uniform int mode;
uniform vec3 model_right,model_forward,model_up,model_origin;
uniform vec4 projection,rect_ndc;
out vec2 uv;
void main() {
    uv=local_uv;
    if(mode==1) {
        vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));
        gl_Position=vec4(p*2.0-1.0,0.0,1.0);
    } else if(mode==2) {
        const vec2 corners[4]=vec2[4](vec2(0,0),vec2(1,0),vec2(1,1),vec2(0,1));
        gl_Position=vec4(mix(rect_ndc.xz,rect_ndc.yw,corners[gl_VertexID]),0.0,1.0);
    } else {
        // Same native matrix convention and clip projection as GPU 3DOs.
        vec3 p;
        p.x=(model_forward.x*local_position.y+model_up.x*local_position.z+
             model_right.x*local_position.x)+model_origin.x;
        p.y=(model_forward.y*local_position.y+model_up.y*local_position.z+
             model_right.y*local_position.x)+model_origin.y;
        p.z=(model_up.z*local_position.z+model_forward.z*local_position.y+
             model_right.z*local_position.x)+model_origin.z;
        float h=max(projection.x,0.0001),v=h/max(projection.y,0.0001);
        gl_Position=vec4(p.x/h,p.z/v,-projection.z,p.y);
    }
}
