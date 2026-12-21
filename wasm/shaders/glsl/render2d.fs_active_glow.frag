#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_active_glow) by tools/wgsl_to_glsl - do not edit.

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
    float _e8 = _group_0_binding_0_fs.time;
    float pulse = ((sin((_e8 * 4.0)) * 0.2) + 0.8);
    float glow = smoothstep((0.5 * pulse), 0.0, dist);
    float ringDist = abs((dist - (0.3 * pulse)));
    float ring = smoothstep(0.05, 0.0, ringDist);
    color = input_.color;
    float intensity = ((glow * 0.5) + (ring * 0.8));
    float _e36 = color.x;
    color.x = min(1.0, (_e36 + intensity));
    float _e42 = color.y;
    color.y = min(1.0, (_e42 + intensity));
    float _e48 = color.z;
    color.z = min(1.0, (_e48 + intensity));
    float _e54 = color.w;
    color.w = (_e54 * ((glow * 0.6) + (ring * 0.4)));
    vec4 _e61 = color;
    _fs2p_location0 = _e61;
    return;
}

