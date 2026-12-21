#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_spectrum_bar) by tools/wgsl_to_glsl - do not edit.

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

vec4 spectrum_bar_color(vec2 uv, vec4 baseColor) {
    vec4 color = vec4(0.0);
    float heightGradient = uv.y;
    color = baseColor;
    if ((heightGradient > 0.8)) {
        float t = ((heightGradient - 0.8) / 0.2);
        color.x = 1.0;
        color.y = max(0.0, (1.0 - (t * 0.7)));
        color.z = 0.1;
    } else {
        if ((heightGradient > 0.5)) {
            float t_1 = ((heightGradient - 0.5) / 0.3);
            color.x = (0.5 + (t_1 * 0.5));
            color.y = 1.0;
            color.z = 0.1;
        } else {
            color.x = 0.2;
            color.y = (0.5 + heightGradient);
            color.z = 0.2;
        }
    }
    float leftHighlight = (smoothstep(0.0, 0.2, uv.x) * 0.2);
    float rightShadow = (smoothstep(1.0, 0.8, uv.x) * 0.15);
    float _e57 = color.x;
    color.x = min(1.0, ((_e57 + leftHighlight) - rightShadow));
    float _e64 = color.y;
    color.y = min(1.0, ((_e64 + leftHighlight) - rightShadow));
    float _e71 = color.z;
    color.z = min(1.0, ((_e71 + leftHighlight) - rightShadow));
    float gap = (smoothstep(0.0, 0.05, uv.x) * smoothstep(1.0, 0.95, uv.x));
    float _e87 = color.w;
    color.w = (_e87 * gap);
    vec4 _e89 = color;
    return _e89;
}

void main() {
    VertexOutput input_ = VertexOutput(gl_FragCoord, _vs2fs_location0, _vs2fs_location1, _vs2fs_location2);
    vec4 _e3 = spectrum_bar_color(input_.texcoord, input_.color);
    _fs2p_location0 = _e3;
    return;
}

