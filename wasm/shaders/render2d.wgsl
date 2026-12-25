// BespokeSynth WASM - 2D Rendering Shader
// WebGPU Shading Language (WGSL)
//
// Canonical source: embedded into the binary at build time by
// scripts/embed_shaders.cmake (generated header: BespokeWasm/generated/WgslSources.inc).
// Edit this file directly; there is no copy in WebGPURenderer.cpp.
//
// The 5x7 pixel font block between the @pixel-font-glyph-data markers is
// generated from wasm/include/BespokeWasm/pixel_font_glyphs.inc by
// scripts/sync_pixel_font_shader.py (npm run sync:font).

// Mathematical constants
const PI: f32 = 3.14159265;
const TWO_PI: f32 = 6.28318530;

struct VertexInput {
    @location(0) position: vec2<f32>,
    @location(1) texcoord: vec2<f32>,
    @location(2) color: vec4<f32>,
    // Per-shape parameters in px (Vertex2D::shape in Renderer2D.h).
    @location(3) shape: vec4<f32>,
};

struct VertexOutput {
    @builtin(position) position: vec4<f32>,
    @location(0) texcoord: vec2<f32>,
    @location(1) color: vec4<f32>,
    @location(2) shape: vec4<f32>,
};

struct Uniforms {
    viewSize: vec2<f32>,
    time: f32,
    padding: f32,
    // SDF text atlas size in texels and its distance range (texels spanned by d = 0..1).
    atlasSize: vec2<f32>,
    sdfPxRange: f32,
    // Number of spectrum bins written by analyzer_fft.wgsl.
    analyzerBins: f32,
};

@group(0) @binding(0) var<uniform> uniforms: Uniforms;

// ============================================================================
// OUTPUT COLOR
// ============================================================================
// What the canvas is presented as: 0 = sRGB, 1 = display-p3, 2 = display-p3 with values above 1.0
// for HDR displays (?color=p3|hdr). WebGPURendererPipelines.cpp replaces this line when it
// creates the module; the checked-in value, and WebGL2, are always 0.
const OUTPUT_COLOR_MODE: u32 = 0u;
// Encoded value a fully lit glow, meter or clip light reaches in mode 2 (1.0 is SDR white).
const HDR_PEAK: f32 = 1.6;

fn srgb_to_linear(c: vec3<f32>) -> vec3<f32> {
    return select(pow((c + vec3<f32>(0.055)) / 1.055, vec3<f32>(2.4)), c / 12.92, c <= vec3<f32>(0.04045));
}

fn linear_to_srgb(c: vec3<f32>) -> vec3<f32> {
    return select(1.055 * pow(c, vec3<f32>(1.0 / 2.4)) - vec3<f32>(0.055), c * 12.92, c <= vec3<f32>(0.0031308));
}

// Every fragment shader returns through present() or present_vivid(). Colors are authored in sRGB;
// on a display-p3 canvas they are converted, so they look the same.
fn present(color: vec4<f32>) -> vec4<f32> {
    if (OUTPUT_COLOR_MODE == 0u) {
        return color;
    }
    let linear = srgb_to_linear(clamp(color.rgb, vec3<f32>(0.0), vec3<f32>(1.0)));
    let p3 = vec3<f32>(
        dot(linear, vec3<f32>(0.8224621, 0.1775380, 0.0)),
        dot(linear, vec3<f32>(0.0331941, 0.9668058, 0.0)),
        dot(linear, vec3<f32>(0.0170827, 0.0723974, 0.9105199))
    );
    return vec4<f32>(linear_to_srgb(clamp(p3, vec3<f32>(0.0), vec3<f32>(1.0))), color.a);
}

// Things that emit light (glow, meters, clip lights) keep their numbers and so land on the wider
// primaries; in HDR what is bright goes past SDR white. Dark greys (unlit segments) do neither.
fn present_vivid(color: vec4<f32>) -> vec4<f32> {
    if (OUTPUT_COLOR_MODE == 0u) {
        return color;
    }
    if (OUTPUT_COLOR_MODE == 1u) {
        return color;
    }
    let brightest = max(color.r, max(color.g, color.b));
    return vec4<f32>(color.rgb * mix(1.0, HDR_PEAK, smoothstep(0.4, 0.8, brightest)), color.a);
}

// ============================================================================
// EDGES
// ============================================================================
// The size of a screen pixel in the units of `v`: the gradient's length, so diagonals are as
// sharp as axis-aligned edges.
fn pixel_size(v: f32) -> f32 {
    return max(length(vec2<f32>(dpdx(v), dpdy(v))), 1e-4);
}

// Coverage of a pixel whose centre is `d` outside (negative: inside) an edge.
fn edge_coverage(d: f32, pixel: f32) -> f32 {
    return clamp(0.5 - d / pixel, 0.0, 1.0);
}

fn rounded_box_coverage(p: vec2<f32>, half_size: vec2<f32>, radius: f32, pixel: f32) -> f32 {
    let q = abs(p) - half_size + vec2<f32>(radius);
    let d = length(max(q, vec2<f32>(0.0))) + min(max(q.x, q.y), 0.0) - radius;
    return edge_coverage(d, pixel);
}

// How much of a pixel centred `p` from the middle of a span the span covers (also when it is
// thinner than the pixel).
fn span_coverage(p: f32, half_size: f32, pixel: f32) -> f32 {
    let overlap = min(p + pixel * 0.5, half_size) - max(p - pixel * 0.5, -half_size);
    return clamp(overlap / pixel, 0.0, 1.0);
}

// A line a pixel wide at 0
fn line_coverage(p: f32, pixel: f32) -> f32 {
    return clamp(1.0 - abs(p) / pixel, 0.0, 1.0);
}

// drawQuad widgets: position inside the widget (0..1), and offset from its middle in px.
fn widget_uv(input: VertexOutput) -> vec2<f32> {
    return clamp(input.texcoord, vec2<f32>(0.0), vec2<f32>(1.0));
}

fn widget_offset(input: VertexOutput) -> vec2<f32> {
    return (input.texcoord - vec2<f32>(0.5)) * input.shape.xy;
}

fn widget_box_coverage(input: VertexOutput) -> f32 {
    let p = widget_offset(input);
    let half_size = input.shape.xy * 0.5;
    return span_coverage(p.x, half_size.x, pixel_size(p.x)) * span_coverage(p.y, half_size.y, pixel_size(p.y));
}

// The widget's box with corners rounded by `fraction` of its short side.
fn widget_corner_coverage(input: VertexOutput, fraction: f32) -> f32 {
    let p = widget_offset(input);
    let radius = fraction * min(input.shape.x, input.shape.y);
    return rounded_box_coverage(p, input.shape.xy * 0.5, radius, pixel_size(p.x));
}

// Lines a pixel wide every `spacing` of the widget, edges included.
fn grid_lines(input: VertexOutput, spacing: f32) -> f32 {
    let cell = input.texcoord / spacing;
    let p = (cell - round(cell)) * spacing * input.shape.xy;
    let offset = widget_offset(input);
    return max(line_coverage(p.x, pixel_size(offset.x)), line_coverage(p.y, pixel_size(offset.y)));
}

// Vertex shader for basic 2D rendering
@vertex
fn vs_main(input: VertexInput) -> VertexOutput {
    var output: VertexOutput;
    
    // Convert from pixel coordinates to clip space (-1 to 1)
    let clipX = (input.position.x / uniforms.viewSize.x) * 2.0 - 1.0;
    let clipY = 1.0 - (input.position.y / uniforms.viewSize.y) * 2.0;
    
    output.position = vec4<f32>(clipX, clipY, 0.0, 1.0);
    output.texcoord = input.texcoord;
    output.color = input.color;
    output.shape = input.shape;

    return output;
}

// Fragment shader for solid color
@fragment
fn fs_solid(input: VertexOutput) -> @location(0) vec4<f32> {
    return present(input.color);
}

// Rounded rect / circle as one quad (BatchedRenderer2D): texcoord is the offset from the
// center in px, shape is (half width, half height, corner radius, stroke width; 0 = fill).
@fragment
fn fs_sdf_shape(input: VertexOutput) -> @location(0) vec4<f32> {
    let aa = max(fwidth(input.texcoord.x), 1e-4);
    let halfSize = input.shape.xy;
    let radius = input.shape.z;
    let q = abs(input.texcoord) - halfSize + vec2<f32>(radius);
    var d = length(max(q, vec2<f32>(0.0))) + min(max(q.x, q.y), 0.0) - radius;
    if (input.shape.w > 0.0) {
        d = abs(d) - input.shape.w * 0.5;
    }
    let coverage = clamp(0.5 - d / aa, 0.0, 1.0);
    if (coverage <= 0.0) {
        discard;
    }
    return present(vec4<f32>(input.color.rgb, input.color.a * coverage));
}

// Path strokes (BatchedRenderer2D::stroke): each segment is a quad widened by a 1px fringe,
// texcoord.y is the offset from the centre line in px and shape.x the stroke's half width.
// Coverage comes from the distance to the edge over the true pixel size (the gradient's
// length, so diagonals are as sharp as axis-aligned strokes).
@fragment
fn fs_aa_stroke(input: VertexOutput) -> @location(0) vec4<f32> {
    let offset = input.texcoord.y;
    let pixel = max(length(vec2<f32>(dpdx(offset), dpdy(offset))), 1e-4);
    let coverage = clamp(0.5 - (abs(offset) - input.shape.x) / pixel, 0.0, 1.0);
    if (coverage <= 0.0) {
        discard;
    }
    return present(vec4<f32>(input.color.rgb, input.color.a * coverage));
}

// Canvas dot grid as one quad: texcoord counts cells from a dot, shape is
// (cell width px, cell height px, dot radius px, 0).
@fragment
fn fs_dot_grid(input: VertexOutput) -> @location(0) vec4<f32> {
    let aa = max(fwidth(input.texcoord.x) * input.shape.x, 1e-4);
    let cell = input.texcoord - floor(input.texcoord + vec2<f32>(0.5));
    let d = length(cell * input.shape.xy) - input.shape.z;
    let coverage = clamp(0.5 - d / aa, 0.0, 1.0);
    if (coverage <= 0.0) {
        discard;
    }
    return present(vec4<f32>(input.color.rgb, input.color.a * coverage));
}

// SDF text atlas (fs_sdf_text)
@group(0) @binding(1) var textureSampler: sampler;
@group(0) @binding(2) var textureData: texture_2d<f32>;

// ============================================================================
// CABLES
// ============================================================================
// BatchedRenderer2D::drawCableStrip builds one mitred strip per cable. texcoord is the distance
// along the cable and the signed distance across it, in px; shape is (core half width, cable
// length, dash period or 0, 0). The strip runs past both ends to leave room for round caps.

// Distance from the centre line of the cable, or of its nearest dash (half of every period).
fn cable_distance(along: f32, across: f32, shape: vec4<f32>) -> f32 {
    var past = max(max(-along, along - shape.y), 0.0);
    if (shape.z > 0.0) {
        let from_dash = abs(along - shape.z * round(along / shape.z));
        past = max(past, from_dash - shape.z * 0.25);
    }
    return length(vec2<f32>(max(past, 0.0), across));
}

// Coverage of a core `half_width` px wide. One thinner than a pixel is drawn a pixel wide and
// proportionally fainter, so a zoomed-out cable stays an even line.
fn cable_core_coverage(d: f32, half_width: f32, pixel: f32) -> f32 {
    let drawn = max(half_width, pixel * 0.5);
    return clamp(0.5 - (d - drawn) / pixel, 0.0, 1.0) * (half_width / drawn);
}

@fragment
fn fs_cable_glow(input: VertexOutput) -> @location(0) vec4<f32> {
    let half_width = input.shape.x;
    let d = cable_distance(input.texcoord.x, input.texcoord.y, input.shape);
    // From the core's edge outwards; the core itself is drawn over it.
    let falloff = clamp(1.0 - (d - half_width) / (half_width * 2.0), 0.0, 1.0);
    if (falloff <= 0.0) {
        discard;
    }
    return present_vivid(vec4<f32>(input.color.rgb, input.color.a * 0.4 * falloff * falloff));
}

@fragment
fn fs_cable_core(input: VertexOutput) -> @location(0) vec4<f32> {
    let half_width = input.shape.x;
    let pixel = pixel_size(input.texcoord.y);
    let d = cable_distance(input.texcoord.x, input.texcoord.y, input.shape);
    let coverage = cable_core_coverage(d, half_width, pixel);
    if (coverage <= 0.0) {
        discard;
    }
    // Round in section: lit along the middle, darker towards the edges.
    let across = clamp(input.texcoord.y / max(half_width, pixel), -1.0, 1.0);
    let shade = 1.0 - 0.35 * across * across;
    // A slow brightening that travels from source to destination.
    let pulse = sin(input.texcoord.x * 0.05 - uniforms.time * 5.0) * 0.5 + 0.5;
    let lit = input.color.rgb * shade + vec3<f32>(pulse * 0.1 * shade);
    return present(vec4<f32>(lit, input.color.a * coverage));
}

// ============================================================================
// WIDGETS (BatchedRenderer2D::drawQuad)
// ============================================================================
// texcoord spans the widget 0..1 and shape.xy is its size in px. The quad is a pixel larger on
// each side, so edges are covered by the pixels they touch wherever the widget sits. Edge widths
// come from derivatives, never from a fraction of the widget, so they are a pixel at any zoom.

// Knob face
@fragment
fn fs_knob_highlight(input: VertexOutput) -> @location(0) vec4<f32> {
    let p = widget_offset(input);
    let radius = 0.5 * min(input.shape.x, input.shape.y);
    let coverage = edge_coverage(length(p) - radius, pixel_size(p.x));
    if (coverage <= 0.0) {
        discard;
    }
    // Lit from the top left, darker towards the rim
    let highlight = max(0.0, dot(p, vec2<f32>(-0.70710678, -0.70710678)) / max(length(p), 1e-4));
    let rim = smoothstep(0.6, 1.0, length(p) / max(radius, 1e-4));
    let rgb = (input.color.rgb + vec3<f32>(highlight * 0.3)) * (1.0 - rim * 0.3);
    return present(vec4<f32>(rgb, input.color.a * coverage));
}

// Rotary dial tick marks: 11 over the knob's 270 degree travel
@fragment
fn fs_dial_ticks(input: VertexOutput) -> @location(0) vec4<f32> {
    let p = widget_offset(input);
    let size = min(input.shape.x, input.shape.y);
    let pixel = pixel_size(p.x);
    // Turned so the travel runs from -3/4 pi to 3/4 pi around straight up, clear of atan2's seam.
    let angle = atan2(p.x, -p.y);
    let step_angle = 1.5 * PI / 10.0;
    let nearest = clamp(round(angle / step_angle), -5.0, 5.0) * step_angle;
    let direction = vec2<f32>(sin(nearest), -cos(nearest));
    let along = dot(p, direction);
    let across = p.x * direction.y - p.y * direction.x;
    let half_size = vec2<f32>(size * 0.03, max(size * 0.01, pixel * 0.5));
    let coverage = rounded_box_coverage(vec2<f32>(along - size * 0.45, across), half_size, 0.0, pixel);
    if (coverage <= 0.0) {
        discard;
    }
    return present(vec4<f32>(input.color.rgb, input.color.a * coverage));
}

// VU meter segment
@fragment
fn fs_vu_meter(input: VertexOutput) -> @location(0) vec4<f32> {
    let uv = widget_uv(input);
    let gradient = 1.0 - uv.y * 0.3;
    return present_vivid(vec4<f32>(input.color.rgb * gradient, input.color.a * widget_box_coverage(input)));
}

// Slider track with a 3D inset
@fragment
fn fs_slider_track(input: VertexOutput) -> @location(0) vec4<f32> {
    let uv = widget_uv(input);
    // The bevel is as deep on the ends as along the sides.
    let depth = max(0.15 * min(input.shape.x, input.shape.y), 1.0);
    let from_start = clamp(uv * input.shape.xy / depth, vec2<f32>(0.0), vec2<f32>(1.0));
    let from_end = clamp((vec2<f32>(1.0) - uv) * input.shape.xy / depth, vec2<f32>(0.0), vec2<f32>(1.0));
    let shadow = (1.0 - from_start.y) * 0.3 + (1.0 - from_start.x) * 0.2;
    let highlight = (1.0 - from_end.y) * 0.15 + (1.0 - from_end.x) * 0.1;
    let rgb = min(vec3<f32>(1.0), input.color.rgb * (1.0 - shadow) + vec3<f32>(highlight));
    return present(vec4<f32>(rgb, input.color.a * widget_box_coverage(input)));
}

// Slider fill with an animated gradient
@fragment
fn fs_slider_fill(input: VertexOutput) -> @location(0) vec4<f32> {
    let uv = widget_uv(input);
    // Vertical gradient for a raised look, and a faint horizontal shimmer
    let gradient = 1.2 - uv.y * 0.4;
    let shimmer = sin(uv.x * 20.0 + uniforms.time * 2.0) * 0.05 + 1.0;
    let rgb = min(vec3<f32>(1.0), input.color.rgb * gradient * shimmer);
    return present(vec4<f32>(rgb, input.color.a * widget_box_coverage(input)));
}

// Slider handle: a pill with a metallic sheen
@fragment
fn fs_slider_handle(input: VertexOutput) -> @location(0) vec4<f32> {
    let p = widget_offset(input);
    let half_size = input.shape.xy * 0.5;
    let coverage = rounded_box_coverage(p, half_size, min(half_size.x, half_size.y), pixel_size(p.x));
    if (coverage <= 0.0) {
        discard;
    }
    let centred = widget_uv(input) - vec2<f32>(0.5);
    let metallic = sin(atan2(centred.y, centred.x) * 2.0 + 1.0) * 0.15 + 0.85;
    let facing = max(0.0, dot(centred, vec2<f32>(-0.70710678, -0.70710678)) / max(length(centred), 1e-4));
    let rgb = min(vec3<f32>(1.0), input.color.rgb * metallic + vec3<f32>(facing * facing * 0.4));
    return present(vec4<f32>(rgb, input.color.a * coverage));
}

// Button: a bevel lit from above (the painter darkens the color of a pressed one)
@fragment
fn fs_button(input: VertexOutput) -> @location(0) vec4<f32> {
    let uv = widget_uv(input);
    let top_light = (1.0 - smoothstep(0.0, 0.2, uv.y)) * 0.25;
    let bottom_dark = (1.0 - smoothstep(0.0, 0.2, 1.0 - uv.y)) * 0.3;
    let rgb = clamp(input.color.rgb + vec3<f32>(top_light - bottom_dark), vec3<f32>(0.0), vec3<f32>(1.0));
    return present(vec4<f32>(rgb, input.color.a * widget_corner_coverage(input, 0.15)));
}

// Button hover: a pulsing light, stronger at the edges
@fragment
fn fs_button_hover(input: VertexOutput) -> @location(0) vec4<f32> {
    let pulse = sin(uniforms.time * 3.0) * 0.1 + 0.9;
    let uv = widget_uv(input);
    let edge = min(min(uv.x, 1.0 - uv.x), min(uv.y, 1.0 - uv.y));
    let glow = 1.0 - smoothstep(0.0, 0.15, edge);
    let rgb = min(vec3<f32>(1.0), input.color.rgb * pulse + vec3<f32>(0.2, 0.2, 0.3) * glow);
    return present(vec4<f32>(rgb, input.color.a * widget_corner_coverage(input, 0.15)));
}

// Toggle switch track: a pill 0.6 of the widget's height
@fragment
fn fs_toggle_switch(input: VertexOutput) -> @location(0) vec4<f32> {
    let p = widget_offset(input);
    let half_height = input.shape.y * 0.3;
    let half_size = vec2<f32>(max(input.shape.x * 0.5 - input.shape.y * 0.2, half_height), half_height);
    let coverage = rounded_box_coverage(p, half_size, half_height, pixel_size(p.x));
    if (coverage <= 0.0) {
        discard;
    }
    // Inset: darker under the top edge
    let shade = 0.8 + smoothstep(-half_height, -half_height * 0.67, p.y) * 0.2;
    return present(vec4<f32>(input.color.rgb * shade, input.color.a * coverage));
}

// Toggle switch thumb
@fragment
fn fs_toggle_thumb(input: VertexOutput) -> @location(0) vec4<f32> {
    let p = widget_offset(input);
    let radius = 0.45 * min(input.shape.x, input.shape.y);
    let coverage = edge_coverage(length(p) - radius, pixel_size(p.x));
    if (coverage <= 0.0) {
        discard;
    }
    let gradient = 1.2 - widget_uv(input).y * 0.4;
    let facing = max(0.0, dot(p, vec2<f32>(-0.58123819, -0.81373347)) / max(length(p), 1e-4));
    let rgb = min(vec3<f32>(1.0), input.color.rgb * gradient + vec3<f32>(pow(facing, 1.5) * 0.4));
    return present(vec4<f32>(rgb, input.color.a * coverage));
}

// ADSR background: quarter grid lines
@fragment
fn fs_adsr_grid(input: VertexOutput) -> @location(0) vec4<f32> {
    let grid = grid_lines(input, 0.25);
    return present(vec4<f32>(input.color.rgb + vec3<f32>(grid * 0.15), input.color.a * widget_box_coverage(input)));
}

// Spectrum analyzer bar
@fragment
fn fs_spectrum_bar(input: VertexOutput) -> @location(0) vec4<f32> {
    let color = spectrum_bar_color(widget_uv(input), input.color);
    return present(vec4<f32>(color.rgb, color.a * widget_box_coverage(input)));
}

// uv spans one bar (0..1 across, 0 at the bar top); shared with fs_live_spectrum.
fn spectrum_bar_color(uv: vec2<f32>, baseColor: vec4<f32>) -> vec4<f32> {
    // Vertical gradient - brighter at top
    let heightGradient = uv.y;

    // Color gradient from green to yellow to red based on height
    var color = baseColor;
    if (heightGradient > 0.8) {
        // Red zone (high amplitude)
        let t = (heightGradient - 0.8) / 0.2;
        color.r = 1.0;
        color.g = max(0.0, 1.0 - t * 0.7);
        color.b = 0.1;
    } else if (heightGradient > 0.5) {
        // Yellow zone
        let t = (heightGradient - 0.5) / 0.3;
        color.r = 0.5 + t * 0.5;
        color.g = 1.0;
        color.b = 0.1;
    } else {
        // Green zone
        color.r = 0.2;
        color.g = 0.5 + heightGradient;
        color.b = 0.2;
    }

    // 3D raised effect
    let leftHighlight = smoothstep(0.0, 0.2, uv.x) * 0.2;
    let rightShadow = smoothstep(0.0, 0.2, 1.0 - uv.x) * 0.15;
    return vec4<f32>(min(vec3<f32>(1.0), color.rgb + vec3<f32>(leftHighlight - rightShadow)), color.a);
}

// Spectrum analyzer peak hold indicator
@fragment
fn fs_spectrum_peak(input: VertexOutput) -> @location(0) vec4<f32> {
    let color = spectrum_peak_color(widget_uv(input).y, input.color);
    return present(vec4<f32>(color.rgb, color.a * widget_box_coverage(input)));
}

fn spectrum_peak_color(v: f32, baseColor: vec4<f32>) -> vec4<f32> {
    // Thin horizontal line with glow
    let dist = abs(v - 0.5);
    let core = 1.0 - smoothstep(0.0, 0.15, dist);
    let glow = (1.0 - smoothstep(0.0, 0.4, dist)) * 0.3;
    return vec4<f32>(baseColor.rgb, baseColor.a * min(core + glow, 1.0));
}

// Panel background with rounded corners
@fragment
fn fs_panel_background(input: VertexOutput) -> @location(0) vec4<f32> {
    let uv = widget_uv(input);
    let size = min(input.shape.x, input.shape.y);
    // Subtle gradient for depth, and an inner shadow along the edges
    let gradient = 1.0 - uv.y * 0.1;
    let inside = min(min(uv.x, 1.0 - uv.x) * input.shape.x, min(uv.y, 1.0 - uv.y) * input.shape.y);
    let shade = 0.9 + smoothstep(0.0, max(size * 0.05, 1.0), inside) * 0.1;
    return present(vec4<f32>(input.color.rgb * gradient * shade, input.color.a * widget_corner_coverage(input, 0.08)));
}

// Panel with a brighter border
@fragment
fn fs_panel_bordered(input: VertexOutput) -> @location(0) vec4<f32> {
    let p = widget_offset(input);
    let pixel = pixel_size(p.x);
    let size = min(input.shape.x, input.shape.y);
    let radius = size * 0.06;
    let border = max(size * 0.015, pixel);
    let half_size = input.shape.xy * 0.5;
    let outer = rounded_box_coverage(p, half_size, radius, pixel);
    let inner = rounded_box_coverage(p, half_size - vec2<f32>(border), max(radius - border, 0.0), pixel);
    let rgb = min(vec3<f32>(1.0), input.color.rgb + vec3<f32>(0.3 * (1.0 - inner)));
    return present(vec4<f32>(rgb, input.color.a * outer));
}

// Progress bar with animated stripes
@fragment
fn fs_progress_bar(input: VertexOutput) -> @location(0) vec4<f32> {
    let uv = widget_uv(input);
    let stripe = fract((uv.x + uv.y * 0.5 - uniforms.time * 0.5) / 0.1);
    let stripes = 1.0 - smoothstep(0.0, 0.1, abs(stripe - 0.5));
    let gradient = 1.0 - uv.y * 0.3;
    let rgb = min(vec3<f32>(1.0), input.color.rgb + vec3<f32>(stripes * 0.15)) * gradient;
    return present(vec4<f32>(rgb, input.color.a * widget_box_coverage(input)));
}

// Scope grid overlay: major, minor and centre lines
@fragment
fn fs_scope_grid(input: VertexOutput) -> @location(0) vec4<f32> {
    let p = widget_offset(input);
    let pixel = pixel_size(p.x);
    let centre = max(line_coverage(p.x, pixel), line_coverage(p.y, pixel));
    let grid = max(max(grid_lines(input, 0.25) * 0.4, grid_lines(input, 0.05) * 0.15), centre * 0.5);
    return present(vec4<f32>(input.color.rgb, input.color.a * grid * widget_box_coverage(input)));
}

// LED: body and highlight, lit or dark
fn led_coverage(input: VertexOutput) -> f32 {
    let p = widget_offset(input);
    return edge_coverage(length(p) - 0.45 * min(input.shape.x, input.shape.y), pixel_size(p.x));
}

fn led_highlight(uv: vec2<f32>) -> f32 {
    return 1.0 - smoothstep(0.0, 0.15, distance(uv, vec2<f32>(0.35, 0.35)));
}

@fragment
fn fs_led_indicator(input: VertexOutput) -> @location(0) vec4<f32> {
    let coverage = led_coverage(input);
    if (coverage <= 0.0) {
        discard;
    }
    let uv = widget_uv(input);
    let lit = 1.0 - smoothstep(0.0, 0.5, distance(uv, vec2<f32>(0.5, 0.5)));
    let rgb = min(vec3<f32>(1.0), input.color.rgb * (0.8 + lit * 0.2) + vec3<f32>(led_highlight(uv) * 0.4));
    return present_vivid(vec4<f32>(rgb, input.color.a * coverage));
}

@fragment
fn fs_led_off(input: VertexOutput) -> @location(0) vec4<f32> {
    let coverage = led_coverage(input);
    if (coverage <= 0.0) {
        discard;
    }
    let rgb = input.color.rgb * 0.3 + vec3<f32>(led_highlight(widget_uv(input)) * 0.3);
    return present(vec4<f32>(rgb, input.color.a * coverage));
}

// Fader groove: a slot 0.3 of the widget's width, dark at the top
@fragment
fn fs_fader_groove(input: VertexOutput) -> @location(0) vec4<f32> {
    let p = widget_offset(input);
    let half_size = vec2<f32>(input.shape.x * 0.15, input.shape.y * 0.5);
    let coverage = rounded_box_coverage(p, half_size, min(half_size.x, half_size.y), pixel_size(p.x));
    if (coverage <= 0.0) {
        discard;
    }
    return present(vec4<f32>(input.color.rgb * (0.7 + widget_uv(input).y * 0.3), input.color.a * coverage));
}

// Fader cap: rounded, metallic, with grip ridges
@fragment
fn fs_fader_cap(input: VertexOutput) -> @location(0) vec4<f32> {
    let uv = widget_uv(input);
    let metallic = sin(uv.x * PI) * 0.15 + 0.85;
    let highlight = (1.0 - smoothstep(0.0, 0.3, uv.y)) * 0.25;
    let grip = sin(uv.y / 0.12 * TWO_PI) * 0.05;
    let rgb = min(vec3<f32>(1.0), input.color.rgb * metallic + vec3<f32>(highlight + grip));
    return present(vec4<f32>(rgb, input.color.a * widget_corner_coverage(input, 0.12)));
}

// Modulation wheel: a ridged cylinder
@fragment
fn fs_mod_wheel(input: VertexOutput) -> @location(0) vec4<f32> {
    let uv = widget_uv(input);
    let ridge = sin(uv.y / 0.04 * PI) * 0.5 + 0.5;
    let lighting = 0.6 + sin(uv.x * PI) * 0.4;
    let rgb = input.color.rgb * lighting * (0.85 + ridge * 0.15);
    return present(vec4<f32>(rgb, input.color.a * widget_box_coverage(input)));
}

// ============================================================================
// PIXEL FONT TEXT RENDERING
// ============================================================================
// Generated from wasm/include/BespokeWasm/pixel_font_glyphs.inc
// ============================================================================
// SDF text (atlas baked by tools/sdf_font_baker, bound at binding 1/2)
// ============================================================================
// texcoord is in atlas UV space. Coverage is scaled by how many screen pixels one
// atlas texel covers, so edges stay ~1 device pixel wide at any zoom or
// devicePixelRatio.
@fragment
fn fs_sdf_text(input: VertexOutput) -> @location(0) vec4<f32> {
    let d = textureSample(textureData, textureSampler, input.texcoord).r;
    let texelsPerPixel = fwidth(input.texcoord) * uniforms.atlasSize;
    let screenPxRange = max(uniforms.sdfPxRange / max(0.5 * (texelsPerPixel.x + texelsPerPixel.y), 1e-4), 1.0);
    let alpha = clamp(screenPxRange * (d - 0.5) + 0.5, 0.0, 1.0);
    return present(vec4<f32>(input.color.rgb, input.color.a * alpha));
}

// ============================================================================
// Live analyzer: reads buffers written by analyzer_fft.wgsl this frame, so the
// scope/spectrum never round-trip through the CPU.
// ============================================================================
@group(0) @binding(3) var<storage, read> analysisSamples: array<f32>;
@group(0) @binding(4) var<storage, read> analysisSpectrum: array<f32>;

// The buffer holds windows of LIVE_WINDOW samples: 0 is the docked analyzer's, the
// rest one per module view (the quad's shape.x). The docked scope shows the newest 256
// of its window (matches the CPU fallback); a module's shows its whole window.
const LIVE_WINDOW: u32 = 512u;
const LIVE_WAVEFORM_SAMPLES: u32 = 256u;

fn live_waveform_count(window: u32) -> u32 {
    return select(LIVE_WINDOW, LIVE_WAVEFORM_SAMPLES, window == 0u);
}

fn live_waveform_sample(window: u32, index: i32) -> f32 {
    let count = live_waveform_count(window);
    let start = window * LIVE_WINDOW + LIVE_WINDOW - count;
    let clamped = u32(clamp(index, 0, i32(count) - 1));
    return analysisSamples[start + clamped];
}

// Quad-filling scope: background plus a 1px anti-aliased trace. Each pixel column
// covers the min/max of the samples under it so steep edges stay connected.
@fragment
fn fs_live_waveform(input: VertexOutput) -> @location(0) vec4<f32> {
    let uvPerPixel = fwidth(input.texcoord);
    let window = u32(input.shape.x + 0.5);
    let last = f32(live_waveform_count(window) - 1u);
    let x0 = (input.texcoord.x - uvPerPixel.x * 0.5) * last;
    let x1 = (input.texcoord.x + uvPerPixel.x * 0.5) * last;

    var lo = 1e9;
    var hi = -1e9;
    let i0 = i32(floor(x0));
    let i1 = i32(ceil(x1));
    for (var i = i0; i <= i1; i = i + 1) {
        let s = live_waveform_sample(window, i);
        lo = min(lo, s);
        hi = max(hi, s);
    }

    // Sample value v maps to uv.y = 0.5 - v * 0.5 (same as the CPU polyline).
    let yTop = 0.5 - hi * 0.5;
    let yBottom = 0.5 - lo * 0.5;
    let y = input.texcoord.y;
    let distUv = max(max(yTop - y, y - yBottom), 0.0);
    let distPx = distUv / max(uvPerPixel.y, 1e-6);
    let coverage = clamp(1.0 - distPx, 0.0, 1.0);

    let background = vec4<f32>(0.1, 0.1, 0.1, 1.0);
    return present(mix(background, vec4<f32>(input.color.rgb, 1.0), coverage * input.color.a));
}

// Quad-filling spectrum: one bar per bin with a 1px gap and a 2px peak cap,
// matching drawSpectrum()'s per-bar quads.
@fragment
fn fs_live_spectrum(input: VertexOutput) -> @location(0) vec4<f32> {
    let uvPerPixel = fwidth(input.texcoord);
    let bins = max(u32(uniforms.analyzerBins), 1u);
    let fx = input.texcoord.x * f32(bins);
    let bin = min(u32(fx), bins - 1u);
    let value = clamp(analysisSpectrum[u32(input.shape.x + 0.5) * bins + bin], 0.0, 1.0);

    // Bar-local x in 0..1 over (barWidth - 1px), like the CPU path.
    let barWidthUv = 1.0 / f32(bins);
    let gapFrac = min(uvPerPixel.x / barWidthUv, 0.5);
    let localX = fract(fx) / (1.0 - gapFrac);
    if (localX > 1.0) {
        return vec4<f32>(0.0);
    }

    let y = input.texcoord.y;
    let barTop = 1.0 - value;
    if (y >= barTop && value > 0.0) {
        let localY = (y - barTop) / value;
        return present(spectrum_bar_color(vec2<f32>(localX, localY), input.color));
    }

    let peakHeight = 2.0 * uvPerPixel.y;
    if (y >= barTop - peakHeight) {
        return present(spectrum_peak_color((y - (barTop - peakHeight)) / peakHeight, input.color));
    }
    return vec4<f32>(0.0);
}

// @pixel-font-glyph-data-begin
    // 5x7 bitmap font: ASCII 32-126 + extended glyphs (101 total)
    const FONT_COLS = array<u32, 505>(
        0u, 0u, 0u, 0u, 0u,
        0u, 0u, 95u, 0u, 0u,
        0u, 7u, 0u, 7u, 0u,
        20u, 127u, 20u, 127u, 20u,
        36u, 42u, 127u, 42u, 18u,
        35u, 19u, 8u, 100u, 98u,
        54u, 73u, 85u, 34u, 80u,
        0u, 5u, 3u, 0u, 0u,
        0u, 28u, 34u, 65u, 0u,
        0u, 65u, 34u, 28u, 0u,
        20u, 8u, 62u, 8u, 20u,
        8u, 8u, 62u, 8u, 8u,
        0u, 80u, 48u, 0u, 0u,
        8u, 8u, 8u, 8u, 8u,
        0u, 96u, 96u, 0u, 0u,
        32u, 16u, 8u, 4u, 2u,
        62u, 65u, 65u, 65u, 62u,
        0u, 66u, 127u, 64u, 0u,
        66u, 97u, 81u, 73u, 70u,
        33u, 65u, 69u, 75u, 49u,
        24u, 20u, 18u, 127u, 16u,
        39u, 69u, 69u, 69u, 57u,
        60u, 74u, 73u, 73u, 48u,
        1u, 113u, 9u, 5u, 3u,
        54u, 73u, 73u, 73u, 54u,
        6u, 73u, 73u, 41u, 30u,
        0u, 54u, 54u, 0u, 0u,
        0u, 86u, 54u, 0u, 0u,
        8u, 20u, 34u, 65u, 0u,
        20u, 20u, 20u, 20u, 20u,
        0u, 65u, 34u, 20u, 8u,
        2u, 1u, 81u, 9u, 6u,
        50u, 73u, 121u, 65u, 62u,
        126u, 9u, 9u, 9u, 126u,
        127u, 73u, 73u, 73u, 54u,
        62u, 65u, 65u, 65u, 34u,
        127u, 65u, 65u, 34u, 28u,
        127u, 73u, 73u, 73u, 65u,
        127u, 9u, 9u, 9u, 1u,
        62u, 65u, 73u, 73u, 122u,
        127u, 8u, 8u, 8u, 127u,
        0u, 65u, 127u, 65u, 0u,
        32u, 64u, 65u, 63u, 1u,
        127u, 8u, 20u, 34u, 65u,
        127u, 64u, 64u, 64u, 64u,
        127u, 2u, 4u, 2u, 127u,
        127u, 4u, 8u, 16u, 127u,
        62u, 65u, 65u, 65u, 62u,
        127u, 9u, 9u, 9u, 6u,
        62u, 65u, 81u, 33u, 94u,
        127u, 9u, 25u, 41u, 70u,
        70u, 73u, 73u, 73u, 49u,
        1u, 1u, 127u, 1u, 1u,
        63u, 64u, 64u, 64u, 63u,
        31u, 32u, 64u, 32u, 31u,
        63u, 64u, 56u, 64u, 63u,
        99u, 20u, 8u, 20u, 99u,
        7u, 8u, 112u, 8u, 7u,
        97u, 81u, 73u, 69u, 67u,
        0u, 127u, 65u, 65u, 0u,
        2u, 4u, 8u, 16u, 32u,
        0u, 65u, 65u, 127u, 0u,
        4u, 2u, 127u, 2u, 4u,
        64u, 64u, 64u, 64u, 64u,
        0u, 1u, 2u, 4u, 0u,
        32u, 84u, 84u, 84u, 120u,
        127u, 68u, 68u, 68u, 56u,
        56u, 68u, 68u, 68u, 40u,
        56u, 68u, 68u, 68u, 127u,
        56u, 84u, 84u, 84u, 24u,
        8u, 126u, 9u, 1u, 2u,
        12u, 82u, 82u, 82u, 62u,
        127u, 4u, 4u, 4u, 120u,
        0u, 68u, 125u, 64u, 0u,
        32u, 64u, 68u, 61u, 0u,
        127u, 16u, 40u, 68u, 0u,
        0u, 65u, 127u, 64u, 0u,
        124u, 4u, 120u, 4u, 120u,
        124u, 4u, 4u, 4u, 120u,
        56u, 68u, 68u, 68u, 56u,
        124u, 36u, 36u, 36u, 24u,
        24u, 36u, 36u, 36u, 124u,
        124u, 8u, 4u, 4u, 8u,
        72u, 84u, 84u, 84u, 36u,
        4u, 63u, 68u, 68u, 32u,
        60u, 64u, 64u, 64u, 124u,
        28u, 32u, 64u, 32u, 28u,
        60u, 64u, 48u, 64u, 60u,
        68u, 40u, 16u, 40u, 68u,
        12u, 80u, 80u, 80u, 60u,
        68u, 100u, 84u, 76u, 68u,
        0u, 127u, 65u, 65u, 0u,
        0u, 65u, 54u, 8u, 0u,
        0u, 65u, 65u, 127u, 0u,
        8u, 20u, 8u, 20u, 8u,
        2u, 7u, 2u, 0u, 0u,
        4u, 2u, 3u, 2u, 3u,
        2u, 7u, 7u, 7u, 2u,
        2u, 7u, 14u, 7u, 2u,
        7u, 2u, 2u, 0u, 0u,
        0u, 2u, 2u, 7u, 0u,
    );

    // Pixel text shader - renders 5x7 bitmap font glyphs
    // texcoord.x = float(charIndex) + localX
    // charIndex: 0-100
    @fragment
    fn fs_pixel_text(input: VertexOutput) -> @location(0) vec4<f32> {
        let charIdx = clamp(i32(floor(input.texcoord.x)), 0, 100);
        let localX = fract(input.texcoord.x);

        let px = clamp(i32(localX * 5.0), 0, 4);
        let py = clamp(i32(input.texcoord.y * 7.0), 0, 6);

        let colData = FONT_COLS[charIdx * 5 + px];
        let pixelOn = (colData >> u32(py)) & 1u;

        if (pixelOn == 0u) {
            return vec4<f32>(0.0, 0.0, 0.0, 0.0);
        }

        return present(input.color);
    }
// @pixel-font-glyph-data-end
