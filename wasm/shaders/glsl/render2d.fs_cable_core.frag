#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_cable_core) by tools/wgsl_to_glsl - do not edit.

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

float cable_distance(float along, float across, vec4 shape) {
    float past = 0.0;
    past = max(max(-(along), (along - shape.y)), 0.0);
    if ((shape.z > 0.0)) {
        float from_dash = abs((along - (shape.z * roundEven((along / shape.z)))));
        float _e20 = past;
        past = max(_e20, (from_dash - (shape.z * 0.25)));
    }
    float _e26 = past;
    return length(vec2(max(_e26, 0.0), across));
}

float cable_core_coverage(float d, float half_width, float pixel) {
    float drawn = max(half_width, (pixel * 0.5));
    return (clamp((0.5 - ((d - drawn) / pixel)), 0.0, 1.0) * (half_width / drawn));
}

void main() {
    VertexOutput input_ = VertexOutput(gl_FragCoord, _vs2fs_location0, _vs2fs_location1, _vs2fs_location2);
    float half_width_1 = input_.shape.x;
    float _e5 = pixel_size(input_.texcoord.y);
    float _e11 = cable_distance(input_.texcoord.x, input_.texcoord.y, input_.shape);
    float _e12 = cable_core_coverage(_e11, half_width_1, _e5);
    if ((_e12 <= 0.0)) {
        discard;
    }
    float across_1 = clamp((input_.texcoord.y / max(half_width_1, _e5)), -1.0, 1.0);
    float shade = (1.0 - ((0.35 * across_1) * across_1));
    float _e33 = _group_0_binding_0_fs.time;
    float pulse = ((sin(((input_.texcoord.x * 0.05) - (_e33 * 5.0))) * 0.5) + 0.5);
    vec3 lit = ((input_.color.xyz * shade) + vec3(((pulse * 0.1) * shade)));
    vec4 _e54 = present(vec4(lit, (input_.color.w * _e12)));
    _fs2p_location0 = _e54;
    return;
}

