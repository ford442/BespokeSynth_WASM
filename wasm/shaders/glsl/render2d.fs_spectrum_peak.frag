#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_spectrum_peak) by tools/wgsl_to_glsl - do not edit.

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

vec4 spectrum_peak_color(float v, vec4 baseColor) {
    vec4 color = vec4(0.0);
    float dist = abs((v - 0.5));
    float core = smoothstep(0.15, 0.0, dist);
    float glow = (smoothstep(0.4, 0.0, dist) * 0.3);
    color = baseColor;
    float _e16 = color.w;
    color.w = (_e16 * (core + glow));
    vec4 _e19 = color;
    return _e19;
}

void main() {
    VertexOutput input_ = VertexOutput(gl_FragCoord, _vs2fs_location0, _vs2fs_location1, _vs2fs_location2);
    vec4 _e4 = spectrum_peak_color(input_.texcoord.y, input_.color);
    _fs2p_location0 = _e4;
    return;
}

