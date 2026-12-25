#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_textured) by tools/wgsl_to_glsl - do not edit.

precision highp float;
precision highp int;

struct VertexOutput {
    vec4 position;
    vec2 texcoord;
    vec4 color;
    vec4 shape;
};
uniform highp sampler2D _group_0_binding_2_fs;

smooth in vec2 _vs2fs_location0;
smooth in vec4 _vs2fs_location1;
smooth in vec4 _vs2fs_location2;
layout(location = 0) out vec4 _fs2p_location0;

void main() {
    VertexOutput input_ = VertexOutput(gl_FragCoord, _vs2fs_location0, _vs2fs_location1, _vs2fs_location2);
    vec4 texColor = texture(_group_0_binding_2_fs, vec2(input_.texcoord));
    _fs2p_location0 = (texColor * input_.color);
    return;
}

