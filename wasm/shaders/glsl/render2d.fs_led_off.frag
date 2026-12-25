#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_led_off) by tools/wgsl_to_glsl - do not edit.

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

vec3 srgb_to_linear(vec3 c) {
    return mix(pow(((c + vec3(0.055)) / vec3(1.055)), vec3(2.4)), (c / vec3(12.92)), lessThanEqual(c, vec3(0.04045)));
}

vec3 linear_to_srgb(vec3 c_1) {
    return mix(((1.055 * pow(c_1, vec3(0.41666666))) - vec3(0.055)), (c_1 * 12.92), lessThanEqual(c_1, vec3(0.0031308)));
}

vec4 present(vec4 color) {
    if (true) {
        return color;
    }
    vec3 _e8 = srgb_to_linear(clamp(color.xyz, vec3(0.0), vec3(1.0)));
    vec3 p3_ = vec3(dot(_e8, vec3(0.8224621, 0.177538, 0.0)), dot(_e8, vec3(0.0331941, 0.9668058, 0.0)), dot(_e8, vec3(0.0170827, 0.0723974, 0.9105199)));
    vec3 _e30 = linear_to_srgb(clamp(p3_, vec3(0.0), vec3(1.0)));
    return vec4(_e30, color.w);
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
    vec2 _e8 = widget_uv(input_);
    float _e9 = led_highlight(_e8);
    vec3 rgb = ((input_.color.xyz * 0.3) + vec3((_e9 * 0.3)));
    vec4 _e18 = present(vec4(rgb, (input_.color.w * _e1)));
    _fs2p_location0 = _e18;
    return;
}

