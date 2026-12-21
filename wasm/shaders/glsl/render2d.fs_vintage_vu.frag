#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_vintage_vu) by tools/wgsl_to_glsl - do not edit.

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
    vec3 zoneColor = vec3(0.0);
    vec4 color = vec4(0.0);
    vec2 center = vec2(0.5, 0.2);
    vec2 toPoint = (input_.texcoord - center);
    float angle = atan(toPoint.y, toPoint.x);
    float inArc = (step(-2.5132742, angle) * step(angle, -0.62831855));
    float dist = length(toPoint);
    float inRadius = (step(0.15, dist) * step(dist, 0.45));
    float tickPos = fract((((angle + 2.5132742) / 1.8849558) * 10.0));
    float inTick = ((step(0.85, tickPos) * step(0.4, dist)) * step(dist, 0.45));
    float t = ((angle + 2.5132742) / 1.8849558);
    if ((t < 0.6)) {
        zoneColor = vec3(0.2, 0.8, 0.2);
    } else {
        if ((t < 0.85)) {
            zoneColor = vec3(0.9, 0.9, 0.2);
        } else {
            zoneColor = vec3(0.9, 0.2, 0.2);
        }
    }
    color = input_.color;
    float _e60 = zoneColor.x;
    color.x = (((_e60 * inRadius) * inArc) * (1.0 - (inTick * 0.7)));
    float _e70 = zoneColor.y;
    color.y = (((_e70 * inRadius) * inArc) * (1.0 - (inTick * 0.7)));
    float _e80 = zoneColor.z;
    color.z = (((_e80 * inRadius) * inArc) * (1.0 - (inTick * 0.7)));
    float _e90 = color.w;
    color.w = ((_e90 * inArc) * inRadius);
    vec4 _e93 = color;
    _fs2p_location0 = _e93;
    return;
}

