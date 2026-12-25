#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_cable_glow) by tools/wgsl_to_glsl - do not edit.

precision highp float;
precision highp int;

struct VertexOutput {
    vec4 position;
    vec2 texcoord;
    vec4 color;
    vec4 shape;
};
const float HDR_PEAK = 1.6;

smooth in vec2 _vs2fs_location0;
smooth in vec4 _vs2fs_location1;
smooth in vec4 _vs2fs_location2;
layout(location = 0) out vec4 _fs2p_location0;

vec4 present_vivid(vec4 color) {
    if (true) {
        return color;
    }
    if (false) {
        return color;
    }
    float brightest = max(color.x, max(color.y, color.z));
    return vec4((color.xyz * mix(1.0, HDR_PEAK, smoothstep(0.4, 0.8, brightest))), color.w);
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

void main() {
    VertexOutput input_ = VertexOutput(gl_FragCoord, _vs2fs_location0, _vs2fs_location1, _vs2fs_location2);
    float half_width = input_.shape.x;
    float _e8 = cable_distance(input_.texcoord.x, input_.texcoord.y, input_.shape);
    float falloff = clamp((1.0 - ((_e8 - half_width) / (half_width * 2.0))), 0.0, 1.0);
    if ((falloff <= 0.0)) {
        discard;
    }
    vec4 _e29 = present_vivid(vec4(input_.color.xyz, (((input_.color.w * 0.4) * falloff) * falloff)));
    _fs2p_location0 = _e29;
    return;
}

