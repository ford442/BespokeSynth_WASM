#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_fader_cap) by tools/wgsl_to_glsl - do not edit.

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

float rounded_box_coverage(vec2 p, vec2 half_size, float radius, float pixel_1) {
    vec2 q = ((abs(p) - half_size) + vec2(radius));
    float d_1 = ((length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0)) - radius);
    float _e19 = edge_coverage(d_1, pixel_1);
    return _e19;
}

vec2 widget_uv(VertexOutput input_1) {
    return clamp(input_1.texcoord, vec2(0.0), vec2(1.0));
}

vec2 widget_offset(VertexOutput input_2) {
    return ((input_2.texcoord - vec2(0.5)) * input_2.shape.xy);
}

float widget_corner_coverage(VertexOutput input_3, float fraction) {
    vec2 _e2 = widget_offset(input_3);
    float radius_1 = (fraction * min(input_3.shape.x, input_3.shape.y));
    float _e14 = pixel_size(_e2.x);
    float _e15 = rounded_box_coverage(_e2, (input_3.shape.xy * 0.5), radius_1, _e14);
    return _e15;
}

void main() {
    VertexOutput input_ = VertexOutput(gl_FragCoord, _vs2fs_location0, _vs2fs_location1, _vs2fs_location2);
    vec2 _e1 = widget_uv(input_);
    float metallic = ((sin((_e1.x * PI)) * 0.15) + 0.85);
    float highlight = ((1.0 - smoothstep(0.0, 0.3, _e1.y)) * 0.25);
    float grip = (sin(((_e1.y / 0.12) * TWO_PI)) * 0.05);
    vec3 rgb = min(vec3(1.0), ((input_.color.xyz * metallic) + vec3((highlight + grip))));
    float _e38 = widget_corner_coverage(input_, 0.12);
    vec4 _e41 = present(vec4(rgb, (input_.color.w * _e38)));
    _fs2p_location0 = _e41;
    return;
}

