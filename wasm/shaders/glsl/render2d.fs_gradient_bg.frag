#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_gradient_bg) by tools/wgsl_to_glsl - do not edit.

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
    float gradient = (1.0 - (input_.texcoord.y * 0.8));
    float noise = fract((sin(dot((input_.texcoord * 20.0), vec2(12.9898, 78.233))) * 43758.547));
    float _e20 = _group_0_binding_0_fs.time;
    float animNoise = fract((noise + (_e20 * 0.1)));
    color = input_.color;
    float _e29 = color.x;
    color.x = ((_e29 * gradient) * (0.95 + (animNoise * 0.1)));
    float _e38 = color.y;
    color.y = ((_e38 * gradient) * (0.95 + (animNoise * 0.1)));
    float _e47 = color.z;
    color.z = ((_e47 * gradient) * (0.95 + (animNoise * 0.1)));
    vec4 _e54 = color;
    _fs2p_location0 = _e54;
    return;
}

