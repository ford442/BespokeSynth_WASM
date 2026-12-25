#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_progress_bar) by tools/wgsl_to_glsl - do not edit.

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
    float _e11 = _group_0_binding_0_fs.time;
    float stripePos = ((input_.texcoord.x + (input_.texcoord.y * 0.5)) - (_e11 * 0.5));
    float stripe = fract((stripePos / 0.1));
    float stripePattern = (smoothstep(0.4, 0.5, stripe) * smoothstep(0.6, 0.5, stripe));
    color = input_.color;
    float _e28 = color.x;
    color.x = min(1.0, (_e28 + (stripePattern * 0.15)));
    float _e36 = color.y;
    color.y = min(1.0, (_e36 + (stripePattern * 0.15)));
    float _e44 = color.z;
    color.z = min(1.0, (_e44 + (stripePattern * 0.15)));
    float gradient = (1.0 - (input_.texcoord.y * 0.3));
    float _e58 = color.x;
    color.x = (_e58 * gradient);
    float _e62 = color.y;
    color.y = (_e62 * gradient);
    float _e66 = color.z;
    color.z = (_e66 * gradient);
    vec4 _e68 = color;
    _fs2p_location0 = _e68;
    return;
}

