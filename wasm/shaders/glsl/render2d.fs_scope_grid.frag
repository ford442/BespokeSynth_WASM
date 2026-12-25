#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_scope_grid) by tools/wgsl_to_glsl - do not edit.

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

float span_coverage(float p, float half_size, float pixel) {
    float overlap = (min((p + (pixel * 0.5)), half_size) - max((p - (pixel * 0.5)), -(half_size)));
    return clamp((overlap / pixel), 0.0, 1.0);
}

float line_coverage(float p_1, float pixel_1) {
    return clamp((1.0 - (abs(p_1) / pixel_1)), 0.0, 1.0);
}

vec2 widget_offset(VertexOutput input_1) {
    return ((input_1.texcoord - vec2(0.5)) * input_1.shape.xy);
}

float widget_box_coverage(VertexOutput input_2) {
    vec2 _e1 = widget_offset(input_2);
    vec2 half_size_1 = (input_2.shape.xy * 0.5);
    float _e9 = pixel_size(_e1.x);
    float _e10 = span_coverage(_e1.x, half_size_1.x, _e9);
    float _e14 = pixel_size(_e1.y);
    float _e15 = span_coverage(_e1.y, half_size_1.y, _e14);
    return (_e10 * _e15);
}

float grid_lines(VertexOutput input_3, float spacing) {
    vec2 cell = (input_3.texcoord / vec2(spacing));
    vec2 p_2 = (((cell - roundEven(cell)) * spacing) * input_3.shape.xy);
    vec2 _e11 = widget_offset(input_3);
    float _e14 = pixel_size(_e11.x);
    float _e15 = line_coverage(p_2.x, _e14);
    float _e18 = pixel_size(_e11.y);
    float _e19 = line_coverage(p_2.y, _e18);
    return max(_e15, _e19);
}

void main() {
    VertexOutput input_ = VertexOutput(gl_FragCoord, _vs2fs_location0, _vs2fs_location1, _vs2fs_location2);
    vec2 _e1 = widget_offset(input_);
    float _e3 = pixel_size(_e1.x);
    float _e5 = line_coverage(_e1.x, _e3);
    float _e7 = line_coverage(_e1.y, _e3);
    float centre = max(_e5, _e7);
    float _e10 = grid_lines(input_, 0.25);
    float _e14 = grid_lines(input_, 0.05);
    float grid = max(max((_e10 * 0.4), (_e14 * 0.15)), (centre * 0.5));
    float _e26 = widget_box_coverage(input_);
    vec4 _e29 = present(vec4(input_.color.xyz, ((input_.color.w * grid) * _e26)));
    _fs2p_location0 = _e29;
    return;
}

