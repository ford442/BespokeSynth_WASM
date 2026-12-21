#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_panel_bordered) by tools/wgsl_to_glsl - do not edit.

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
    float edge = min(edgeX, edgeY);
    float isBorder = step(edge, 0.02);
    if ((edgeX < 0.06)) {
        local = (edgeY < 0.06);
    } else {
        local = false;
    }
    bool _e26 = local;
    if (_e26) {
        float cornerDist = distance(vec2(edgeX, edgeY), vec2(0.06, 0.06));
        alpha = smoothstep(0.06, (0.06 - 0.01), cornerDist);
    }
    color = input_.color;
    if ((isBorder > 0.5)) {
        float _e39 = color.x;
        color.x = min(1.0, (_e39 + 0.3));
        float _e46 = color.y;
        color.y = min(1.0, (_e46 + 0.3));
        float _e53 = color.z;
        color.z = min(1.0, (_e53 + 0.3));
    }
    float _e60 = color.w;
    float _e61 = alpha;
    color.w = (_e60 * _e61);
    vec4 _e63 = color;
    _fs2p_location0 = _e63;
    return;
}

