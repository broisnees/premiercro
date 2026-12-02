#version 440

layout(location = 0) in vec2 position; // unit quad, -0.5 to 0.5

layout(location = 0) out vec2 vUv;
layout(location = 1) out vec2 vPos;

layout(std140, binding = 0) uniform Fx {
    mat4 mvp;
    mat4 model;
    mat4 yuv;
    vec4 crop;
    vec4 c1;
    vec4 c2;
    vec4 c3;
    vec4 tintBlack;
    vec4 tintWhite;
    vec4 misc;
    vec4 wipe;
    vec4 solid;
    vec4 blur;
    vec4 seq;
    vec4 fx1;
    vec4 fx2;
    vec4 keyColor;
    vec4 fx3;
    vec4 fx4;
    vec4 mask1;
    vec4 mask2;
    vec4 fx5;
    vec4 fx6;
    vec4 fx7;
    vec4 fx8;
    vec4 fx9;
    vec4 fx10;
    vec4 fx11;
    vec4 fx12;
};

void main()
{
    vUv = position + vec2(0.5);
    vPos = (model * vec4(position, 0.0, 1.0)).xy;
    gl_Position = mvp * vec4(position, 0.0, 1.0);
}
