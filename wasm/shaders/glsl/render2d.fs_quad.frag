#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_quad) by tools/wgsl_to_glsl - do not edit.

precision highp float;
precision highp int;

struct Quad {
    vec4 position;
    vec2 offset;
    vec2 size;
    vec4 color;
    vec4 params;
    uint kind;
};
struct Uniforms {
    vec2 viewSize;
    float time;
    float padding;
    vec2 atlasSize;
    float sdfPxRange;
    float analyzerBins;
};
struct QuadPixel {
    vec2 offset;
    vec2 size;
    vec2 uv;
    float pixel;
    vec4 color;
    vec4 params;
};
layout(std140) uniform Uniforms_block_0Fragment { Uniforms _group_0_binding_0_fs; };

uniform highp sampler2D _group_0_binding_2_fs;

smooth in vec2 _vs2fs_location0;
flat in vec2 _vs2fs_location1;
flat in vec4 _vs2fs_location2;
flat in vec4 _vs2fs_location3;
flat in uint _vs2fs_location4;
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
    vec2 q_8 = ((abs(p) - half_size) + vec2(radius));
    float d_2 = ((length(max(q_8, vec2(0.0))) + min(max(q_8.x, q_8.y), 0.0)) - radius);
    float _e19 = edge_coverage(d_2, pixel_1);
    return _e19;
}

float span_coverage(float p_1, float half_size_1, float pixel_2) {
    float overlap = (min((p_1 + (pixel_2 * 0.5)), half_size_1) - max((p_1 - (pixel_2 * 0.5)), -(half_size_1)));
    return clamp((overlap / pixel_2), 0.0, 1.0);
}

vec4 shape_color(QuadPixel q) {
    float d_1 = 0.0;
    float radius_1 = q.params.x;
    vec2 corner = ((abs(q.offset) - (q.size * 0.5)) + vec2(radius_1));
    d_1 = ((length(max(corner, vec2(0.0))) + min(max(corner.x, corner.y), 0.0)) - radius_1);
    if ((q.params.y > 0.0)) {
        float _e27 = d_1;
        d_1 = (abs(_e27) - (q.params.y * 0.5));
    }
    float _e38 = d_1;
    float _e40 = edge_coverage(_e38, q.pixel);
    vec4 _e43 = present(vec4(q.color.xyz, (q.color.w * _e40)));
    return _e43;
}

vec4 stroke_color(QuadPixel q_1) {
    float _e12 = edge_coverage((abs(q_1.offset.y) - q_1.params.x), q_1.pixel);
    vec4 _e15 = present(vec4(q_1.color.xyz, (q_1.color.w * _e12)));
    return _e15;
}

vec4 glyph_color(QuadPixel q_2) {
    float coverage = 0.0;
    int i = 0;
    vec2 uv = mix(q_2.params.xy, q_2.params.zw, q_2.uv);
    vec2 uv_per_pixel = ((q_2.pixel * (q_2.params.zw - q_2.params.xy)) / q_2.size);
    vec2 _e18 = _group_0_binding_0_fs.atlasSize;
    vec2 texels_per_pixel = (uv_per_pixel * _e18);
    float _e22 = _group_0_binding_0_fs.sdfPxRange;
    float range = max((_e22 / max((0.5 * (texels_per_pixel.x + texels_per_pixel.y)), 0.0001)), 1.0);
    bool loop_init = true;
    while(true) {
        if (!loop_init) {
            int _e75 = i;
            i = (_e75 + 1);
        }
        loop_init = false;
        int _e37 = i;
        if ((_e37 < 9)) {
        } else {
            break;
        }
        {
            int _e40 = i;
            int _e46 = i;
            vec2 ninth = (vec2(float(((_e40 - 3 * (_e40 / 3)) - 1)), float(((_e46 / 3) - 1))) / vec2(3.0));
            vec4 _e61 = textureLod(_group_0_binding_2_fs, vec2((uv + (ninth * uv_per_pixel))), 0.0);
            float d_3 = _e61.x;
            float _e63 = coverage;
            coverage = (_e63 + clamp((((range * 3.0) * (d_3 - 0.5)) + 0.5), 0.0, 1.0));
        }
    }
    float _e82 = coverage;
    vec4 _e87 = present(vec4(q_2.color.xyz, ((q_2.color.w * _e82) / 9.0)));
    return _e87;
}

float widget_box_coverage(QuadPixel q_3) {
    float _e8 = span_coverage(q_3.offset.x, (q_3.size.x * 0.5), q_3.pixel);
    float _e16 = span_coverage(q_3.offset.y, (q_3.size.y * 0.5), q_3.pixel);
    return (_e8 * _e16);
}

vec4 slider_track_color(QuadPixel q_4) {
    vec2 uv_1 = q_4.uv;
    float depth = max((0.15 * min(q_4.size.x, q_4.size.y)), 1.0);
    vec2 from_start = clamp(((uv_1 * q_4.size) / vec2(depth)), vec2(0.0), vec2(1.0));
    vec2 from_end = clamp((((vec2(1.0) - uv_1) * q_4.size) / vec2(depth)), vec2(0.0), vec2(1.0));
    float shadow = (((1.0 - from_start.y) * 0.3) + ((1.0 - from_start.x) * 0.2));
    float highlight = (((1.0 - from_end.y) * 0.15) + ((1.0 - from_end.x) * 0.1));
    vec3 rgb = min(vec3(1.0), ((q_4.color.xyz * (1.0 - shadow)) + vec3(highlight)));
    float _e66 = widget_box_coverage(q_4);
    vec4 _e69 = present(vec4(rgb, (q_4.color.w * _e66)));
    return _e69;
}

vec4 slider_fill_color(QuadPixel q_5) {
    vec2 uv_2 = q_5.uv;
    float gradient = (1.2 - (uv_2.y * 0.4));
    float _e12 = _group_0_binding_0_fs.time;
    float shimmer = ((sin(((uv_2.x * 20.0) + (_e12 * 2.0))) * 0.05) + 1.0);
    vec3 rgb_1 = min(vec3(1.0), ((q_5.color.xyz * gradient) * shimmer));
    float _e30 = widget_box_coverage(q_5);
    vec4 _e33 = present(vec4(rgb_1, (q_5.color.w * _e30)));
    return _e33;
}

vec4 slider_handle_color(QuadPixel q_6) {
    vec2 p_2 = q_6.offset;
    vec2 half_size_2 = (q_6.size * 0.5);
    float _e9 = rounded_box_coverage(p_2, half_size_2, min(half_size_2.x, half_size_2.y), q_6.pixel);
    vec2 centred = (q_6.uv - vec2(0.5));
    float metallic = ((sin(((atan(centred.y, centred.x) * 2.0) + 1.0)) * 0.15) + 0.85);
    float facing = max(0.0, (dot(centred, vec2(-0.70710677, -0.70710677)) / max(length(centred), 0.0001)));
    vec3 rgb_2 = min(vec3(1.0), ((q_6.color.xyz * metallic) + vec3(((facing * facing) * 0.4))));
    vec4 _e51 = present(vec4(rgb_2, (q_6.color.w * _e9)));
    return _e51;
}

QuadPixel quad_pixel(Quad input_1) {
    QuadPixel q_7 = QuadPixel(vec2(0.0), vec2(0.0), vec2(0.0), 0.0, vec4(0.0), vec4(0.0));
    q_7.offset = input_1.offset;
    q_7.size = input_1.size;
    q_7.uv = clamp(((input_1.offset / input_1.size) + vec2(0.5)), vec2(0.0), vec2(1.0));
    float _e21 = pixel_size(input_1.offset.y);
    q_7.pixel = _e21;
    q_7.color = input_1.color;
    q_7.params = input_1.params;
    QuadPixel _e26 = q_7;
    return _e26;
}

void main() {
    Quad input_ = Quad(gl_FragCoord, _vs2fs_location0, _vs2fs_location1, _vs2fs_location2, _vs2fs_location3, _vs2fs_location4);
    QuadPixel _e1 = quad_pixel(input_);
    switch(input_.kind) {
        case 25u: {
            vec4 _e3 = glyph_color(_e1);
            _fs2p_location0 = _e3;
            return;
        }
        case 23u: {
            vec4 _e4 = shape_color(_e1);
            _fs2p_location0 = _e4;
            return;
        }
        case 24u: {
            vec4 _e5 = stroke_color(_e1);
            _fs2p_location0 = _e5;
            return;
        }
        case 3u: {
            vec4 _e6 = slider_track_color(_e1);
            _fs2p_location0 = _e6;
            return;
        }
        case 4u: {
            vec4 _e7 = slider_fill_color(_e1);
            _fs2p_location0 = _e7;
            return;
        }
        case 5u: {
            vec4 _e8 = slider_handle_color(_e1);
            _fs2p_location0 = _e8;
            return;
        }
        default: {
            vec4 _e10 = present(input_.color);
            _fs2p_location0 = _e10;
            return;
        }
    }
}

