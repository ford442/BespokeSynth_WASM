#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_neon_wire) by tools/wgsl_to_glsl - do not edit.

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
    float dist = (abs((input_.texcoord.y - 0.5)) * 2.0);
    float _e14 = _group_0_binding_0_fs.time;
    float hue = fract(((input_.texcoord.x * 2.0) + (_e14 * 0.5)));
    vec3 rainbow = vec3(((sin((hue * TWO_PI)) * 0.5) + 0.5), ((sin(((hue + 0.33) * TWO_PI)) * 0.5) + 0.5), ((sin(((hue + 0.66) * TWO_PI)) * 0.5) + 0.5));
    float core = smoothstep(0.2, 0.0, dist);
    float glow = (smoothstep(0.8, 0.0, dist) * 0.7);
    color = input_.color;
    float intensity = (core + glow);
    color.x = min(1.0, ((rainbow.x * intensity) * 2.0));
    color.y = min(1.0, ((rainbow.y * intensity) * 2.0));
    color.z = min(1.0, ((rainbow.z * intensity) * 2.0));
    float _e79 = color.w;
    color.w = (_e79 * min(1.0, (intensity * 1.5)));
    vec4 _e85 = color;
    _fs2p_location0 = _e85;
    return;
}

