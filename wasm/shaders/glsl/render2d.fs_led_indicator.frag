#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_led_indicator) by tools/wgsl_to_glsl - do not edit.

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
    float innerGlow = smoothstep(0.3, 0.0, dist);
    vec2 highlightPos = vec2(0.35, 0.35);
    float highlightDist = distance(input_.texcoord, highlightPos);
    float highlight = (smoothstep(0.15, 0.0, highlightDist) * 0.6);
    color = input_.color;
    float _e26 = color.x;
    color.x = min(1.0, ((_e26 * (0.6 + (innerGlow * 0.4))) + highlight));
    float _e37 = color.y;
    color.y = min(1.0, ((_e37 * (0.6 + (innerGlow * 0.4))) + highlight));
    float _e48 = color.z;
    color.z = min(1.0, ((_e48 * (0.6 + (innerGlow * 0.4))) + highlight));
    float _e59 = color.w;
    color.w = (_e59 * body);
    vec4 _e61 = color;
    _fs2p_location0 = _e61;
    return;
}

