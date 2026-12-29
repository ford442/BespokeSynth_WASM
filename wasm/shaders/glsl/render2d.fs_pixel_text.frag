#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_pixel_text) by tools/wgsl_to_glsl - do not edit.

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
const uint FONT_COLS[505] = uint[505](0u, 0u, 0u, 0u, 0u, 0u, 0u, 95u, 0u, 0u, 0u, 7u, 0u, 7u, 0u, 20u, 127u, 20u, 127u, 20u, 36u, 42u, 127u, 42u, 18u, 35u, 19u, 8u, 100u, 98u, 54u, 73u, 85u, 34u, 80u, 0u, 5u, 3u, 0u, 0u, 0u, 28u, 34u, 65u, 0u, 0u, 65u, 34u, 28u, 0u, 20u, 8u, 62u, 8u, 20u, 8u, 8u, 62u, 8u, 8u, 0u, 80u, 48u, 0u, 0u, 8u, 8u, 8u, 8u, 8u, 0u, 96u, 96u, 0u, 0u, 32u, 16u, 8u, 4u, 2u, 62u, 65u, 65u, 65u, 62u, 0u, 66u, 127u, 64u, 0u, 66u, 97u, 81u, 73u, 70u, 33u, 65u, 69u, 75u, 49u, 24u, 20u, 18u, 127u, 16u, 39u, 69u, 69u, 69u, 57u, 60u, 74u, 73u, 73u, 48u, 1u, 113u, 9u, 5u, 3u, 54u, 73u, 73u, 73u, 54u, 6u, 73u, 73u, 41u, 30u, 0u, 54u, 54u, 0u, 0u, 0u, 86u, 54u, 0u, 0u, 8u, 20u, 34u, 65u, 0u, 20u, 20u, 20u, 20u, 20u, 0u, 65u, 34u, 20u, 8u, 2u, 1u, 81u, 9u, 6u, 50u, 73u, 121u, 65u, 62u, 126u, 9u, 9u, 9u, 126u, 127u, 73u, 73u, 73u, 54u, 62u, 65u, 65u, 65u, 34u, 127u, 65u, 65u, 34u, 28u, 127u, 73u, 73u, 73u, 65u, 127u, 9u, 9u, 9u, 1u, 62u, 65u, 73u, 73u, 122u, 127u, 8u, 8u, 8u, 127u, 0u, 65u, 127u, 65u, 0u, 32u, 64u, 65u, 63u, 1u, 127u, 8u, 20u, 34u, 65u, 127u, 64u, 64u, 64u, 64u, 127u, 2u, 4u, 2u, 127u, 127u, 4u, 8u, 16u, 127u, 62u, 65u, 65u, 65u, 62u, 127u, 9u, 9u, 9u, 6u, 62u, 65u, 81u, 33u, 94u, 127u, 9u, 25u, 41u, 70u, 70u, 73u, 73u, 73u, 49u, 1u, 1u, 127u, 1u, 1u, 63u, 64u, 64u, 64u, 63u, 31u, 32u, 64u, 32u, 31u, 63u, 64u, 56u, 64u, 63u, 99u, 20u, 8u, 20u, 99u, 7u, 8u, 112u, 8u, 7u, 97u, 81u, 73u, 69u, 67u, 0u, 127u, 65u, 65u, 0u, 2u, 4u, 8u, 16u, 32u, 0u, 65u, 65u, 127u, 0u, 4u, 2u, 127u, 2u, 4u, 64u, 64u, 64u, 64u, 64u, 0u, 1u, 2u, 4u, 0u, 32u, 84u, 84u, 84u, 120u, 127u, 68u, 68u, 68u, 56u, 56u, 68u, 68u, 68u, 40u, 56u, 68u, 68u, 68u, 127u, 56u, 84u, 84u, 84u, 24u, 8u, 126u, 9u, 1u, 2u, 12u, 82u, 82u, 82u, 62u, 127u, 4u, 4u, 4u, 120u, 0u, 68u, 125u, 64u, 0u, 32u, 64u, 68u, 61u, 0u, 127u, 16u, 40u, 68u, 0u, 0u, 65u, 127u, 64u, 0u, 124u, 4u, 120u, 4u, 120u, 124u, 4u, 4u, 4u, 120u, 56u, 68u, 68u, 68u, 56u, 124u, 36u, 36u, 36u, 24u, 24u, 36u, 36u, 36u, 124u, 124u, 8u, 4u, 4u, 8u, 72u, 84u, 84u, 84u, 36u, 4u, 63u, 68u, 68u, 32u, 60u, 64u, 64u, 64u, 124u, 28u, 32u, 64u, 32u, 28u, 60u, 64u, 48u, 64u, 60u, 68u, 40u, 16u, 40u, 68u, 12u, 80u, 80u, 80u, 60u, 68u, 100u, 84u, 76u, 68u, 0u, 127u, 65u, 65u, 0u, 0u, 65u, 54u, 8u, 0u, 0u, 65u, 65u, 127u, 0u, 8u, 20u, 8u, 20u, 8u, 2u, 7u, 2u, 0u, 0u, 4u, 2u, 3u, 2u, 3u, 2u, 7u, 7u, 7u, 2u, 2u, 7u, 14u, 7u, 2u, 7u, 2u, 2u, 0u, 0u, 0u, 2u, 2u, 7u, 0u);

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

void main() {
    Quad input_ = Quad(gl_FragCoord, _vs2fs_location0, _vs2fs_location1, _vs2fs_location2, _vs2fs_location3, _vs2fs_location4);
    int charIdx = min(max(int((input_.params.x + 0.5)), 0), 100);
    vec2 uv = ((input_.offset / input_.size) + vec2(0.5));
    int px = min(max(int((uv.x * 5.0)), 0), 4);
    int py = min(max(int((uv.y * 7.0)), 0), 6);
    uint colData = FONT_COLS[((charIdx * 5) + px)];
    uint pixelOn = ((colData >> uint(py)) & 1u);
    if ((pixelOn == 0u)) {
        _fs2p_location0 = vec4(0.0, 0.0, 0.0, 0.0);
        return;
    }
    vec4 _e46 = present(input_.color);
    _fs2p_location0 = _e46;
    return;
}

