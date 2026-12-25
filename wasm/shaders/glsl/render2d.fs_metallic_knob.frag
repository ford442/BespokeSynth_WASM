#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_metallic_knob) by tools/wgsl_to_glsl - do not edit.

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
    float radialLines = ((sin((angle * 60.0)) * 0.5) + 0.5);
    float grooves = ((sin(((dist * 15.0) * TWO_PI)) * 0.5) + 0.5);
    float _e30 = _group_0_binding_0_fs.time;
    float reflection = ((sin(((angle * 3.0) + (_e30 * 0.5))) * 0.3) + 0.7);
    vec2 lightDir = vec2(-0.39391932, -0.919145);
    vec2 normal = normalize(toCenter);
    float highlight = pow(max(0.0, dot(normal, lightDir)), 3.0);
    color = input_.color;
    float metal = (((radialLines * 0.1) + (grooves * 0.05)) + (reflection * 0.85));
    float _e60 = color.x;
    color.x = min(1.0, ((_e60 * metal) + (highlight * 0.5)));
    float _e69 = color.y;
    color.y = min(1.0, ((_e69 * metal) + (highlight * 0.5)));
    float _e78 = color.z;
    color.z = min(1.0, ((_e78 * metal) + (highlight * 0.5)));
    float edge = smoothstep(0.5, 0.48, dist);
    float _e90 = color.w;
    color.w = (_e90 * edge);
    vec4 _e92 = color;
    _fs2p_location0 = _e92;
    return;
}

