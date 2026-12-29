#version 300 es
// Generated from wasm/shaders/render2d.wgsl (vs_fill) by tools/wgsl_to_glsl - do not edit.

precision highp float;
precision highp int;

struct FillVertex {
    vec2 position;
    vec4 color;
};
struct Fill {
    vec4 position;
    vec4 color;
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
layout(location = 1) in vec4 _p2vs_location1;
flat out vec4 _vs2fs_location0;

vec4 clip_position(vec2 p) {
    float _e5 = _group_0_binding_0_vs.viewSize.x;
    float _e15 = _group_0_binding_0_vs.viewSize.y;
    return vec4((((p.x / _e5) * 2.0) - 1.0), (1.0 - ((p.y / _e15) * 2.0)), 0.0, 1.0);
}

void main() {
    FillVertex input_ = FillVertex(_p2vs_location0, _p2vs_location1);
    Fill output_ = Fill(vec4(0.0), vec4(0.0));
    vec4 _e4 = clip_position(input_.position);
    output_.position = _e4;
    output_.color = input_.color;
    Fill _e7 = output_;
    gl_Position = _e7.position;
    _vs2fs_location0 = _e7.color;
    return;
}

