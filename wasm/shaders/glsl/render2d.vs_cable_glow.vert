#version 300 es
// Generated from wasm/shaders/render2d.wgsl (vs_cable_glow) by tools/wgsl_to_glsl - do not edit.

precision highp float;
precision highp int;

struct CableInstance {
    vec4 ends;
    vec4 normals;
    vec2 along;
    vec3 shape;
    vec4 color;
};
struct CableStrip {
    vec4 position;
    vec2 at;
    vec3 shape;
    vec4 color;
};
struct Uniforms {
    vec2 viewSize;
    float time;
    float padding;
    vec2 atlasSize;
    float sdfPxRange;
    float analyzerBins;
};
layout(std140) uniform Uniforms_block_0Vertex { Uniforms _group_0_binding_0_vs; };

layout(location = 0) in vec4 _p2vs_location0;
layout(location = 1) in vec4 _p2vs_location1;
layout(location = 2) in vec2 _p2vs_location2;
layout(location = 3) in vec3 _p2vs_location3;
layout(location = 4) in vec4 _p2vs_location4;
smooth out vec2 _vs2fs_location0;
flat out vec3 _vs2fs_location1;
flat out vec4 _vs2fs_location2;

vec4 clip_position(vec2 p) {
    float _e5 = _group_0_binding_0_vs.viewSize.x;
    float _e15 = _group_0_binding_0_vs.viewSize.y;
    return vec4((((p.x / _e5) * 2.0) - 1.0), (1.0 - ((p.y / _e15) * 2.0)), 0.0, 1.0);
}

CableStrip cable_vertex(CableInstance instance_1, uint index_1, float reach) {
    vec2 position = vec2(0.0);
    float along = 0.0;
    CableStrip output_ = CableStrip(vec4(0.0), vec2(0.0), vec3(0.0), vec4(0.0));
    float extent = ((instance_1.shape.x * reach) + 1.5);
    float side = (((index_1 & 1u) != 0u) ? -1.0 : 1.0);
    vec2 direction = ((instance_1.ends.zw - instance_1.ends.xy) / vec2((instance_1.along.y - instance_1.along.x)));
    if (((index_1 & 2u) == 0u)) {
        float cap = ((instance_1.along.x <= 0.0) ? extent : 0.0);
        position = ((instance_1.ends.xy - (direction * cap)) + (instance_1.normals.xy * (side * extent)));
        along = (instance_1.along.x - cap);
    } else {
        float cap_1 = ((instance_1.along.y >= instance_1.shape.y) ? extent : 0.0);
        position = ((instance_1.ends.zw + (direction * cap_1)) + (instance_1.normals.zw * (side * extent)));
        along = (instance_1.along.y + cap_1);
    }
    vec2 _e72 = position;
    vec4 _e73 = clip_position(_e72);
    output_.position = _e73;
    float _e75 = along;
    output_.at = vec2(_e75, (side * extent));
    output_.shape = instance_1.shape;
    output_.color = instance_1.color;
    CableStrip _e82 = output_;
    return _e82;
}

void main() {
    CableInstance instance = CableInstance(_p2vs_location0, _p2vs_location1, _p2vs_location2, _p2vs_location3, _p2vs_location4);
    uint index = uint(gl_VertexID);
    CableStrip _e3 = cable_vertex(instance, index, 3.0);
    gl_Position = _e3.position;
    _vs2fs_location0 = _e3.at;
    _vs2fs_location1 = _e3.shape;
    _vs2fs_location2 = _e3.color;
    return;
}

