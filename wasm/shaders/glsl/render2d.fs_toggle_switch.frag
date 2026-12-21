#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_toggle_switch) by tools/wgsl_to_glsl - do not edit.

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
    float trackTop = (0.5 - (0.6 * 0.5));
    float trackBottom = (0.5 + (0.6 * 0.5));
    float inTrackY = (step(trackTop, input_.texcoord.y) * step(input_.texcoord.y, trackBottom));
    vec2 leftCenter = vec2(0.15, 0.5);
    vec2 rightCenter = vec2(0.85, 0.5);
    float radius = (0.6 * 0.5);
    float inLeftCircle = step(distance(input_.texcoord, leftCenter), radius);
    float inRightCircle = step(distance(input_.texcoord, rightCenter), radius);
    float inMiddle = ((step(0.15, input_.texcoord.x) * step(input_.texcoord.x, 0.85)) * inTrackY);
    float inTrack = max(max(inLeftCircle, inRightCircle), inMiddle);
    color = input_.color;
    float _e47 = color.w;
    color.w = (_e47 * inTrack);
    float shadow = (smoothstep(trackTop, (trackTop + 0.1), input_.texcoord.y) * 0.2);
    float _e58 = color.x;
    color.x = (_e58 * (0.8 + shadow));
    float _e64 = color.y;
    color.y = (_e64 * (0.8 + shadow));
    float _e70 = color.z;
    color.z = (_e70 * (0.8 + shadow));
    vec4 _e74 = color;
    _fs2p_location0 = _e74;
    return;
}

