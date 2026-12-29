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

// ============================================================================
// VERTEX STREAMS (BatchedRenderer2D.h; layouts in Render2DShaders.h)
// ============================================================================

// One quad: a flat rect, a rounded rect or circle, a path stroke, a widget or a glyph.
struct QuadInstance {
    // x0, y0, x1, y1 on the canvas before the turn; the two ends of a stroke.
    @location(0) rect: vec4<f32>,
    // Per kind: see QuadInstance::params.
    @location(1) params: vec4<f32>,
    @location(2) color: vec4<f32>,
    // KIND_* in the low 16 bits, the turn about the middle (1/65536 of a full one) in the high 16.
    @location(3) kind: u32,
};

struct Quad {
    @builtin(position) position: vec4<f32>,
    // Offset from the quad's middle in px, before the turn. A stroke's runs along and across it.
    @location(0) offset: vec2<f32>,
    // The same at every vertex; "either" is the flat that WebGPU's compatibility mode also has.
    @location(1) @interpolate(flat, either) size: vec2<f32>,
    @location(2) @interpolate(flat, either) color: vec4<f32>,
    @location(3) @interpolate(flat, either) params: vec4<f32>,
    @location(4) @interpolate(flat, either) kind: u32,
};

// One straight piece of a cable, drawn by both cable passes.
struct CableInstance {
    // The centre line's x, y at the start and at the end.
    @location(0) ends: vec4<f32>,
    // Unit offset to the strip's edge at each end, mitred to the neighbouring piece.
    @location(1) normals: vec4<f32>,
    // Distance from the cable's start at each end.
    @location(2) along: vec2<f32>,
    // Core half width, cable length, dash period or 0.
    @location(3) shape: vec3<f32>,
    @location(4) color: vec4<f32>,
};

struct CableStrip {
    @builtin(position) position: vec4<f32>,
    // Distance along the cable and signed distance across it, in px.
    @location(0) at: vec2<f32>,
    @location(1) @interpolate(flat, either) shape: vec3<f32>,
    @location(2) @interpolate(flat, either) color: vec4<f32>,
};

// Quads and cables again, as the storage buffers the vs_*_fetch entry points read: the same bytes as
// QuadInstance and CableInstance, with colors packed.
struct QuadRecord {
    rect: array<vec2<f32>, 2>,
    params: array<vec2<f32>, 2>,
    color: u32,
    kind: u32,
};

struct CableRecord {
    ends: array<vec2<f32>, 2>,
    normals: array<vec2<f32>, 2>,
    along: vec2<f32>,
    half_width: f32,
    cable_length: f32,
    dash_period: f32,
    color: u32,
};

struct FillVertex {
    @location(0) position: vec2<f32>,
    @location(1) color: vec4<f32>,
};

struct Fill {
    @builtin(position) position: vec4<f32>,
    @location(0) @interpolate(flat, either) color: vec4<f32>,
};

// What fs_quad and fs_widget draw: ShaderKind (Renderer2D.h), then QuadKind (BatchedRenderer2D.h).
const KIND_SOLID: u32 = 0u;
const KIND_KNOB_HIGHLIGHT: u32 = 1u;
const KIND_DIAL_TICKS: u32 = 2u;
const KIND_SLIDER_TRACK: u32 = 3u;
const KIND_SLIDER_FILL: u32 = 4u;
const KIND_SLIDER_HANDLE: u32 = 5u;
const KIND_BUTTON: u32 = 6u;
const KIND_BUTTON_HOVER: u32 = 7u;
const KIND_TOGGLE_SWITCH: u32 = 8u;
const KIND_TOGGLE_THUMB: u32 = 9u;
const KIND_VU_METER: u32 = 10u;
const KIND_ADSR_GRID: u32 = 11u;
const KIND_PANEL_BACKGROUND: u32 = 12u;
const KIND_PANEL_BORDERED: u32 = 13u;
const KIND_LED_ON: u32 = 14u;
const KIND_LED_OFF: u32 = 15u;
const KIND_SPECTRUM_BAR: u32 = 16u;
const KIND_SPECTRUM_PEAK: u32 = 17u;
const KIND_PROGRESS_BAR: u32 = 18u;
const KIND_MOD_WHEEL: u32 = 19u;
const KIND_SCOPE_GRID: u32 = 20u;
const KIND_FADER_GROOVE: u32 = 21u;
const KIND_FADER_CAP: u32 = 22u;
const KIND_SHAPE: u32 = 23u;
const KIND_STROKE: u32 = 24u;
const KIND_TEXT: u32 = 25u;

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

// ============================================================================
// VERTEX SHADERS
// ============================================================================

// Canvas px (y down) to clip space.
fn clip_position(p: vec2<f32>) -> vec4<f32> {
    return vec4<f32>(p.x / uniforms.viewSize.x * 2.0 - 1.0, 1.0 - p.y / uniforms.viewSize.y * 2.0, 0.0, 1.0);
}

// Quads and cable pieces have four corners. WebGL2 draws each as an instance: a strip of four
// vertices. WebGPU draws a plain triangle list of six vertices each and the vs_*_fetch entry points
// look the record up by vertex_index: small instances are slow on many GPUs, and SwiftShader's Vulkan
// takes every one for a draw of its own (docs/wasm/gpu-testing.md).
@group(0) @binding(5) var<storage, read> quadRecords: array<QuadRecord>;
@group(0) @binding(6) var<storage, read> cableRecords: array<CableRecord>;

// Which corner (0..3, in strip order) each vertex of the two triangles is: 0 1 2, 2 1 3.
fn fetched_corner(vertex: u32) -> u32 {
    return (0xda4u >> (2u * (vertex % 6u))) & 3u;
}

fn fetched_quad(index: u32) -> QuadInstance {
    let record = quadRecords[index];
    var instance: QuadInstance;
    instance.rect = vec4<f32>(record.rect[0], record.rect[1]);
    instance.params = vec4<f32>(record.params[0], record.params[1]);
    instance.color = unpack4x8unorm(record.color);
    instance.kind = record.kind;
    return instance;
}

fn fetched_cable(index: u32) -> CableInstance {
    let record = cableRecords[index];
    var instance: CableInstance;
    instance.ends = vec4<f32>(record.ends[0], record.ends[1]);
    instance.normals = vec4<f32>(record.normals[0], record.normals[1]);
    instance.along = record.along;
    instance.shape = vec3<f32>(record.half_width, record.cable_length, record.dash_period);
    instance.color = unpack4x8unorm(record.color);
    return instance;
}

fn quad_vertex(instance: QuadInstance, index: u32) -> Quad {
    let kind = instance.kind & 0xffffu;
    let right = (index & 1u) != 0u;
    let bottom = (index & 2u) != 0u;
    // -1 or 1 on each axis
    let side = vec2<f32>(select(-1.0, 1.0, right), select(-1.0, 1.0, bottom));

    var output: Quad;
    output.color = instance.color;
    output.params = instance.params;
    output.kind = kind;

    if (kind == KIND_STROKE) {
        // From one end to the other, and a pixel wider than the line on each side.
        let run = instance.rect.zw - instance.rect.xy;
        let run_length = length(run);
        let direction = run / run_length;
        let extent = instance.params.x + 1.0;
        let end = select(instance.rect.xy, instance.rect.zw, right);
        output.position = clip_position(end + vec2<f32>(-direction.y, direction.x) * (side.y * extent));
        output.offset = side * vec2<f32>(run_length * 0.5, extent);
        output.size = vec2<f32>(run_length, instance.params.x * 2.0);
        return output;
    }

    // Room for the pixels an edge touches: half the outline of a shape reaches past its box, and
    // flat rects and glyphs end where their quad does.
    var margin = 1.0;
    if (kind == KIND_SOLID || kind == KIND_TEXT) {
        margin = 0.0;
    } else if (kind == KIND_SHAPE) {
        margin = instance.params.y * 0.5 + 1.5;
    }
    let size = instance.rect.zw - instance.rect.xy;
    output.size = size;
    output.offset = side * (size * 0.5 + vec2<f32>(margin));

    var corner = select(instance.rect.xy, instance.rect.zw, vec2<bool>(right, bottom)) + side * margin;
    let turn = instance.kind >> 16u;
    if (turn != 0u) {
        let angle = f32(turn) * (TWO_PI / 65536.0);
        let c = cos(angle);
        let s = sin(angle);
        corner = (instance.rect.xy + instance.rect.zw) * 0.5 +
                 vec2<f32>(output.offset.x * c - output.offset.y * s, output.offset.x * s + output.offset.y * c);
    }
    output.position = clip_position(corner);
    return output;
}

@vertex
fn vs_quad(instance: QuadInstance, @builtin(vertex_index) index: u32) -> Quad {
    return quad_vertex(instance, index);
}

@vertex
fn vs_quad_fetch(@builtin(vertex_index) index: u32) -> Quad {
    return quad_vertex(fetched_quad(index / 6u), fetched_corner(index));
}

// `reach` is how far a pass draws from the centre line, in core half widths; the rest is room for
// the edge ramp, and past both ends of the cable for the round caps.
fn cable_vertex(instance: CableInstance, index: u32, reach: f32) -> CableStrip {
    let extent = instance.shape.x * reach + 1.5;
    let side = select(1.0, -1.0, (index & 1u) != 0u);
    let direction = (instance.ends.zw - instance.ends.xy) / (instance.along.y - instance.along.x);

    var position: vec2<f32>;
    var along: f32;
    if ((index & 2u) == 0u) {
        let cap = select(0.0, extent, instance.along.x <= 0.0);
        position = instance.ends.xy - direction * cap + instance.normals.xy * (side * extent);
        along = instance.along.x - cap;
    } else {
        let cap = select(0.0, extent, instance.along.y >= instance.shape.y);
        position = instance.ends.zw + direction * cap + instance.normals.zw * (side * extent);
        along = instance.along.y + cap;
    }

    var output: CableStrip;
    output.position = clip_position(position);
    output.at = vec2<f32>(along, side * extent);
    output.shape = instance.shape;
    output.color = instance.color;
    return output;
}

@vertex
fn vs_cable_glow(instance: CableInstance, @builtin(vertex_index) index: u32) -> CableStrip {
    return cable_vertex(instance, index, 3.0);
}

@vertex
fn vs_cable_glow_fetch(@builtin(vertex_index) index: u32) -> CableStrip {
    return cable_vertex(fetched_cable(index / 6u), fetched_corner(index), 3.0);
}

@vertex
fn vs_cable_core(instance: CableInstance, @builtin(vertex_index) index: u32) -> CableStrip {
    return cable_vertex(instance, index, 1.0);
}

@vertex
fn vs_cable_core_fetch(@builtin(vertex_index) index: u32) -> CableStrip {
    return cable_vertex(fetched_cable(index / 6u), fetched_corner(index), 1.0);
}

@vertex
fn vs_fill(input: FillVertex) -> Fill {
    var output: Fill;
    output.position = clip_position(input.position);
    output.color = input.color;
    return output;
}

// Filled paths: triangles with hard edges.
@fragment
fn fs_fill(input: Fill) -> @location(0) vec4<f32> {
    return present(input.color);
}

// Canvas dot grid as one quad: params are the spacing, the dots' radius and the offset of one of
// them from the quad's middle, in px.
@fragment
fn fs_dot_grid(input: Quad) -> @location(0) vec4<f32> {
    let spacing = input.params.x;
    let pixel = pixel_size(input.offset.x);
    let from_dot = input.offset - input.params.zw;
    let d = length(from_dot - spacing * round(from_dot / spacing)) - input.params.y;
    let coverage = edge_coverage(d, pixel);
    if (coverage <= 0.0) {
        discard;
    }
    return present(vec4<f32>(input.color.rgb, input.color.a * coverage));
}

// SDF text atlas (glyph)
@group(0) @binding(1) var textureSampler: sampler;
@group(0) @binding(2) var textureData: texture_2d<f32>;

// ============================================================================
// CABLES
// ============================================================================
// Distance from the centre line of the cable, or of its nearest dash (half of every period).
fn cable_distance(along: f32, across: f32, shape: vec3<f32>) -> f32 {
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
fn fs_cable_glow(input: CableStrip) -> @location(0) vec4<f32> {
    let half_width = input.shape.x;
    let d = cable_distance(input.at.x, input.at.y, input.shape);
    // From the core's edge outwards; the core itself is drawn over it.
    let falloff = clamp(1.0 - (d - half_width) / (half_width * 2.0), 0.0, 1.0);
    if (falloff <= 0.0) {
        discard;
    }
    return present_vivid(vec4<f32>(input.color.rgb, input.color.a * 0.4 * falloff * falloff));
}

@fragment
fn fs_cable_core(input: CableStrip) -> @location(0) vec4<f32> {
    let half_width = input.shape.x;
    let pixel = pixel_size(input.at.y);
    let d = cable_distance(input.at.x, input.at.y, input.shape);
    let coverage = cable_core_coverage(d, half_width, pixel);
    if (coverage <= 0.0) {
        discard;
    }
    // Round in section: lit along the middle, darker towards the edges.
    let across = clamp(input.at.y / max(half_width, pixel), -1.0, 1.0);
    let shade = 1.0 - 0.35 * across * across;
    // A slow brightening that travels from source to destination.
    let pulse = sin(input.at.x * 0.05 - uniforms.time * 5.0) * 0.5 + 0.5;
    let lit = input.color.rgb * shade + vec3<f32>(pulse * 0.1 * shade);
    return present(vec4<f32>(lit, input.color.a * coverage));
}

// ============================================================================
// QUADS (fs_quad)
// ============================================================================
// One function per kind, called from the switch in fs_quad. It runs on whatever the pixel's
// instance asks for, so nothing in here may take a derivative or use textureSample: the pixel
// size comes in through QuadPixel, measured before the switch. A pixel outside the shape returns
// alpha 0, which blends to nothing.

struct QuadPixel {
    offset: vec2<f32>, // from the middle, in px
    size: vec2<f32>, // of the widget, in px
    uv: vec2<f32>, // inside the widget, 0..1
    pixel: f32, // size of a screen pixel, in px
    color: vec4<f32>,
    params: vec4<f32>,
};

// A rounded rect or circle; params are the corner radius and the stroke's width (0 fills).
fn shape_color(q: QuadPixel) -> vec4<f32> {
    let radius = q.params.x;
    let corner = abs(q.offset) - q.size * 0.5 + vec2<f32>(radius);
    var d = length(max(corner, vec2<f32>(0.0))) + min(max(corner.x, corner.y), 0.0) - radius;
    if (q.params.y > 0.0) {
        d = abs(d) - q.params.y * 0.5;
    }
    return present(vec4<f32>(q.color.rgb, q.color.a * edge_coverage(d, q.pixel)));
}

// A piece of a stroked path; params.x is half the line's width.
fn stroke_color(q: QuadPixel) -> vec4<f32> {
    return present(vec4<f32>(q.color.rgb, q.color.a * edge_coverage(abs(q.offset.y) - q.params.x, q.pixel)));
}

// A glyph of the SDF atlas (tools/sdf_font_baker); params are its rect in the atlas's uv. Coverage
// is scaled by how many screen pixels an atlas texel covers, so edges are a device pixel wide at
// any zoom and devicePixelRatio. Small text has strokes and gaps thinner than a pixel, which one
// distance per pixel cannot see: it is measured in each ninth of the pixel and averaged.
fn glyph_color(q: QuadPixel) -> vec4<f32> {
    let uv = mix(q.params.xy, q.params.zw, q.uv);
    let uv_per_pixel = q.pixel * (q.params.zw - q.params.xy) / q.size;
    let texels_per_pixel = uv_per_pixel * uniforms.atlasSize;
    let range = max(uniforms.sdfPxRange / max(0.5 * (texels_per_pixel.x + texels_per_pixel.y), 1e-4), 1.0);
    var coverage = 0.0;
    for (var i = 0; i < 9; i = i + 1) {
        let ninth = vec2<f32>(f32(i % 3 - 1), f32(i / 3 - 1)) / 3.0;
        let d = textureSampleLevel(textureData, textureSampler, uv + ninth * uv_per_pixel, 0.0).r;
        coverage = coverage + clamp(range * 3.0 * (d - 0.5) + 0.5, 0.0, 1.0);
    }
    return present(vec4<f32>(q.color.rgb, q.color.a * coverage / 9.0));
}

// --- Widgets (WidgetPainter, drawQuad) ---
// The quad is a pixel larger than the widget on each side, so edges are covered by the pixels they
// touch wherever it sits. Edge widths come from the pixel size, never from a fraction of the
// widget, so they are a pixel at any zoom.

fn widget_box_coverage(q: QuadPixel) -> f32 {
    return span_coverage(q.offset.x, q.size.x * 0.5, q.pixel) * span_coverage(q.offset.y, q.size.y * 0.5, q.pixel);
}

// The widget's box with corners rounded by `fraction` of its short side.
fn widget_corner_coverage(q: QuadPixel, fraction: f32) -> f32 {
    return rounded_box_coverage(q.offset, q.size * 0.5, fraction * min(q.size.x, q.size.y), q.pixel);
}

// Lines a pixel wide every `spacing` of the widget, edges included.
fn grid_lines(q: QuadPixel, spacing: f32) -> f32 {
    let cell = (q.offset / q.size + vec2<f32>(0.5)) / spacing;
    let p = (cell - round(cell)) * spacing * q.size;
    return max(line_coverage(p.x, q.pixel), line_coverage(p.y, q.pixel));
}

// Knob face
fn knob_highlight_color(q: QuadPixel) -> vec4<f32> {
    let p = q.offset;
    let radius = 0.5 * min(q.size.x, q.size.y);
    let coverage = edge_coverage(length(p) - radius, q.pixel);
    // Lit from the top left, darker towards the rim
    let highlight = max(0.0, dot(p, vec2<f32>(-0.70710678, -0.70710678)) / max(length(p), 1e-4));
    let rim = smoothstep(0.6, 1.0, length(p) / max(radius, 1e-4));
    let rgb = (q.color.rgb + vec3<f32>(highlight * 0.3)) * (1.0 - rim * 0.3);
    return present(vec4<f32>(rgb, q.color.a * coverage));
}

// Rotary dial tick marks: 11 over the knob's 270 degree travel
fn dial_ticks_color(q: QuadPixel) -> vec4<f32> {
    let p = q.offset;
    let size = min(q.size.x, q.size.y);
    // Turned so the travel runs from -3/4 pi to 3/4 pi around straight up, clear of atan2's seam.
    let angle = atan2(p.x, -p.y);
    let step_angle = 1.5 * PI / 10.0;
    let nearest = clamp(round(angle / step_angle), -5.0, 5.0) * step_angle;
    let direction = vec2<f32>(sin(nearest), -cos(nearest));
    let along = dot(p, direction);
    let across = p.x * direction.y - p.y * direction.x;
    let half_size = vec2<f32>(size * 0.03, max(size * 0.01, q.pixel * 0.5));
    let coverage = rounded_box_coverage(vec2<f32>(along - size * 0.45, across), half_size, 0.0, q.pixel);
    return present(vec4<f32>(q.color.rgb, q.color.a * coverage));
}

// VU meter segment
fn vu_meter_color(q: QuadPixel) -> vec4<f32> {
    let uv = q.uv;
    let gradient = 1.0 - uv.y * 0.3;
    return present_vivid(vec4<f32>(q.color.rgb * gradient, q.color.a * widget_box_coverage(q)));
}

// Slider track with a 3D inset
fn slider_track_color(q: QuadPixel) -> vec4<f32> {
    let uv = q.uv;
    // The bevel is as deep on the ends as along the sides.
    let depth = max(0.15 * min(q.size.x, q.size.y), 1.0);
    let from_start = clamp(uv * q.size / depth, vec2<f32>(0.0), vec2<f32>(1.0));
    let from_end = clamp((vec2<f32>(1.0) - uv) * q.size / depth, vec2<f32>(0.0), vec2<f32>(1.0));
    let shadow = (1.0 - from_start.y) * 0.3 + (1.0 - from_start.x) * 0.2;
    let highlight = (1.0 - from_end.y) * 0.15 + (1.0 - from_end.x) * 0.1;
    let rgb = min(vec3<f32>(1.0), q.color.rgb * (1.0 - shadow) + vec3<f32>(highlight));
    return present(vec4<f32>(rgb, q.color.a * widget_box_coverage(q)));
}

// Slider fill with an animated gradient
fn slider_fill_color(q: QuadPixel) -> vec4<f32> {
    let uv = q.uv;
    // Vertical gradient for a raised look, and a faint horizontal shimmer
    let gradient = 1.2 - uv.y * 0.4;
    let shimmer = sin(uv.x * 20.0 + uniforms.time * 2.0) * 0.05 + 1.0;
    let rgb = min(vec3<f32>(1.0), q.color.rgb * gradient * shimmer);
    return present(vec4<f32>(rgb, q.color.a * widget_box_coverage(q)));
}

// Slider handle: a pill with a metallic sheen
fn slider_handle_color(q: QuadPixel) -> vec4<f32> {
    let p = q.offset;
    let half_size = q.size * 0.5;
    let coverage = rounded_box_coverage(p, half_size, min(half_size.x, half_size.y), q.pixel);
    let centred = q.uv - vec2<f32>(0.5);
    let metallic = sin(atan2(centred.y, centred.x) * 2.0 + 1.0) * 0.15 + 0.85;
    let facing = max(0.0, dot(centred, vec2<f32>(-0.70710678, -0.70710678)) / max(length(centred), 1e-4));
    let rgb = min(vec3<f32>(1.0), q.color.rgb * metallic + vec3<f32>(facing * facing * 0.4));
    return present(vec4<f32>(rgb, q.color.a * coverage));
}

// Button: a bevel lit from above (the painter darkens the color of a pressed one)
fn button_color(q: QuadPixel) -> vec4<f32> {
    let uv = q.uv;
    let top_light = (1.0 - smoothstep(0.0, 0.2, uv.y)) * 0.25;
    let bottom_dark = (1.0 - smoothstep(0.0, 0.2, 1.0 - uv.y)) * 0.3;
    let rgb = clamp(q.color.rgb + vec3<f32>(top_light - bottom_dark), vec3<f32>(0.0), vec3<f32>(1.0));
    return present(vec4<f32>(rgb, q.color.a * widget_corner_coverage(q, 0.15)));
}

// Button hover: a pulsing light, stronger at the edges
fn button_hover_color(q: QuadPixel) -> vec4<f32> {
    let pulse = sin(uniforms.time * 3.0) * 0.1 + 0.9;
    let uv = q.uv;
    let edge = min(min(uv.x, 1.0 - uv.x), min(uv.y, 1.0 - uv.y));
    let glow = 1.0 - smoothstep(0.0, 0.15, edge);
    let rgb = min(vec3<f32>(1.0), q.color.rgb * pulse + vec3<f32>(0.2, 0.2, 0.3) * glow);
    return present(vec4<f32>(rgb, q.color.a * widget_corner_coverage(q, 0.15)));
}

// Toggle switch track: a pill 0.6 of the widget's height
fn toggle_switch_color(q: QuadPixel) -> vec4<f32> {
    let p = q.offset;
    let half_height = q.size.y * 0.3;
    let half_size = vec2<f32>(max(q.size.x * 0.5 - q.size.y * 0.2, half_height), half_height);
    let coverage = rounded_box_coverage(p, half_size, half_height, q.pixel);
    // Inset: darker under the top edge
    let shade = 0.8 + smoothstep(-half_height, -half_height * 0.67, p.y) * 0.2;
    return present(vec4<f32>(q.color.rgb * shade, q.color.a * coverage));
}

// Toggle switch thumb
fn toggle_thumb_color(q: QuadPixel) -> vec4<f32> {
    let p = q.offset;
    let radius = 0.45 * min(q.size.x, q.size.y);
    let coverage = edge_coverage(length(p) - radius, q.pixel);
    let gradient = 1.2 - q.uv.y * 0.4;
    let facing = max(0.0, dot(p, vec2<f32>(-0.58123819, -0.81373347)) / max(length(p), 1e-4));
    let rgb = min(vec3<f32>(1.0), q.color.rgb * gradient + vec3<f32>(pow(facing, 1.5) * 0.4));
    return present(vec4<f32>(rgb, q.color.a * coverage));
}

// ADSR background: quarter grid lines
fn adsr_grid_color(q: QuadPixel) -> vec4<f32> {
    let grid = grid_lines(q, 0.25);
    return present(vec4<f32>(q.color.rgb + vec3<f32>(grid * 0.15), q.color.a * widget_box_coverage(q)));
}

// Spectrum analyzer bar
fn spectrum_bar_widget_color(q: QuadPixel) -> vec4<f32> {
    let color = spectrum_bar_color(q.uv, q.color);
    return present(vec4<f32>(color.rgb, color.a * widget_box_coverage(q)));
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
fn spectrum_peak_widget_color(q: QuadPixel) -> vec4<f32> {
    let color = spectrum_peak_color(q.uv.y, q.color);
    return present(vec4<f32>(color.rgb, color.a * widget_box_coverage(q)));
}

fn spectrum_peak_color(v: f32, baseColor: vec4<f32>) -> vec4<f32> {
    // Thin horizontal line with glow
    let dist = abs(v - 0.5);
    let core = 1.0 - smoothstep(0.0, 0.15, dist);
    let glow = (1.0 - smoothstep(0.0, 0.4, dist)) * 0.3;
    return vec4<f32>(baseColor.rgb, baseColor.a * min(core + glow, 1.0));
}

// Panel background with rounded corners
fn panel_background_color(q: QuadPixel) -> vec4<f32> {
    let uv = q.uv;
    let size = min(q.size.x, q.size.y);
    // Subtle gradient for depth, and an inner shadow along the edges
    let gradient = 1.0 - uv.y * 0.1;
    let inside = min(min(uv.x, 1.0 - uv.x) * q.size.x, min(uv.y, 1.0 - uv.y) * q.size.y);
    let shade = 0.9 + smoothstep(0.0, max(size * 0.05, 1.0), inside) * 0.1;
    return present(vec4<f32>(q.color.rgb * gradient * shade, q.color.a * widget_corner_coverage(q, 0.08)));
}

// Panel with a brighter border
fn panel_bordered_color(q: QuadPixel) -> vec4<f32> {
    let p = q.offset;
    let size = min(q.size.x, q.size.y);
    let radius = size * 0.06;
    let border = max(size * 0.015, q.pixel);
    let half_size = q.size * 0.5;
    let outer = rounded_box_coverage(p, half_size, radius, q.pixel);
    let inner = rounded_box_coverage(p, half_size - vec2<f32>(border), max(radius - border, 0.0), q.pixel);
    let rgb = min(vec3<f32>(1.0), q.color.rgb + vec3<f32>(0.3 * (1.0 - inner)));
    return present(vec4<f32>(rgb, q.color.a * outer));
}

// Progress bar with animated stripes
fn progress_bar_color(q: QuadPixel) -> vec4<f32> {
    let uv = q.uv;
    let stripe = fract((uv.x + uv.y * 0.5 - uniforms.time * 0.5) / 0.1);
    let stripes = 1.0 - smoothstep(0.0, 0.1, abs(stripe - 0.5));
    let gradient = 1.0 - uv.y * 0.3;
    let rgb = min(vec3<f32>(1.0), q.color.rgb + vec3<f32>(stripes * 0.15)) * gradient;
    return present(vec4<f32>(rgb, q.color.a * widget_box_coverage(q)));
}

// Scope grid overlay: major, minor and centre lines
fn scope_grid_color(q: QuadPixel) -> vec4<f32> {
    let p = q.offset;
    let centre = max(line_coverage(p.x, q.pixel), line_coverage(p.y, q.pixel));
    let grid = max(max(grid_lines(q, 0.25) * 0.4, grid_lines(q, 0.05) * 0.15), centre * 0.5);
    return present(vec4<f32>(q.color.rgb, q.color.a * grid * widget_box_coverage(q)));
}

// LED: body and highlight, lit or dark
fn led_coverage(q: QuadPixel) -> f32 {
    let p = q.offset;
    return edge_coverage(length(p) - 0.45 * min(q.size.x, q.size.y), q.pixel);
}

fn led_highlight(uv: vec2<f32>) -> f32 {
    return 1.0 - smoothstep(0.0, 0.15, distance(uv, vec2<f32>(0.35, 0.35)));
}

fn led_on_color(q: QuadPixel) -> vec4<f32> {
    let coverage = led_coverage(q);
    let uv = q.uv;
    let lit = 1.0 - smoothstep(0.0, 0.5, distance(uv, vec2<f32>(0.5, 0.5)));
    let rgb = min(vec3<f32>(1.0), q.color.rgb * (0.8 + lit * 0.2) + vec3<f32>(led_highlight(uv) * 0.4));
    return present_vivid(vec4<f32>(rgb, q.color.a * coverage));
}

fn led_off_color(q: QuadPixel) -> vec4<f32> {
    let coverage = led_coverage(q);
    let rgb = q.color.rgb * 0.3 + vec3<f32>(led_highlight(q.uv) * 0.3);
    return present(vec4<f32>(rgb, q.color.a * coverage));
}

// Fader groove: a slot 0.3 of the widget's width, dark at the top
fn fader_groove_color(q: QuadPixel) -> vec4<f32> {
    let p = q.offset;
    let half_size = vec2<f32>(q.size.x * 0.15, q.size.y * 0.5);
    let coverage = rounded_box_coverage(p, half_size, min(half_size.x, half_size.y), q.pixel);
    return present(vec4<f32>(q.color.rgb * (0.7 + q.uv.y * 0.3), q.color.a * coverage));
}

// Fader cap: rounded, metallic, with grip ridges
fn fader_cap_color(q: QuadPixel) -> vec4<f32> {
    let uv = q.uv;
    let metallic = sin(uv.x * PI) * 0.15 + 0.85;
    let highlight = (1.0 - smoothstep(0.0, 0.3, uv.y)) * 0.25;
    let grip = sin(uv.y / 0.12 * TWO_PI) * 0.05;
    let rgb = min(vec3<f32>(1.0), q.color.rgb * metallic + vec3<f32>(highlight + grip));
    return present(vec4<f32>(rgb, q.color.a * widget_corner_coverage(q, 0.12)));
}

// Modulation wheel: a ridged cylinder
fn mod_wheel_color(q: QuadPixel) -> vec4<f32> {
    let uv = q.uv;
    let ridge = sin(uv.y / 0.04 * PI) * 0.5 + 0.5;
    let lighting = 0.6 + sin(uv.x * PI) * 0.4;
    let rgb = q.color.rgb * lighting * (0.85 + ridge * 0.15);
    return present(vec4<f32>(rgb, q.color.a * widget_box_coverage(q)));
}

// The derivative is taken here, before the kind is looked at: it needs the same path in every pixel.
fn quad_pixel(input: Quad) -> QuadPixel {
    var q: QuadPixel;
    q.offset = input.offset;
    q.size = input.size;
    q.uv = clamp(input.offset / input.size + vec2<f32>(0.5), vec2<f32>(0.0), vec2<f32>(1.0));
    q.pixel = pixel_size(input.offset.y);
    q.color = input.color;
    q.params = input.params;
    return q;
}

// Two pipelines draw the quads. This one has what nearly every quad on the canvas is, and those come
// interleaved, so nothing else may split a batch (batchPipelineFor in BatchedRenderer2D.cpp).
@fragment
fn fs_quad(input: Quad) -> @location(0) vec4<f32> {
    let q = quad_pixel(input);
    switch (input.kind) {
        case KIND_TEXT: { return glyph_color(q); }
        case KIND_SHAPE: { return shape_color(q); }
        case KIND_STROKE: { return stroke_color(q); }
        case KIND_SLIDER_TRACK: { return slider_track_color(q); }
        case KIND_SLIDER_FILL: { return slider_fill_color(q); }
        case KIND_SLIDER_HANDLE: { return slider_handle_color(q); }
        default: { return present(input.color); }
    }
}

// The widgets a panel has a few of. A GPU pays for a shader's size even where the branch is not
// taken, so they stay out of the one that draws the text.
@fragment
fn fs_widget(input: Quad) -> @location(0) vec4<f32> {
    let q = quad_pixel(input);
    switch (input.kind) {
        case KIND_KNOB_HIGHLIGHT: { return knob_highlight_color(q); }
        case KIND_DIAL_TICKS: { return dial_ticks_color(q); }
        case KIND_BUTTON: { return button_color(q); }
        case KIND_BUTTON_HOVER: { return button_hover_color(q); }
        case KIND_TOGGLE_SWITCH: { return toggle_switch_color(q); }
        case KIND_TOGGLE_THUMB: { return toggle_thumb_color(q); }
        case KIND_VU_METER: { return vu_meter_color(q); }
        case KIND_ADSR_GRID: { return adsr_grid_color(q); }
        case KIND_PANEL_BACKGROUND: { return panel_background_color(q); }
        case KIND_PANEL_BORDERED: { return panel_bordered_color(q); }
        case KIND_LED_ON: { return led_on_color(q); }
        case KIND_LED_OFF: { return led_off_color(q); }
        case KIND_SPECTRUM_BAR: { return spectrum_bar_widget_color(q); }
        case KIND_SPECTRUM_PEAK: { return spectrum_peak_widget_color(q); }
        case KIND_PROGRESS_BAR: { return progress_bar_color(q); }
        case KIND_MOD_WHEEL: { return mod_wheel_color(q); }
        case KIND_SCOPE_GRID: { return scope_grid_color(q); }
        case KIND_FADER_GROOVE: { return fader_groove_color(q); }
        case KIND_FADER_CAP: { return fader_cap_color(q); }
        default: { return present(input.color); }
    }
}

// ============================================================================
// PIXEL FONT TEXT RENDERING
// ============================================================================
// Generated from wasm/include/BespokeWasm/pixel_font_glyphs.inc
// ============================================================================
// Live analyzer: reads buffers written by analyzer_fft.wgsl this frame, so the
// scope/spectrum never round-trip through the CPU.
// ============================================================================
@group(0) @binding(3) var<storage, read> analysisSamples: array<f32>;
@group(0) @binding(4) var<storage, read> analysisSpectrum: array<f32>;

// The buffer holds windows of LIVE_WINDOW samples: 0 is the docked analyzer's, the
// rest one per module view (the quad's params.x). The docked scope shows the newest 256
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
fn fs_live_waveform(input: Quad) -> @location(0) vec4<f32> {
    let uv = input.offset / input.size + vec2<f32>(0.5);
    let uvPerPixel = fwidth(input.offset) / input.size;
    let window = u32(input.params.x + 0.5);
    let last = f32(live_waveform_count(window) - 1u);
    let x0 = (uv.x - uvPerPixel.x * 0.5) * last;
    let x1 = (uv.x + uvPerPixel.x * 0.5) * last;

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
    let y = uv.y;
    let distUv = max(max(yTop - y, y - yBottom), 0.0);
    let distPx = distUv / max(uvPerPixel.y, 1e-6);
    let coverage = clamp(1.0 - distPx, 0.0, 1.0);

    let background = vec4<f32>(0.1, 0.1, 0.1, 1.0);
    return present(mix(background, vec4<f32>(input.color.rgb, 1.0), coverage * input.color.a));
}

// Quad-filling spectrum: one bar per bin with a 1px gap and a 2px peak cap,
// matching drawSpectrum()'s per-bar quads.
@fragment
fn fs_live_spectrum(input: Quad) -> @location(0) vec4<f32> {
    let uv = input.offset / input.size + vec2<f32>(0.5);
    let uvPerPixel = fwidth(input.offset) / input.size;
    let bins = max(u32(uniforms.analyzerBins), 1u);
    let fx = uv.x * f32(bins);
    let bin = min(u32(fx), bins - 1u);
    let value = clamp(analysisSpectrum[u32(input.params.x + 0.5) * bins + bin], 0.0, 1.0);

    // Bar-local x in 0..1 over (barWidth - 1px), like the CPU path.
    let barWidthUv = 1.0 / f32(bins);
    let gapFrac = min(uvPerPixel.x / barWidthUv, 0.5);
    let localX = fract(fx) / (1.0 - gapFrac);
    if (localX > 1.0) {
        return vec4<f32>(0.0);
    }

    let y = uv.y;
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
    // params.x is the glyph's index, 0-100
    @fragment
    fn fs_pixel_text(input: Quad) -> @location(0) vec4<f32> {
        let charIdx = clamp(i32(input.params.x + 0.5), 0, 100);
        let uv = input.offset / input.size + vec2<f32>(0.5);

        let px = clamp(i32(uv.x * 5.0), 0, 4);
        let py = clamp(i32(uv.y * 7.0), 0, 6);

        let colData = FONT_COLS[charIdx * 5 + px];
        let pixelOn = (colData >> u32(py)) & 1u;

        if (pixelOn == 0u) {
            return vec4<f32>(0.0, 0.0, 0.0, 0.0);
        }

        return present(input.color);
    }
// @pixel-font-glyph-data-end
