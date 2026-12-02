#version 440

// The quad for layerfx.frag: one layer texture in, one out.

layout(location = 0) in vec2 position; // unit quad, -0.5 to 0.5

layout(location = 0) out vec2 vUv;

layout(std140, binding = 0) uniform LayerFx {
    mat4 mvp;
    vec4 info;
    vec4 info2;
    vec4 sil;
    vec4 p[24];
};

void main()
{
    vUv = position + vec2(0.5);
    gl_Position = mvp * vec4(position, 0.0, 1.0);
}
