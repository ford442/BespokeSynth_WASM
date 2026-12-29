#version 300 es
// Generated from wasm/shaders/render2d.wgsl (vs_quad) by tools/wgsl_to_glsl - do not edit.

precision highp float;
precision highp int;

struct QuadInstance {
    vec4 rect;
    vec4 params;
    vec4 color;
    uint kind;
};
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
const uint KIND_SOLID = 0u;
const uint KIND_SHAPE = 23u;
const uint KIND_STROKE = 24u;
const uint KIND_TEXT = 25u;

layout(std140) uniform Uniforms_block_0Vertex { Uniforms _group_0_binding_0_vs; };

layout(location = 0) in vec4 _p2vs_location0;
layout(location = 1) in vec4 _p2vs_location1;
layout(location = 2) in vec4 _p2vs_location2;
layout(location = 3) in uint _p2vs_location3;
smooth out vec2 _vs2fs_location0;
flat out vec2 _vs2fs_location1;
flat out vec4 _vs2fs_location2;
flat out vec4 _vs2fs_location3;
flat out uint _vs2fs_location4;

vec4 clip_position(vec2 p) {
    float _e5 = _group_0_binding_0_vs.viewSize.x;
    float _e15 = _group_0_binding_0_vs.viewSize.y;
    return vec4((((p.x / _e5) * 2.0) - 1.0), (1.0 - ((p.y / _e15) * 2.0)), 0.0, 1.0);
}

Quad quad_vertex(QuadInstance instance_1, uint index_1) {
    Quad output_ = Quad(vec4(0.0), vec2(0.0), vec2(0.0), vec4(0.0), vec4(0.0), 0u);
    float margin = 1.0;
    bool local = false;
    vec2 corner = vec2(0.0);
    uint kind = (instance_1.kind & 65535u);
    bool right = ((index_1 & 1u) != 0u);
    bool bottom = ((index_1 & 2u) != 0u);
    vec2 side = vec2((right ? 1.0 : -1.0), (bottom ? 1.0 : -1.0));
    output_.color = instance_1.color;
    output_.params = instance_1.params;
    output_.kind = kind;
    if ((kind == KIND_STROKE)) {
        vec2 run = (instance_1.rect.zw - instance_1.rect.xy);
        float run_length = length(run);
        vec2 direction = (run / vec2(run_length));
        float extent = (instance_1.params.x + 1.0);
        vec2 end = (right ? instance_1.rect.zw : instance_1.rect.xy);
        vec4 _e54 = clip_position((end + (vec2(-(direction.y), direction.x) * (side.y * extent))));
        output_.position = _e54;
        output_.offset = (side * vec2((run_length * 0.5), extent));
        output_.size = vec2(run_length, (instance_1.params.x * 2.0));
        Quad _e66 = output_;
        return _e66;
    }
    if (!((kind == KIND_SOLID))) {
        local = (kind == KIND_TEXT);
    } else {
        local = true;
    }
    bool _e77 = local;
    if (_e77) {
        margin = 0.0;
    } else {
        if ((kind == KIND_SHAPE)) {
            margin = ((instance_1.params.y * 0.5) + 1.5);
        }
    }
    vec2 size = (instance_1.rect.zw - instance_1.rect.xy);
    output_.size = size;
    float _e96 = margin;
    output_.offset = (side * ((size * 0.5) + vec2(_e96)));
    float _e106 = margin;
    corner = (mix(instance_1.rect.xy, instance_1.rect.zw, bvec2(right, bottom)) + (side * _e106));
    uint turn = (instance_1.kind >> 16u);
    if ((turn != 0u)) {
        float angle = (float(turn) * 9.58738e-5);
        float c = cos(angle);
        float s = sin(angle);
        float _e129 = output_.offset.x;
        float _e133 = output_.offset.y;
        float _e138 = output_.offset.x;
        float _e142 = output_.offset.y;
        corner = (((instance_1.rect.xy + instance_1.rect.zw) * 0.5) + vec2(((_e129 * c) - (_e133 * s)), ((_e138 * s) + (_e142 * c))));
    }
    vec2 _e148 = corner;
    vec4 _e149 = clip_position(_e148);
    output_.position = _e149;
    Quad _e150 = output_;
    return _e150;
}

void main() {
    QuadInstance instance = QuadInstance(_p2vs_location0, _p2vs_location1, _p2vs_location2, _p2vs_location3);
    uint index = uint(gl_VertexID);
    Quad _e2 = quad_vertex(instance, index);
    gl_Position = _e2.position;
    _vs2fs_location0 = _e2.offset;
    _vs2fs_location1 = _e2.size;
    _vs2fs_location2 = _e2.color;
    _vs2fs_location3 = _e2.params;
    _vs2fs_location4 = _e2.kind;
    return;
}

