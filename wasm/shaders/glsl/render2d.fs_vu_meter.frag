#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_vu_meter) by tools/wgsl_to_glsl - do not edit.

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
    float gradient = (1.0 - (input_.texcoord.y * 0.3));
    color = input_.color;
    float _e11 = color.x;
    color.x = (_e11 * gradient);
    float _e15 = color.y;
    color.y = (_e15 * gradient);
    float _e19 = color.z;
    color.z = (_e19 * gradient);
    float edgeDist = min(input_.texcoord.x, (1.0 - input_.texcoord.x));
    float edgeGlow = smoothstep(0.0, 0.1, edgeDist);
    float _e33 = color.w;
    color.w = (_e33 * edgeGlow);
    vec4 _e35 = color;
    _fs2p_location0 = _e35;
    return;
}

