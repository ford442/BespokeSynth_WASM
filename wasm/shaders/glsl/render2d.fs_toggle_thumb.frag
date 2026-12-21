#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_toggle_thumb) by tools/wgsl_to_glsl - do not edit.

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
    float gradient = (1.2 - (input_.texcoord.y * 0.4));
    vec2 lightDir = vec2(-0.5812382, -0.81373346);
    vec2 normal = normalize((input_.texcoord - center));
    float highlight = (pow(max(0.0, dot(normal, lightDir)), 1.5) * 0.4);
    color = input_.color;
    float _e29 = color.x;
    color.x = min(1.0, ((_e29 * gradient) + highlight));
    float _e36 = color.y;
    color.y = min(1.0, ((_e36 * gradient) + highlight));
    float _e43 = color.z;
    color.z = min(1.0, ((_e43 * gradient) + highlight));
    float edge = smoothstep(0.5, 0.4, dist);
    float _e53 = color.w;
    color.w = (_e53 * edge);
    vec4 _e55 = color;
    _fs2p_location0 = _e55;
    return;
}

