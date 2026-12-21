#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_spectrum_circular) by tools/wgsl_to_glsl - do not edit.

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
const float PI = 3.1415927;
const float TWO_PI = 6.2831855;

layout(std140) uniform Uniforms_block_0Fragment { Uniforms _group_0_binding_0_fs; };

smooth in vec2 _vs2fs_location0;
smooth in vec4 _vs2fs_location1;
smooth in vec4 _vs2fs_location2;
layout(location = 0) out vec4 _fs2p_location0;

void main() {
    VertexOutput input_ = VertexOutput(gl_FragCoord, _vs2fs_location0, _vs2fs_location1, _vs2fs_location2);
    vec4 color = vec4(0.0);
    vec2 center = vec2(0.5, 0.5);
    vec2 toCenter = (input_.texcoord - center);
    float dist = length(toCenter);
    float angle = atan(toCenter.y, toCenter.x);
    float hue = ((angle + PI) / TWO_PI);
    float _e18 = _group_0_binding_0_fs.time;
    float freq = ((sin(((hue * 20.0) + _e18)) * 0.5) + 0.5);
    float inBar = step(abs((fract((hue * 16.0)) - 0.5)), (0.02 * 8.0));
    float barHeight = (freq * 0.4);
    float inHeight = (step(dist, (0.2 + barHeight)) * step(0.2, dist));
    color = input_.color;
    color.x = ((sin((hue * TWO_PI)) * 0.5) + 0.5);
    color.y = ((sin(((hue + 0.33) * TWO_PI)) * 0.5) + 0.5);
    color.z = ((sin(((hue + 0.66) * TWO_PI)) * 0.5) + 0.5);
    float _e75 = color.w;
    color.w = ((_e75 * inBar) * inHeight);
    vec4 _e78 = color;
    _fs2p_location0 = _e78;
    return;
}

