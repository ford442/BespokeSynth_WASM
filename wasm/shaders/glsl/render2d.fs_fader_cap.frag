#version 300 es
// Generated from wasm/shaders/render2d.wgsl (fs_fader_cap) by tools/wgsl_to_glsl - do not edit.

precision highp float;
precision highp int;

struct VertexOutput {
    vec4 position;
    vec2 texcoord;
    vec4 color;
    vec4 shape;
};
const float PI = 3.1415927;
const float TWO_PI = 6.2831855;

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
    if ((edgeX < 0.1)) {
        local = (edgeY < 0.1);
    } else {
        local = false;
    }
    bool _e23 = local;
    if (_e23) {
        float cornerDist = distance(vec2(edgeX, edgeY), vec2(0.1, 0.1));
        alpha = smoothstep(0.1, (0.1 - 0.02), cornerDist);
    }
    float metallic = ((sin((input_.texcoord.x * PI)) * 0.15) + 0.85);
    float highlight = ((1.0 - smoothstep(0.0, 0.3, input_.texcoord.y)) * 0.25);
    float gripLine = (sin(((input_.texcoord.y / 0.12) * TWO_PI)) * 0.05);
    color = input_.color;
    float _e61 = color.x;
    color.x = min(1.0, (((_e61 * metallic) + highlight) + gripLine));
    float _e69 = color.y;
    color.y = min(1.0, (((_e69 * metallic) + highlight) + gripLine));
    float _e77 = color.z;
    color.z = min(1.0, (((_e77 * metallic) + highlight) + gripLine));
    float _e85 = color.w;
    float _e86 = alpha;
    color.w = (_e85 * _e86);
    vec4 _e88 = color;
    _fs2p_location0 = _e88;
    return;
}

