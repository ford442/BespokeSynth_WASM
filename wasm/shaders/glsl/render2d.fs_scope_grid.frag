#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_scope_grid) by tools/wgsl_to_glsl - do not edit.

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
    float majorGridX = (abs((fract(((input_.texcoord.x / 0.25) + 0.5)) - 0.5)) * 0.25);
    float majorGridY = (abs((fract(((input_.texcoord.y / 0.25) + 0.5)) - 0.5)) * 0.25);
    float majorLineX = smoothstep(0.003, 0.0, majorGridX);
    float majorLineY = smoothstep(0.003, 0.0, majorGridY);
    float majorGrid = max(majorLineX, majorLineY);
    float minorGridX = (abs((fract(((input_.texcoord.x / 0.05) + 0.5)) - 0.5)) * 0.05);
    float minorGridY = (abs((fract(((input_.texcoord.y / 0.05) + 0.5)) - 0.5)) * 0.05);
    float minorLineX = smoothstep(0.001, 0.0, minorGridX);
    float minorLineY = smoothstep(0.001, 0.0, minorGridY);
    float minorGrid = (max(minorLineX, minorLineY) * 0.3);
    float centerX = smoothstep(0.005, 0.0, abs((input_.texcoord.x - 0.5)));
    float centerY = smoothstep(0.005, 0.0, abs((input_.texcoord.y - 0.5)));
    float centerCross = (max(centerX, centerY) * 0.5);
    float gridIntensity = max(max((majorGrid * 0.4), minorGrid), centerCross);
    color = input_.color;
    float _e84 = color.w;
    color.w = (_e84 * gridIntensity);
    vec4 _e86 = color;
    _fs2p_location0 = _e86;
    return;
}

