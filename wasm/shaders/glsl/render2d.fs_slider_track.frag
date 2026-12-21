#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_slider_track) by tools/wgsl_to_glsl - do not edit.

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
    float topShadow = smoothstep(0.0, 0.15, input_.texcoord.y);
    float bottomHighlight = smoothstep(1.0, 0.85, input_.texcoord.y);
    float leftShadow = smoothstep(0.0, 0.1, input_.texcoord.x);
    float rightHighlight = smoothstep(1.0, 0.9, input_.texcoord.x);
    color = input_.color;
    float shadowAmount = (((1.0 - topShadow) * 0.3) + ((1.0 - leftShadow) * 0.2));
    float _e34 = color.x;
    color.x = (_e34 * (1.0 - shadowAmount));
    float _e40 = color.y;
    color.y = (_e40 * (1.0 - shadowAmount));
    float _e46 = color.z;
    color.z = (_e46 * (1.0 - shadowAmount));
    float highlightAmount = (((1.0 - bottomHighlight) * 0.15) + ((1.0 - rightHighlight) * 0.1));
    float _e61 = color.x;
    color.x = min(1.0, (_e61 + highlightAmount));
    float _e67 = color.y;
    color.y = min(1.0, (_e67 + highlightAmount));
    float _e73 = color.z;
    color.z = min(1.0, (_e73 + highlightAmount));
    vec4 _e77 = color;
    _fs2p_location0 = _e77;
    return;
}

