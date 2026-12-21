#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_adsr_grid) by tools/wgsl_to_glsl - do not edit.

precision highp float;
precision highp int;

struct VertexOutput {
    vec4 position;
    vec2 texcoord;
    vec4 color;
    vec4 shape;
};
smooth in vec2 _vs2fs_location0;
smooth in vec4 _vs2fs_location1;
smooth in vec4 _vs2fs_location2;
layout(location = 0) out vec4 _fs2p_location0;

void main() {
    VertexOutput input_ = VertexOutput(gl_FragCoord, _vs2fs_location0, _vs2fs_location1, _vs2fs_location2);
    vec4 color = vec4(0.0);
    float gridX = (abs((fract(((input_.texcoord.x / 0.25) + 0.5)) - 0.5)) * 0.25);
    float gridY = (abs((fract(((input_.texcoord.y / 0.25) + 0.5)) - 0.5)) * 0.25);
    float lineX = smoothstep(0.01, 0.0, gridX);
    float lineY = smoothstep(0.01, 0.0, gridY);
    float grid = max(lineX, lineY);
    color = input_.color;
    float _e32 = color.x;
    color.x = (_e32 + (grid * 0.15));
    float _e38 = color.y;
    color.y = (_e38 + (grid * 0.15));
    float _e44 = color.z;
    color.z = (_e44 + (grid * 0.15));
    vec4 _e48 = color;
    _fs2p_location0 = _e48;
    return;
}

