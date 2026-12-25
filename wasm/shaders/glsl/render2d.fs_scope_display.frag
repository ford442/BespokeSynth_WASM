#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_scope_display) by tools/wgsl_to_glsl - do not edit.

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
    float centerDist = abs((input_.texcoord.y - 0.5));
    float beam = smoothstep(0.015, 0.0, centerDist);
    float glow = (smoothstep(0.08, 0.0, centerDist) * 0.3);
    float trail = (smoothstep(0.15, 0.0, centerDist) * 0.1);
    float intensity = ((beam + glow) + trail);
    color = input_.color;
    float _e25 = color.x;
    color.x = ((_e25 * intensity) * 0.3);
    float _e31 = color.y;
    color.y = (_e31 * intensity);
    float _e35 = color.z;
    color.z = ((_e35 * intensity) * 0.4);
    float _e41 = color.w;
    color.w = (_e41 * intensity);
    vec4 _e43 = color;
    _fs2p_location0 = _e43;
    return;
}

