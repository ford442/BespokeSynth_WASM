#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_slider_handle) by tools/wgsl_to_glsl - do not edit.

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
    float angle = atan((input_.texcoord.y - 0.5), (input_.texcoord.x - 0.5));
    float metallic = ((sin(((angle * 2.0) + 1.0)) * 0.15) + 0.85);
    vec2 lightDir = vec2(-0.7071068, -0.7071068);
    vec2 normal = normalize((input_.texcoord - center));
    float highlight = pow(max(0.0, dot(normal, lightDir)), 2.0);
    color = input_.color;
    float _e39 = color.x;
    color.x = min(1.0, ((_e39 * metallic) + (highlight * 0.4)));
    float _e48 = color.y;
    color.y = min(1.0, ((_e48 * metallic) + (highlight * 0.4)));
    float _e57 = color.z;
    color.z = min(1.0, ((_e57 * metallic) + (highlight * 0.4)));
    float edge = smoothstep(0.5, 0.45, dist);
    float _e69 = color.w;
    color.w = (_e69 * edge);
    vec4 _e71 = color;
    _fs2p_location0 = _e71;
    return;
}

