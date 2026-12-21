#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_wire_glow) by tools/wgsl_to_glsl - do not edit.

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
    float dist = (abs((input_.texcoord.y - 0.5)) * 2.0);
    float core = smoothstep(0.3, 0.0, dist);
    float glow = (smoothstep(1.0, 0.0, dist) * 0.5);
    color = input_.color;
    float _e20 = color.w;
    color.w = (_e20 * (core + glow));
    vec4 _e23 = color;
    _fs2p_location0 = _e23;
    return;
}

