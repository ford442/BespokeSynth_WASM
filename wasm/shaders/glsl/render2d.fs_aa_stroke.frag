#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_aa_stroke) by tools/wgsl_to_glsl - do not edit.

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
    float offset = input_.texcoord.y;
    float _e3 = dFdx(offset);
    float _e4 = dFdy(offset);
    float pixel = max(length(vec2(_e3, _e4)), 0.0001);
    float coverage = clamp((0.5 - ((abs(offset) - input_.shape.x) / pixel)), 0.0, 1.0);
    if ((coverage <= 0.0)) {
        discard;
    }
    _fs2p_location0 = vec4(input_.color.xyz, (input_.color.w * coverage));
    return;
}

