#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_button_hover) by tools/wgsl_to_glsl - do not edit.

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

smooth in vec2 _vs2fs_location0;
smooth in vec4 _vs2fs_location1;
smooth in vec4 _vs2fs_location2;
layout(location = 0) out vec4 _fs2p_location0;

void main() {
    VertexOutput input_ = VertexOutput(gl_FragCoord, _vs2fs_location0, _vs2fs_location1, _vs2fs_location2);
    vec4 color = vec4(0.0);
    float _e3 = _group_0_binding_0_fs.time;
    float pulse = ((sin((_e3 * 3.0)) * 0.1) + 0.9);
    float edgeX = min(input_.texcoord.x, (1.0 - input_.texcoord.x));
    float edgeY = min(input_.texcoord.y, (1.0 - input_.texcoord.y));
    float edge = min(edgeX, edgeY);
    float glow = smoothstep(0.0, 0.15, edge);
    color = input_.color;
    float _e33 = color.x;
    color.x = min(1.0, ((_e33 * pulse) + ((1.0 - glow) * 0.2)));
    float _e44 = color.y;
    color.y = min(1.0, ((_e44 * pulse) + ((1.0 - glow) * 0.2)));
    float _e55 = color.z;
    color.z = min(1.0, ((_e55 * pulse) + ((1.0 - glow) * 0.3)));
    vec4 _e64 = color;
    _fs2p_location0 = _e64;
    return;
}

