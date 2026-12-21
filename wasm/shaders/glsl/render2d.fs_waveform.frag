#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_waveform) by tools/wgsl_to_glsl - do not edit.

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
    float centerDist = abs((input_.texcoord.y - 0.5));
    float core = smoothstep(0.02, 0.0, centerDist);
    float glow = (smoothstep(0.1, 0.0, centerDist) * 0.4);
    color = input_.color;
    float intensity = (core + glow);
    float _e19 = color.w;
    color.w = (_e19 * intensity);
    float _e23 = color.x;
    color.x = min(1.0, (_e23 + (core * 0.3)));
    float _e31 = color.y;
    color.y = min(1.0, (_e31 + (core * 0.3)));
    float _e39 = color.z;
    color.z = min(1.0, (_e39 + (core * 0.3)));
    vec4 _e45 = color;
    _fs2p_location0 = _e45;
    return;
}

