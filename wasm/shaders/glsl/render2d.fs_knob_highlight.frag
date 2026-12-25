#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_knob_highlight) by tools/wgsl_to_glsl - do not edit.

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
    vec2 lightDir = vec2(-0.70710677, -0.70710677);
    vec2 normal = normalize((input_.texcoord - center));
    float highlight = max(0.0, dot(normal, lightDir));
    color = input_.color;
    float _e19 = color.x;
    color.x = (_e19 + (highlight * 0.3));
    float _e25 = color.y;
    color.y = (_e25 + (highlight * 0.3));
    float _e31 = color.z;
    color.z = (_e31 + (highlight * 0.3));
    float edgeDark = smoothstep(0.3, 0.5, dist);
    float _e40 = color.x;
    color.x = (_e40 * (1.0 - (edgeDark * 0.3)));
    float _e48 = color.y;
    color.y = (_e48 * (1.0 - (edgeDark * 0.3)));
    float _e56 = color.z;
    color.z = (_e56 * (1.0 - (edgeDark * 0.3)));
    vec4 _e62 = color;
    _fs2p_location0 = _e62;
    return;
}

