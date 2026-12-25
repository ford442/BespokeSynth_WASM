#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_mod_wheel) by tools/wgsl_to_glsl - do not edit.

precision highp float;
precision highp int;

struct VertexOutput {
    vec4 position;
    vec2 texcoord;
    vec4 color;
    vec4 shape;
};
const float PI = 3.1415927;

smooth in vec2 _vs2fs_location0;
smooth in vec4 _vs2fs_location1;
smooth in vec4 _vs2fs_location2;
layout(location = 0) out vec4 _fs2p_location0;

void main() {
    VertexOutput input_ = VertexOutput(gl_FragCoord, _vs2fs_location0, _vs2fs_location1, _vs2fs_location2);
    vec4 color = vec4(0.0);
    float ridge = ((sin(((input_.texcoord.y / 0.04) * PI)) * 0.5) + 0.5);
    float curveX = sin((input_.texcoord.x * PI));
    float lighting = (0.6 + (curveX * 0.4));
    color = input_.color;
    float _e25 = color.x;
    color.x = ((_e25 * lighting) * (0.85 + (ridge * 0.15)));
    float _e34 = color.y;
    color.y = ((_e34 * lighting) * (0.85 + (ridge * 0.15)));
    float _e43 = color.z;
    color.z = ((_e43 * lighting) * (0.85 + (ridge * 0.15)));
    vec4 _e50 = color;
    _fs2p_location0 = _e50;
    return;
}

