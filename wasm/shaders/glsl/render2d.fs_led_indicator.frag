#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_led_indicator) by tools/wgsl_to_glsl - do not edit.

precision highp float;
precision highp int;

struct VertexOutput {
    vec4 position;
    vec2 texcoord;
    vec4 color;
    vec4 shape;
};
const float HDR_PEAK = 1.6;

smooth in vec2 _vs2fs_location0;
smooth in vec4 _vs2fs_location1;
smooth in vec4 _vs2fs_location2;
layout(location = 0) out vec4 _fs2p_location0;

vec4 present_vivid(vec4 color) {
    if (true) {
        return color;
    }
    if (false) {
        return color;
    }
    float brightest = max(color.x, max(color.y, color.z));
    return vec4((color.xyz * mix(1.0, HDR_PEAK, smoothstep(0.4, 0.8, brightest))), color.w);
}

float pixel_size(float v) {
    float _e1 = dFdx(v);
    float _e2 = dFdy(v);
    return max(length(vec2(_e1, _e2)), 0.0001);
}

float edge_coverage(float d, float pixel) {
    return clamp((0.5 - (d / pixel)), 0.0, 1.0);
}

vec2 widget_uv(VertexOutput input_1) {
    return clamp(input_1.texcoord, vec2(0.0), vec2(1.0));
}

vec2 widget_offset(VertexOutput input_2) {
    return ((input_2.texcoord - vec2(0.5)) * input_2.shape.xy);
}

float led_coverage(VertexOutput input_3) {
    vec2 _e1 = widget_offset(input_3);
    float _e12 = pixel_size(_e1.x);
    float _e13 = edge_coverage((length(_e1) - (0.45 * min(input_3.shape.x, input_3.shape.y))), _e12);
    return _e13;
}

float led_highlight(vec2 uv) {
    return (1.0 - smoothstep(0.0, 0.15, distance(uv, vec2(0.35, 0.35))));
}

void main() {
    VertexOutput input_ = VertexOutput(gl_FragCoord, _vs2fs_location0, _vs2fs_location1, _vs2fs_location2);
    float _e1 = led_coverage(input_);
    if ((_e1 <= 0.0)) {
        discard;
    }
    vec2 _e4 = widget_uv(input_);
    float lit = (1.0 - smoothstep(0.0, 0.5, distance(_e4, vec2(0.5, 0.5))));
    float _e23 = led_highlight(_e4);
    vec3 rgb = min(vec3(1.0), ((input_.color.xyz * (0.8 + (lit * 0.2))) + vec3((_e23 * 0.4))));
    vec4 _e33 = present_vivid(vec4(rgb, (input_.color.w * _e1)));
    _fs2p_location0 = _e33;
    return;
}

