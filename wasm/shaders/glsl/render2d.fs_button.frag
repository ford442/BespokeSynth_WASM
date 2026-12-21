#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_button) by tools/wgsl_to_glsl - do not edit.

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
    float topLight = 0.0;
    float bottomDark = 0.0;
    vec4 color = vec4(0.0);
    bool isPressed = (input_.texcoord.x > 0.9);
    if (isPressed) {
        topLight = (smoothstep(0.0, 0.2, input_.texcoord.y) * 0.3);
        bottomDark = (smoothstep(1.0, 0.8, input_.texcoord.y) * 0.2);
    } else {
        topLight = ((1.0 - smoothstep(0.0, 0.2, input_.texcoord.y)) * 0.25);
        bottomDark = ((1.0 - smoothstep(1.0, 0.8, input_.texcoord.y)) * 0.3);
    }
    color = input_.color;
    float _e43 = color.x;
    float _e44 = topLight;
    float _e46 = bottomDark;
    color.x = min(1.0, max(0.0, ((_e43 + _e44) - _e46)));
    float _e54 = color.y;
    float _e55 = topLight;
    float _e57 = bottomDark;
    color.y = min(1.0, max(0.0, ((_e54 + _e55) - _e57)));
    float _e65 = color.z;
    float _e66 = topLight;
    float _e68 = bottomDark;
    color.z = min(1.0, max(0.0, ((_e65 + _e66) - _e68)));
    if (isPressed) {
        float _e76 = color.x;
        color.x = (_e76 * 0.85);
        float _e81 = color.y;
        color.y = (_e81 * 0.85);
        float _e86 = color.z;
        color.z = (_e86 * 0.85);
    }
    vec4 _e89 = color;
    _fs2p_location0 = _e89;
    return;
}

