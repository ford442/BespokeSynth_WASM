#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_panel_bordered) by tools/wgsl_to_glsl - do not edit.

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

float rounded_box_coverage(vec2 p, vec2 half_size, float radius, float pixel_1) {
    vec2 q = ((abs(p) - half_size) + vec2(radius));
    float d_1 = ((length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0)) - radius);
    float _e19 = edge_coverage(d_1, pixel_1);
    return _e19;
}

vec2 widget_offset(VertexOutput input_1) {
    return ((input_1.texcoord - vec2(0.5)) * input_1.shape.xy);
}

void main() {
    VertexOutput input_ = VertexOutput(gl_FragCoord, _vs2fs_location0, _vs2fs_location1, _vs2fs_location2);
    vec2 _e1 = widget_offset(input_);
    float _e3 = pixel_size(_e1.x);
    float size = min(input_.shape.x, input_.shape.y);
    float radius_1 = (size * 0.06);
    float border = max((size * 0.015), _e3);
    vec2 half_size_1 = (input_.shape.xy * 0.5);
    float _e18 = rounded_box_coverage(_e1, half_size_1, radius_1, _e3);
    float _e24 = rounded_box_coverage(_e1, (half_size_1 - vec2(border)), max((radius_1 - border), 0.0), _e3);
    vec3 rgb = min(vec3(1.0), (input_.color.xyz + vec3((0.3 * (1.0 - _e24)))));
    vec4 _e40 = present(vec4(rgb, (input_.color.w * _e18)));
    _fs2p_location0 = _e40;
    return;
}

