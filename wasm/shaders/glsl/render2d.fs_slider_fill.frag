#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_slider_fill) by tools/wgsl_to_glsl - do not edit.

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
    float gradient = ((1.0 - (input_.texcoord.y * 0.4)) + 0.2);
    float _e15 = _group_0_binding_0_fs.time;
    float shimmer = ((sin(((input_.texcoord.x * 20.0) + (_e15 * 2.0))) * 0.05) + 1.0);
    color = input_.color;
    float _e28 = color.x;
    color.x = min(1.0, ((_e28 * gradient) * shimmer));
    float _e35 = color.y;
    color.y = min(1.0, ((_e35 * gradient) * shimmer));
    float _e42 = color.z;
    color.z = min(1.0, ((_e42 * gradient) * shimmer));
    vec4 _e47 = color;
    _fs2p_location0 = _e47;
    return;
}

