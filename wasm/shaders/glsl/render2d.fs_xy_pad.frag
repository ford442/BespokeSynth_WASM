#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_xy_pad) by tools/wgsl_to_glsl - do not edit.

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
    float gridX = (abs((fract((input_.texcoord.x / 0.2)) - 0.5)) * 2.0);
    float gridY = (abs((fract((input_.texcoord.y / 0.2)) - 0.5)) * 2.0);
    float inGridX = smoothstep(0.01, 0.0, (abs((gridX - 0.5)) * 0.2));
    float inGridY = smoothstep(0.01, 0.0, (abs((gridY - 0.5)) * 0.2));
    float grid = max(inGridX, inGridY);
    float centerDistX = abs((input_.texcoord.x - 0.5));
    float centerDistY = abs((input_.texcoord.y - 0.5));
    float crosshair = (smoothstep(0.005, 0.0, centerDistX) + smoothstep(0.005, 0.0, centerDistY));
    float topShadow = smoothstep(0.0, 0.1, input_.texcoord.y);
    float leftShadow = smoothstep(0.0, 0.1, input_.texcoord.x);
    float shadow = (((1.0 - topShadow) * 0.3) + ((1.0 - leftShadow) * 0.2));
    color = input_.color;
    float _e74 = color.x;
    color.x = (((_e74 * (1.0 - shadow)) + (grid * 0.15)) + (crosshair * 0.3));
    float _e86 = color.y;
    color.y = (((_e86 * (1.0 - shadow)) + (grid * 0.15)) + (crosshair * 0.3));
    float _e98 = color.z;
    color.z = (((_e98 * (1.0 - shadow)) + (grid * 0.15)) + (crosshair * 0.3));
    vec4 _e108 = color;
    _fs2p_location0 = _e108;
    return;
}

