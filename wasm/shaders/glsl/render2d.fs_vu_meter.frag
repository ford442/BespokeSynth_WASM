#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_vu_meter) by tools/wgsl_to_glsl - do not edit.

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

float span_coverage(float p, float half_size, float pixel) {
    float overlap = (min((p + (pixel * 0.5)), half_size) - max((p - (pixel * 0.5)), -(half_size)));
    return clamp((overlap / pixel), 0.0, 1.0);
}

vec2 widget_uv(VertexOutput input_1) {
    return clamp(input_1.texcoord, vec2(0.0), vec2(1.0));
}

vec2 widget_offset(VertexOutput input_2) {
    return ((input_2.texcoord - vec2(0.5)) * input_2.shape.xy);
}

float widget_box_coverage(VertexOutput input_3) {
    vec2 _e1 = widget_offset(input_3);
    vec2 half_size_1 = (input_3.shape.xy * 0.5);
    float _e9 = pixel_size(_e1.x);
    float _e10 = span_coverage(_e1.x, half_size_1.x, _e9);
    float _e14 = pixel_size(_e1.y);
    float _e15 = span_coverage(_e1.y, half_size_1.y, _e14);
    return (_e10 * _e15);
}

void main() {
    VertexOutput input_ = VertexOutput(gl_FragCoord, _vs2fs_location0, _vs2fs_location1, _vs2fs_location2);
    vec2 _e1 = widget_uv(input_);
    float gradient = (1.0 - (_e1.y * 0.3));
    float _e12 = widget_box_coverage(input_);
    vec4 _e15 = present_vivid(vec4((input_.color.xyz * gradient), (input_.color.w * _e12)));
    _fs2p_location0 = _e15;
    return;
}

