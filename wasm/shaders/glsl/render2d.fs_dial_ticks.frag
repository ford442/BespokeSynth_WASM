#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_dial_ticks) by tools/wgsl_to_glsl - do not edit.

precision highp float;
precision highp int;

struct VertexOutput {
    vec4 position;
    vec2 texcoord;
    vec4 color;
    vec4 shape;
};
const float PI = 3.1415927;
const float TWO_PI = 6.2831855;

smooth in vec2 _vs2fs_location0;
smooth in vec4 _vs2fs_location1;
smooth in vec4 _vs2fs_location2;
layout(location = 0) out vec4 _fs2p_location0;

void main() {
    VertexOutput input_ = VertexOutput(gl_FragCoord, _vs2fs_location0, _vs2fs_location1, _vs2fs_location2);
    vec4 color = vec4(0.0);
    vec2 center = vec2(0.5, 0.5);
    vec2 toCenter = (input_.texcoord - center);
    float dist = length(toCenter);
    float angle = atan(toCenter.y, toCenter.x);
    float tickAngle = (TWO_PI / 11.0);
    float validRange = (step(2.3561945, (angle + PI)) * step((angle + PI), 7.0685835));
    float tickPos = fract(((angle + PI) / tickAngle));
    float tick = smoothstep(0.05, 0.0, ((abs((tickPos - 0.5)) * 2.0) - (1.0 - 0.05)));
    float inRing = (step(0.42, dist) * step(dist, 0.48));
    color = input_.color;
    float _e46 = color.w;
    color.w = ((_e46 * tick) * inRing);
    vec4 _e49 = color;
    _fs2p_location0 = _e49;
    return;
}

