#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_panel_background) by tools/wgsl_to_glsl - do not edit.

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

void main() {
    VertexOutput input_ = VertexOutput(gl_FragCoord, _vs2fs_location0, _vs2fs_location1, _vs2fs_location2);
    float alpha = 1.0;
    bool local = false;
    vec4 color = vec4(0.0);
    float edgeX = min(input_.texcoord.x, (1.0 - input_.texcoord.x));
    float edgeY = min(input_.texcoord.y, (1.0 - input_.texcoord.y));
    if ((edgeX < 0.08)) {
        local = (edgeY < 0.08);
    } else {
        local = false;
    }
    bool _e23 = local;
    if (_e23) {
        float cornerDist = distance(vec2(edgeX, edgeY), vec2(0.08, 0.08));
        alpha = smoothstep(0.08, (0.08 - 0.01), cornerDist);
    }
    float gradient = (1.0 - (input_.texcoord.y * 0.1));
    float innerShadow = min(edgeX, edgeY);
    float shadowIntensity = smoothstep(0.0, 0.05, innerShadow);
    color = input_.color;
    float _e44 = color.x;
    color.x = ((_e44 * gradient) * (0.9 + (shadowIntensity * 0.1)));
    float _e53 = color.y;
    color.y = ((_e53 * gradient) * (0.9 + (shadowIntensity * 0.1)));
    float _e62 = color.z;
    color.z = ((_e62 * gradient) * (0.9 + (shadowIntensity * 0.1)));
    float _e71 = color.w;
    float _e72 = alpha;
    color.w = (_e71 * _e72);
    vec4 _e74 = color;
    _fs2p_location0 = _e74;
    return;
}

