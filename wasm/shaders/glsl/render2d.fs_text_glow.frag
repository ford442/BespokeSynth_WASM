#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_text_glow) by tools/wgsl_to_glsl - do not edit.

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
    color = input_.color;
    float _e5 = _group_0_binding_0_fs.time;
    float pulse = ((sin((_e5 * 2.0)) * 0.15) + 0.85);
    float _e14 = color.w;
    float glowIntensity = (_e14 * pulse);
    float _e18 = color.x;
    color.x = min(1.0, (_e18 + (glowIntensity * 0.2)));
    float _e26 = color.y;
    color.y = min(1.0, (_e26 + (glowIntensity * 0.2)));
    float _e34 = color.z;
    color.z = min(1.0, (_e34 + (glowIntensity * 0.3)));
    vec4 _e40 = color;
    _fs2p_location0 = _e40;
    return;
}

