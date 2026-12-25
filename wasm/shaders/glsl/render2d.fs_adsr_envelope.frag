#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_adsr_envelope) by tools/wgsl_to_glsl - do not edit.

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
    float envValue = input_.texcoord.y;
    float fillGradient = smoothstep(0.0, 1.0, input_.texcoord.y);
    color = input_.color;
    float _e12 = color.x;
    color.x = (_e12 * (0.5 + (fillGradient * 0.5)));
    float _e20 = color.y;
    color.y = (_e20 * (0.5 + (fillGradient * 0.5)));
    float _e28 = color.z;
    color.z = (_e28 * (0.5 + (fillGradient * 0.5)));
    float curveEdge = (1.0 - envValue);
    float edgeBrightness = smoothstep(0.04, 0.0, curveEdge);
    float _e41 = color.x;
    color.x = min(1.0, (_e41 + (edgeBrightness * 0.4)));
    float _e49 = color.y;
    color.y = min(1.0, (_e49 + (edgeBrightness * 0.4)));
    float _e57 = color.z;
    color.z = min(1.0, (_e57 + (edgeBrightness * 0.4)));
    vec4 _e63 = color;
    _fs2p_location0 = _e63;
    return;
}

