#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_progress_bar) by tools/wgsl_to_glsl - do not edit.

precision highp float;
precision highp int;

struct VertexOutput {
    vec4 position;
    vec2 texcoord;
    vec4 color;
    vec4 shape;
};
struct Uniforms {
    vec2 viewSize;
    float time;
    float padding;
    vec2 atlasSize;
    float sdfPxRange;
    float analyzerBins;
};
layout(std140) uniform Uniforms_block_0Fragment { Uniforms _group_0_binding_0_fs; };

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
    float _e9 = _group_0_binding_0_fs.time;
    float stripe = fract((((_e1.x + (_e1.y * 0.5)) - (_e9 * 0.5)) / 0.1));
    float stripes = (1.0 - smoothstep(0.0, 0.1, abs((stripe - 0.5))));
    float gradient = (1.0 - (_e1.y * 0.3));
    vec3 rgb = (min(vec3(1.0), (input_.color.xyz + vec3((stripes * 0.15)))) * gradient);
    float _e41 = widget_box_coverage(input_);
    vec4 _e44 = present(vec4(rgb, (input_.color.w * _e41)));
    _fs2p_location0 = _e44;
    return;
}

