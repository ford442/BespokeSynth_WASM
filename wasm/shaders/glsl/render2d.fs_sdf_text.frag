#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_sdf_text) by tools/wgsl_to_glsl - do not edit.

precision highp float;
precision highp int;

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
layout(std140) uniform Uniforms_block_0Fragment { Uniforms _group_0_binding_0_fs; };

uniform highp sampler2D _group_0_binding_2_fs;

smooth in vec2 _vs2fs_location0;
smooth in vec4 _vs2fs_location1;
smooth in vec4 _vs2fs_location2;
layout(location = 0) out vec4 _fs2p_location0;

void main() {
    VertexOutput input_ = VertexOutput(gl_FragCoord, _vs2fs_location0, _vs2fs_location1, _vs2fs_location2);
    vec4 _e4 = texture(_group_0_binding_2_fs, vec2(input_.texcoord));
    float d = _e4.x;
    vec2 _e7 = fwidth(input_.texcoord);
    vec2 _e10 = _group_0_binding_0_fs.atlasSize;
    vec2 texelsPerPixel = (_e7 * _e10);
    float _e14 = _group_0_binding_0_fs.sdfPxRange;
    float screenPxRange = max((_e14 / max((0.5 * (texelsPerPixel.x + texelsPerPixel.y)), 0.0001)), 1.0);
    float alpha = clamp(((screenPxRange * (d - 0.5)) + 0.5), 0.0, 1.0);
    _fs2p_location0 = vec4(input_.color.xyz, (input_.color.w * alpha));
    return;
}

