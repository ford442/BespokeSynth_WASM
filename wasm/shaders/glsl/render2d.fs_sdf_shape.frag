#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_sdf_shape) by tools/wgsl_to_glsl - do not edit.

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

void main() {
    VertexOutput input_ = VertexOutput(gl_FragCoord, _vs2fs_location0, _vs2fs_location1, _vs2fs_location2);
    float d = 0.0;
    float _e3 = fwidth(input_.texcoord.x);
    float aa = max(_e3, 0.0001);
    vec2 halfSize = input_.shape.xy;
    float radius = input_.shape.z;
    vec2 q = ((abs(input_.texcoord) - halfSize) + vec2(radius));
    d = ((length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0)) - radius);
    if ((input_.shape.w > 0.0)) {
        float _e31 = d;
        d = (abs(_e31) - (input_.shape.w * 0.5));
    }
    float _e38 = d;
    float coverage = clamp((0.5 - (_e38 / aa)), 0.0, 1.0);
    if ((coverage <= 0.0)) {
        discard;
    }
    vec4 _e53 = present(vec4(input_.color.xyz, (input_.color.w * coverage)));
    _fs2p_location0 = _e53;
    return;
}

