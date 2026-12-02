#version 440

// The quad for stylize.frag's passes, which fill the layer's texture.

layout(location = 0) in vec2 position; // unit quad, -0.5 to 0.5

layout(location = 0) out vec2 vUv;

layout(std140, binding = 0) uniform Style {
    mat4 mvp;
    vec4 info;
    vec4 p0;
    vec4 p1;
    vec4 p2;
    vec4 c1;
    vec4 c2;
    vec4 pad;
    vec4 tint;
};

void main()
{
    vUv = position + vec2(0.5);
    gl_Position = mvp * vec4(position, 0.0, 1.0);
}
