#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_beat_pulse) by tools/wgsl_to_glsl - do not edit.

precision highp float;
precision highp int;

struct VertexOutput {
    vec4 position;
    vec2 texcoord;
    vec4 color;
    vec4 shape;
};
struct Uniforms {
    vec2 viewSize;
    float time;
    float padding;
    vec2 atlasSize;
    float sdfPxRange;
    float analyzerBins;
};
layout(std140) uniform Uniforms_block_0Fragment { Uniforms _group_0_binding_0_fs; };

smooth in vec2 _vs2fs_location0;
smooth in vec4 _vs2fs_location1;
smooth in vec4 _vs2fs_location2;
layout(location = 0) out vec4 _fs2p_location0;

void main() {
    VertexOutput input_ = VertexOutput(gl_FragCoord, _vs2fs_location0, _vs2fs_location1, _vs2fs_location2);
    vec4 color = vec4(0.0);
    vec2 center = vec2(0.5, 0.5);
    float dist = distance(input_.texcoord, center);
    float _e9 = _group_0_binding_0_fs.time;
    float pulsePhase = fract((_e9 * 4.0));
    float pulseDist = abs((dist - (pulsePhase * 0.5)));
    float pulse = smoothstep(0.1, 0.0, pulseDist);
    float centerGlow = smoothstep(0.3, 0.0, dist);
    color = input_.color;
    float intensity = ((pulse * 0.8) + (centerGlow * 0.4));
    float _e31 = color.x;
    color.x = min(1.0, (_e31 + intensity));
    float _e37 = color.y;
    color.y = min(1.0, (_e37 + intensity));
    float _e43 = color.z;
    color.z = min(1.0, (_e43 + intensity));
    float _e49 = color.w;
    color.w = (_e49 * (intensity + 0.3));
    vec4 _e53 = color;
    _fs2p_location0 = _e53;
    return;
}

