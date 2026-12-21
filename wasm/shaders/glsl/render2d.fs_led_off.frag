#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_led_off) by tools/wgsl_to_glsl - do not edit.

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
    vec2 center = vec2(0.5, 0.5);
    float dist = distance(input_.texcoord, center);
    float body = smoothstep(0.5, 0.4, dist);
    vec2 highlightPos = vec2(0.35, 0.35);
    float highlightDist = distance(input_.texcoord, highlightPos);
    float highlight = (smoothstep(0.15, 0.0, highlightDist) * 0.3);
    color = input_.color;
    float _e23 = color.x;
    color.x = ((_e23 * 0.3) + highlight);
    float _e29 = color.y;
    color.y = ((_e29 * 0.3) + highlight);
    float _e35 = color.z;
    color.z = ((_e35 * 0.3) + highlight);
    float _e41 = color.w;
    color.w = (_e41 * body);
    vec4 _e43 = color;
    _fs2p_location0 = _e43;
    return;
}

