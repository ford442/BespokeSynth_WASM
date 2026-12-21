#version 300 es
// Generated from wasm/shaders/render2d.wgsl (vs_main) by tools/wgsl_to_glsl - do not edit.

precision highp float;
precision highp int;

struct VertexInput {
    vec2 position;
    vec2 texcoord;
    vec4 color;
    vec4 shape;
};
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
layout(std140) uniform Uniforms_block_0Vertex { Uniforms _group_0_binding_0_vs; };

layout(location = 0) in vec2 _p2vs_location0;
layout(location = 1) in vec2 _p2vs_location1;
layout(location = 2) in vec4 _p2vs_location2;
layout(location = 3) in vec4 _p2vs_location3;
smooth out vec2 _vs2fs_location0;
smooth out vec4 _vs2fs_location1;
smooth out vec4 _vs2fs_location2;

void main() {
    VertexInput input_ = VertexInput(_p2vs_location0, _p2vs_location1, _p2vs_location2, _p2vs_location3);
    VertexOutput output_ = VertexOutput(vec4(0.0), vec2(0.0), vec4(0.0), vec4(0.0));
    float _e7 = _group_0_binding_0_vs.viewSize.x;
    float clipX = (((input_.position.x / _e7) * 2.0) - 1.0);
    float _e18 = _group_0_binding_0_vs.viewSize.y;
    float clipY = (1.0 - ((input_.position.y / _e18) * 2.0));
    output_.position = vec4(clipX, clipY, 0.0, 1.0);
    output_.texcoord = input_.texcoord;
    output_.color = input_.color;
    output_.shape = input_.shape;
    VertexOutput _e34 = output_;
    gl_Position = _e34.position;
    _vs2fs_location0 = _e34.texcoord;
    _vs2fs_location1 = _e34.color;
    _vs2fs_location2 = _e34.shape;
    return;
}

