#version 330 core
layout(location=0) in vec3 position;
uniform vec4 projection;
uniform vec4 model_data[192];
out vec3 view_position;
flat out float transition;
void main() {
    int i=4*gl_InstanceID;
    vec3 p=model_data[i].xyz*position.x+model_data[i+1].xyz*position.y+
        model_data[i+2].xyz*position.z+model_data[i+3].xyz;
    transition=model_data[i+3].w;
    float h=max(projection.x,0.0001),v=h/max(projection.y,0.0001);
    view_position=vec3(p.x*h,p.z*v,p.y);
    gl_Position=vec4(p.x/h,p.z/v,-projection.z,p.y);
}
