#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_widget) by tools/wgsl_to_glsl - do not edit.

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
const float PI = 3.1415927;
const float TWO_PI = 6.2831855;
const float HDR_PEAK = 1.6;

layout(std140) uniform Uniforms_block_0Fragment { Uniforms _group_0_binding_0_fs; };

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

vec4 present_vivid(vec4 color_1) {
    if (true) {
        return color_1;
    }
    if (false) {
        return color_1;
    }
    float brightest = max(color_1.x, max(color_1.y, color_1.z));
    return vec4((color_1.xyz * mix(1.0, HDR_PEAK, smoothstep(0.4, 0.8, brightest))), color_1.w);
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
    vec2 q_24 = ((abs(p) - half_size) + vec2(radius));
    float d_1 = ((length(max(q_24, vec2(0.0))) + min(max(q_24.x, q_24.y), 0.0)) - radius);
    float _e19 = edge_coverage(d_1, pixel_1);
    return _e19;
}

float span_coverage(float p_1, float half_size_1, float pixel_2) {
    float overlap = (min((p_1 + (pixel_2 * 0.5)), half_size_1) - max((p_1 - (pixel_2 * 0.5)), -(half_size_1)));
    return clamp((overlap / pixel_2), 0.0, 1.0);
}

float line_coverage(float p_2, float pixel_3) {
    return clamp((1.0 - (abs(p_2) / pixel_3)), 0.0, 1.0);
}

float widget_box_coverage(QuadPixel q) {
    float _e8 = span_coverage(q.offset.x, (q.size.x * 0.5), q.pixel);
    float _e16 = span_coverage(q.offset.y, (q.size.y * 0.5), q.pixel);
    return (_e8 * _e16);
}

float widget_corner_coverage(QuadPixel q_1, float fraction) {
    float _e13 = rounded_box_coverage(q_1.offset, (q_1.size * 0.5), (fraction * min(q_1.size.x, q_1.size.y)), q_1.pixel);
    return _e13;
}

float grid_lines(QuadPixel q_2, float spacing) {
    vec2 cell = (((q_2.offset / q_2.size) + vec2(0.5)) / vec2(spacing));
    vec2 p_3 = (((cell - roundEven(cell)) * spacing) * q_2.size);
    float _e17 = line_coverage(p_3.x, q_2.pixel);
    float _e20 = line_coverage(p_3.y, q_2.pixel);
    return max(_e17, _e20);
}

vec4 knob_highlight_color(QuadPixel q_3) {
    vec2 p_4 = q_3.offset;
    float radius_1 = (0.5 * min(q_3.size.x, q_3.size.y));
    float _e12 = edge_coverage((length(p_4) - radius_1), q_3.pixel);
    float highlight = max(0.0, (dot(p_4, vec2(-0.70710677, -0.70710677)) / max(length(p_4), 0.0001)));
    float rim = smoothstep(0.6, 1.0, (length(p_4) / max(radius_1, 0.0001)));
    vec3 rgb = ((q_3.color.xyz + vec3((highlight * 0.3))) * (1.0 - (rim * 0.3)));
    vec4 _e45 = present(vec4(rgb, (q_3.color.w * _e12)));
    return _e45;
}

vec4 dial_ticks_color(QuadPixel q_4) {
    vec2 p_5 = q_4.offset;
    float size = min(q_4.size.x, q_4.size.y);
    float angle = atan(p_5.x, -(p_5.y));
    float nearest = (clamp(roundEven((angle / 0.4712389)), -5.0, 5.0) * 0.4712389);
    vec2 direction = vec2(sin(nearest), -(cos(nearest)));
    float along = dot(p_5, direction);
    float across = ((p_5.x * direction.y) - (p_5.y * direction.x));
    vec2 half_size_2 = vec2((size * 0.03), max((size * 0.01), (q_4.pixel * 0.5)));
    float _e45 = rounded_box_coverage(vec2((along - (size * 0.45)), across), half_size_2, 0.0, q_4.pixel);
    vec4 _e52 = present(vec4(q_4.color.xyz, (q_4.color.w * _e45)));
    return _e52;
}

vec4 vu_meter_color(QuadPixel q_5) {
    vec2 uv_2 = q_5.uv;
    float gradient = (1.0 - (uv_2.y * 0.3));
    float _e12 = widget_box_coverage(q_5);
    vec4 _e15 = present_vivid(vec4((q_5.color.xyz * gradient), (q_5.color.w * _e12)));
    return _e15;
}

vec4 button_color(QuadPixel q_6) {
    vec2 uv_3 = q_6.uv;
    float top_light = ((1.0 - smoothstep(0.0, 0.2, uv_3.y)) * 0.25);
    float bottom_dark = ((1.0 - smoothstep(0.0, 0.2, (1.0 - uv_3.y))) * 0.3);
    vec3 rgb_1 = clamp((q_6.color.xyz + vec3((top_light - bottom_dark))), vec3(0.0), vec3(1.0));
    float _e33 = widget_corner_coverage(q_6, 0.15);
    vec4 _e36 = present(vec4(rgb_1, (q_6.color.w * _e33)));
    return _e36;
}

vec4 button_hover_color(QuadPixel q_7) {
    float _e3 = _group_0_binding_0_fs.time;
    float pulse = ((sin((_e3 * 3.0)) * 0.1) + 0.9);
    vec2 uv_4 = q_7.uv;
    float edge = min(min(uv_4.x, (1.0 - uv_4.x)), min(uv_4.y, (1.0 - uv_4.y)));
    float glow = (1.0 - smoothstep(0.0, 0.15, edge));
    vec3 rgb_2 = min(vec3(1.0), ((q_7.color.xyz * pulse) + (vec3(0.2, 0.2, 0.3) * glow)));
    float _e43 = widget_corner_coverage(q_7, 0.15);
    vec4 _e46 = present(vec4(rgb_2, (q_7.color.w * _e43)));
    return _e46;
}

vec4 toggle_switch_color(QuadPixel q_8) {
    vec2 p_6 = q_8.offset;
    float half_height = (q_8.size.y * 0.3);
    vec2 half_size_3 = vec2(max(((q_8.size.x * 0.5) - (q_8.size.y * 0.2)), half_height), half_height);
    float _e18 = rounded_box_coverage(p_6, half_size_3, half_height, q_8.pixel);
    float shade = (0.8 + (smoothstep(-(half_height), (-(half_height) * 0.67), p_6.y) * 0.2));
    vec4 _e36 = present(vec4((q_8.color.xyz * shade), (q_8.color.w * _e18)));
    return _e36;
}

vec4 toggle_thumb_color(QuadPixel q_9) {
    vec2 p_7 = q_9.offset;
    float radius_2 = (0.45 * min(q_9.size.x, q_9.size.y));
    float _e12 = edge_coverage((length(p_7) - radius_2), q_9.pixel);
    float gradient_1 = (1.2 - (q_9.uv.y * 0.4));
    float facing = max(0.0, (dot(p_7, vec2(-0.5812382, -0.81373346)) / max(length(p_7), 0.0001)));
    vec3 rgb_3 = min(vec3(1.0), ((q_9.color.xyz * gradient_1) + vec3((pow(facing, 1.5) * 0.4))));
    vec4 _e45 = present(vec4(rgb_3, (q_9.color.w * _e12)));
    return _e45;
}

vec4 adsr_grid_color(QuadPixel q_10) {
    float _e2 = grid_lines(q_10, 0.25);
    float _e11 = widget_box_coverage(q_10);
    vec4 _e14 = present(vec4((q_10.color.xyz + vec3((_e2 * 0.15))), (q_10.color.w * _e11)));
    return _e14;
}

vec4 spectrum_bar_color(vec2 uv, vec4 baseColor) {
    vec4 color_2 = vec4(0.0);
    float heightGradient = uv.y;
    color_2 = baseColor;
    if ((heightGradient > 0.8)) {
        float t = ((heightGradient - 0.8) / 0.2);
        color_2.x = 1.0;
        color_2.y = max(0.0, (1.0 - (t * 0.7)));
        color_2.z = 0.1;
    } else {
        if ((heightGradient > 0.5)) {
            float t_1 = ((heightGradient - 0.5) / 0.3);
            color_2.x = (0.5 + (t_1 * 0.5));
            color_2.y = 1.0;
            color_2.z = 0.1;
        } else {
            color_2.x = 0.2;
            color_2.y = (0.5 + heightGradient);
            color_2.z = 0.2;
        }
    }
    float leftHighlight = (smoothstep(0.0, 0.2, uv.x) * 0.2);
    float rightShadow = (smoothstep(0.0, 0.2, (1.0 - uv.x)) * 0.15);
    vec4 _e59 = color_2;
    float _e66 = color_2.w;
    return vec4(min(vec3(1.0), (_e59.xyz + vec3((leftHighlight - rightShadow)))), _e66);
}

vec4 spectrum_bar_widget_color(QuadPixel q_11) {
    vec4 _e3 = spectrum_bar_color(q_11.uv, q_11.color);
    float _e6 = widget_box_coverage(q_11);
    vec4 _e9 = present(vec4(_e3.xyz, (_e3.w * _e6)));
    return _e9;
}

vec4 spectrum_peak_color(float v_1, vec4 baseColor_1) {
    float dist = abs((v_1 - 0.5));
    float core = (1.0 - smoothstep(0.0, 0.15, dist));
    float glow_1 = ((1.0 - smoothstep(0.0, 0.4, dist)) * 0.3);
    return vec4(baseColor_1.xyz, (baseColor_1.w * min((core + glow_1), 1.0)));
}

vec4 spectrum_peak_widget_color(QuadPixel q_12) {
    vec4 _e4 = spectrum_peak_color(q_12.uv.y, q_12.color);
    float _e7 = widget_box_coverage(q_12);
    vec4 _e10 = present(vec4(_e4.xyz, (_e4.w * _e7)));
    return _e10;
}

vec4 panel_background_color(QuadPixel q_13) {
    vec2 uv_5 = q_13.uv;
    float size_1 = min(q_13.size.x, q_13.size.y);
    float gradient_2 = (1.0 - (uv_5.y * 0.1));
    float inside = min((min(uv_5.x, (1.0 - uv_5.x)) * q_13.size.x), (min(uv_5.y, (1.0 - uv_5.y)) * q_13.size.y));
    float shade_1 = (0.9 + (smoothstep(0.0, max((size_1 * 0.05), 1.0), inside) * 0.1));
    float _e46 = widget_corner_coverage(q_13, 0.08);
    vec4 _e49 = present(vec4(((q_13.color.xyz * gradient_2) * shade_1), (q_13.color.w * _e46)));
    return _e49;
}

vec4 panel_bordered_color(QuadPixel q_14) {
    vec2 p_8 = q_14.offset;
    float size_2 = min(q_14.size.x, q_14.size.y);
    float radius_3 = (size_2 * 0.06);
    float border = max((size_2 * 0.015), q_14.pixel);
    vec2 half_size_4 = (q_14.size * 0.5);
    float _e17 = rounded_box_coverage(p_8, half_size_4, radius_3, q_14.pixel);
    float _e24 = rounded_box_coverage(p_8, (half_size_4 - vec2(border)), max((radius_3 - border), 0.0), q_14.pixel);
    vec3 rgb_4 = min(vec3(1.0), (q_14.color.xyz + vec3((0.3 * (1.0 - _e24)))));
    vec4 _e40 = present(vec4(rgb_4, (q_14.color.w * _e17)));
    return _e40;
}

vec4 progress_bar_color(QuadPixel q_15) {
    vec2 uv_6 = q_15.uv;
    float _e9 = _group_0_binding_0_fs.time;
    float stripe = fract((((uv_6.x + (uv_6.y * 0.5)) - (_e9 * 0.5)) / 0.1));
    float stripes = (1.0 - smoothstep(0.0, 0.1, abs((stripe - 0.5))));
    float gradient_3 = (1.0 - (uv_6.y * 0.3));
    vec3 rgb_5 = (min(vec3(1.0), (q_15.color.xyz + vec3((stripes * 0.15)))) * gradient_3);
    float _e41 = widget_box_coverage(q_15);
    vec4 _e44 = present(vec4(rgb_5, (q_15.color.w * _e41)));
    return _e44;
}

vec4 scope_grid_color(QuadPixel q_16) {
    vec2 p_9 = q_16.offset;
    float _e4 = line_coverage(p_9.x, q_16.pixel);
    float _e7 = line_coverage(p_9.y, q_16.pixel);
    float centre = max(_e4, _e7);
    float _e10 = grid_lines(q_16, 0.25);
    float _e14 = grid_lines(q_16, 0.05);
    float grid = max(max((_e10 * 0.4), (_e14 * 0.15)), (centre * 0.5));
    float _e26 = widget_box_coverage(q_16);
    vec4 _e29 = present(vec4(q_16.color.xyz, ((q_16.color.w * grid) * _e26)));
    return _e29;
}

float led_coverage(QuadPixel q_17) {
    vec2 p_10 = q_17.offset;
    float _e12 = edge_coverage((length(p_10) - (0.45 * min(q_17.size.x, q_17.size.y))), q_17.pixel);
    return _e12;
}

float led_highlight(vec2 uv_1) {
    return (1.0 - smoothstep(0.0, 0.15, distance(uv_1, vec2(0.35, 0.35))));
}

vec4 led_on_color(QuadPixel q_18) {
    float _e1 = led_coverage(q_18);
    vec2 uv_7 = q_18.uv;
    float lit = (1.0 - smoothstep(0.0, 0.5, distance(uv_7, vec2(0.5, 0.5))));
    float _e21 = led_highlight(uv_7);
    vec3 rgb_6 = min(vec3(1.0), ((q_18.color.xyz * (0.8 + (lit * 0.2))) + vec3((_e21 * 0.4))));
    vec4 _e31 = present_vivid(vec4(rgb_6, (q_18.color.w * _e1)));
    return _e31;
}

vec4 led_off_color(QuadPixel q_19) {
    float _e1 = led_coverage(q_19);
    float _e7 = led_highlight(q_19.uv);
    vec3 rgb_7 = ((q_19.color.xyz * 0.3) + vec3((_e7 * 0.3)));
    vec4 _e16 = present(vec4(rgb_7, (q_19.color.w * _e1)));
    return _e16;
}

vec4 fader_groove_color(QuadPixel q_20) {
    vec2 p_11 = q_20.offset;
    vec2 half_size_5 = vec2((q_20.size.x * 0.15), (q_20.size.y * 0.5));
    float _e15 = rounded_box_coverage(p_11, half_size_5, min(half_size_5.x, half_size_5.y), q_20.pixel);
    vec4 _e29 = present(vec4((q_20.color.xyz * (0.7 + (q_20.uv.y * 0.3))), (q_20.color.w * _e15)));
    return _e29;
}

vec4 fader_cap_color(QuadPixel q_21) {
    vec2 uv_8 = q_21.uv;
    float metallic = ((sin((uv_8.x * PI)) * 0.15) + 0.85);
    float highlight_1 = ((1.0 - smoothstep(0.0, 0.3, uv_8.y)) * 0.25);
    float grip = (sin(((uv_8.y / 0.12) * TWO_PI)) * 0.05);
    vec3 rgb_8 = min(vec3(1.0), ((q_21.color.xyz * metallic) + vec3((highlight_1 + grip))));
    float _e38 = widget_corner_coverage(q_21, 0.12);
    vec4 _e41 = present(vec4(rgb_8, (q_21.color.w * _e38)));
    return _e41;
}

vec4 mod_wheel_color(QuadPixel q_22) {
    vec2 uv_9 = q_22.uv;
    float ridge = ((sin(((uv_9.y / 0.04) * PI)) * 0.5) + 0.5);
    float lighting = (0.6 + (sin((uv_9.x * PI)) * 0.4));
    vec3 rgb_9 = ((q_22.color.xyz * lighting) * (0.85 + (ridge * 0.15)));
    float _e30 = widget_box_coverage(q_22);
    vec4 _e33 = present(vec4(rgb_9, (q_22.color.w * _e30)));
    return _e33;
}

QuadPixel quad_pixel(Quad input_1) {
    QuadPixel q_23 = QuadPixel(vec2(0.0), vec2(0.0), vec2(0.0), 0.0, vec4(0.0), vec4(0.0));
    q_23.offset = input_1.offset;
    q_23.size = input_1.size;
    q_23.uv = clamp(((input_1.offset / input_1.size) + vec2(0.5)), vec2(0.0), vec2(1.0));
    float _e21 = pixel_size(input_1.offset.y);
    q_23.pixel = _e21;
    q_23.color = input_1.color;
    q_23.params = input_1.params;
    QuadPixel _e26 = q_23;
    return _e26;
}

void main() {
    Quad input_ = Quad(gl_FragCoord, _vs2fs_location0, _vs2fs_location1, _vs2fs_location2, _vs2fs_location3, _vs2fs_location4);
    QuadPixel _e1 = quad_pixel(input_);
    switch(input_.kind) {
        case 1u: {
            vec4 _e3 = knob_highlight_color(_e1);
            _fs2p_location0 = _e3;
            return;
        }
        case 2u: {
            vec4 _e4 = dial_ticks_color(_e1);
            _fs2p_location0 = _e4;
            return;
        }
        case 6u: {
            vec4 _e5 = button_color(_e1);
            _fs2p_location0 = _e5;
            return;
        }
        case 7u: {
            vec4 _e6 = button_hover_color(_e1);
            _fs2p_location0 = _e6;
            return;
        }
        case 8u: {
            vec4 _e7 = toggle_switch_color(_e1);
            _fs2p_location0 = _e7;
            return;
        }
        case 9u: {
            vec4 _e8 = toggle_thumb_color(_e1);
            _fs2p_location0 = _e8;
            return;
        }
        case 10u: {
            vec4 _e9 = vu_meter_color(_e1);
            _fs2p_location0 = _e9;
            return;
        }
        case 11u: {
            vec4 _e10 = adsr_grid_color(_e1);
            _fs2p_location0 = _e10;
            return;
        }
        case 12u: {
            vec4 _e11 = panel_background_color(_e1);
            _fs2p_location0 = _e11;
            return;
        }
        case 13u: {
            vec4 _e12 = panel_bordered_color(_e1);
            _fs2p_location0 = _e12;
            return;
        }
        case 14u: {
            vec4 _e13 = led_on_color(_e1);
            _fs2p_location0 = _e13;
            return;
        }
        case 15u: {
            vec4 _e14 = led_off_color(_e1);
            _fs2p_location0 = _e14;
            return;
        }
        case 16u: {
            vec4 _e15 = spectrum_bar_widget_color(_e1);
            _fs2p_location0 = _e15;
            return;
        }
        case 17u: {
            vec4 _e16 = spectrum_peak_widget_color(_e1);
            _fs2p_location0 = _e16;
            return;
        }
        case 18u: {
            vec4 _e17 = progress_bar_color(_e1);
            _fs2p_location0 = _e17;
            return;
        }
        case 19u: {
            vec4 _e18 = mod_wheel_color(_e1);
            _fs2p_location0 = _e18;
            return;
        }
        case 20u: {
            vec4 _e19 = scope_grid_color(_e1);
            _fs2p_location0 = _e19;
            return;
        }
        case 21u: {
            vec4 _e20 = fader_groove_color(_e1);
            _fs2p_location0 = _e20;
            return;
        }
        case 22u: {
            vec4 _e21 = fader_cap_color(_e1);
            _fs2p_location0 = _e21;
            return;
        }
        default: {
            vec4 _e23 = present(input_.color);
            _fs2p_location0 = _e23;
            return;
        }
    }
}

