#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_waveform_filled) by tools/wgsl_to_glsl - do not edit.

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
    float centerDist = (abs((input_.texcoord.y - 0.5)) * 2.0);
    float gradient = (1.0 - (centerDist * 0.5));
    color = input_.color;
    float _e16 = color.x;
    color.x = (_e16 * gradient);
    float _e20 = color.y;
    color.y = (_e20 * gradient);
    float _e24 = color.z;
    color.z = (_e24 * gradient);
    float edge = smoothstep(1.0, 0.95, centerDist);
    float _e31 = color.w;
    color.w = (_e31 * edge);
    vec4 _e33 = color;
    _fs2p_location0 = _e33;
    return;
}

