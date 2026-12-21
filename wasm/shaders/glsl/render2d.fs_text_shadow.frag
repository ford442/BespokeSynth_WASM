#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_text_shadow) by tools/wgsl_to_glsl - do not edit.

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
    color = vec4(0.0, 0.0, 0.0, (input_.color.w * 0.5));
    float shadowFalloff = smoothstep(1.0, 0.0, input_.texcoord.y);
    float _e17 = color.w;
    color.w = (_e17 * shadowFalloff);
    vec4 _e19 = color;
    _fs2p_location0 = _e19;
    return;
}

