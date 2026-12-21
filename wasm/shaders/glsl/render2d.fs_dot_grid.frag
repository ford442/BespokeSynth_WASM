#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_dot_grid) by tools/wgsl_to_glsl - do not edit.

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
    float _e3 = fwidth(input_.texcoord.x);
    float aa = max((_e3 * input_.shape.x), 0.0001);
    vec2 cell = (input_.texcoord - floor((input_.texcoord + vec2(0.5))));
    float d = (length((cell * input_.shape.xy)) - input_.shape.z);
    float coverage = clamp((0.5 - (d / aa)), 0.0, 1.0);
    if ((coverage <= 0.0)) {
        discard;
    }
    _fs2p_location0 = vec4(input_.color.xyz, (input_.color.w * coverage));
    return;
}

