#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_fader_groove) by tools/wgsl_to_glsl - do not edit.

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
    float distFromCenter = abs((input_.texcoord.x - 0.5));
    float inGroove = smoothstep(0.15, (0.15 - 0.02), distFromCenter);
    float inset = (input_.texcoord.y * 0.3);
    color = input_.color;
    float _e18 = color.x;
    color.x = ((_e18 * (0.7 + inset)) * inGroove);
    float _e25 = color.y;
    color.y = ((_e25 * (0.7 + inset)) * inGroove);
    float _e32 = color.z;
    color.z = ((_e32 * (0.7 + inset)) * inGroove);
    float _e39 = color.w;
    color.w = (_e39 * inGroove);
    vec4 _e41 = color;
    _fs2p_location0 = _e41;
    return;
}

