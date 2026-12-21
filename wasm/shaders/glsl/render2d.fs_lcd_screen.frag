#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_lcd_screen) by tools/wgsl_to_glsl - do not edit.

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
    float pixelX = fract((input_.texcoord.x / 0.005));
    float pixelY = fract((input_.texcoord.y / 0.005));
    float gridX = (smoothstep(0.0, 0.3, pixelX) * smoothstep(1.0, 0.7, pixelX));
    float gridY = (smoothstep(0.0, 0.3, pixelY) * smoothstep(1.0, 0.7, pixelY));
    float inPixel = (gridX * gridY);
    float backlight = (0.1 + (input_.texcoord.y * 0.05));
    color = input_.color;
    float _e35 = color.x;
    color.x = (((_e35 * inPixel) * 0.8) + backlight);
    float _e42 = color.y;
    color.y = (((_e42 * inPixel) * 0.9) + backlight);
    float _e49 = color.z;
    color.z = (((_e49 * inPixel) * 0.8) + backlight);
    vec4 _e54 = color;
    _fs2p_location0 = _e54;
    return;
}

