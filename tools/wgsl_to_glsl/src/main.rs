//! WGSL -> GLSL ES 3.00 for the WebGL2 backend.
//!
//! `wasm/shaders/*.wgsl` is the only hand-written shader source. This tool translates every
//! vertex and fragment entry point of a WGSL module with naga into one GLSL ES 3.00 file per
//! entry point, plus a reflection header naming the GLSL identifier naga gave each
//! `@group/@binding` (uniform blocks and combined samplers). The output is checked in under
//! `wasm/shaders/glsl/`, so a build never needs this tool; CI runs it with `--check` and fails
//! when the checked-in files are stale.
//!
//! Usage:
//!   wgsl_to_glsl [--check] --out-dir <dir> <name>=<file.wgsl>...
//!
//! Entry points that read `var<storage>` cannot be expressed in GLSL ES 3.00 and are skipped
//! (they are WebGPU-only; the reflection header lists them). Any other translation error fails.

use std::collections::BTreeMap;
use std::fmt::Write as _;
use std::path::{Path, PathBuf};
use std::process::ExitCode;

use naga::back::glsl;
use naga::valid::{Capabilities, ValidationFlags, Validator};

const GLSL_ES_VERSION: u16 = 300;

/// One generated file: path relative to the output directory and its contents.
struct Output {
    rel_path: String,
    contents: String,
}

/// A GLSL name for one WGSL resource binding, as seen by one entry point.
struct BindingName {
    entry_point: String,
    group: u32,
    binding: u32,
    kind: &'static str,
    gl_name: String,
}

fn stage_ext(stage: naga::ShaderStage) -> Option<&'static str> {
    match stage {
        naga::ShaderStage::Vertex => Some("vert"),
        naga::ShaderStage::Fragment => Some("frag"),
        _ => None,
    }
}

fn translate_module(name: &str, path: &Path) -> Result<(Vec<Output>, Vec<BindingName>, Vec<String>), String> {
    let source = std::fs::read_to_string(path).map_err(|e| format!("{}: {e}", path.display()))?;
    let module = naga::front::wgsl::parse_str(&source)
        .map_err(|e| format!("{}: {}", path.display(), e.emit_to_string(&source)))?;

    // Validate with the capabilities WebGPU itself allows; the GLSL writer reports anything
    // GLSL ES 3.00 lacks.
    let info = Validator::new(ValidationFlags::all(), Capabilities::empty())
        .validate(&module)
        .map_err(|e| format!("{}: {}", path.display(), e.emit_to_string(&source)))?;

    let options = glsl::Options {
        version: glsl::Version::new_gles(GLSL_ES_VERSION),
        // No ADJUST_COORDINATE_SPACE: WebGL2 draws straight into the default framebuffer, whose
        // clip-space Y already points up as in WebGPU. Depth is unused (no depth attachment).
        writer_flags: glsl::WriterFlags::empty(),
        binding_map: Default::default(),
        zero_initialize_workgroup_memory: false,
    };

    let mut outputs = Vec::new();
    let mut bindings = Vec::new();
    let mut skipped = Vec::new();

    for (index, ep) in module.entry_points.iter().enumerate() {
        let Some(ext) = stage_ext(ep.stage) else { continue };

        let ep_info = info.get_entry_point(index);
        let uses_storage = module.global_variables.iter().any(|(handle, var)| {
            matches!(var.space, naga::AddressSpace::Storage { .. }) && !ep_info[handle].is_empty()
        });
        if uses_storage {
            skipped.push(ep.name.clone());
            continue;
        }

        // A module holding only this entry point, compacted, so the GLSL carries only the
        // constants, helpers and types it reaches (naga writes every module constant otherwise).
        let mut single = module.clone();
        single.entry_points.retain(|e| e.name == ep.name && e.stage == ep.stage);
        naga::compact::compact(&mut single, naga::compact::KeepUnused::No);
        // compact() keeps every named constant; un-name those no remaining function reads
        // (the frontend folds constant initialisers, so only function bodies refer to them).
        let mut used_constants = std::collections::HashSet::new();
        let bodies = single.functions.iter().map(|(_, f)| f).chain(single.entry_points.iter().map(|e| &e.function));
        for function in bodies {
            for (_, expr) in function.expressions.iter() {
                if let naga::Expression::Constant(handle) = expr {
                    used_constants.insert(*handle);
                }
            }
        }
        for (handle, constant) in single.constants.iter_mut() {
            if !used_constants.contains(&handle) {
                constant.name = None;
            }
        }
        naga::compact::compact(&mut single, naga::compact::KeepUnused::No);
        let single_info = Validator::new(ValidationFlags::all(), Capabilities::empty())
            .validate(&single)
            .map_err(|e| format!("{name}::{} (compacted): {e}", ep.name))?;

        let pipeline_options = glsl::PipelineOptions {
            shader_stage: ep.stage,
            entry_point: ep.name.clone(),
            multiview: None,
        };
        let mut text = String::new();
        let mut writer = glsl::Writer::new(
            &mut text,
            &single,
            &single_info,
            &options,
            &pipeline_options,
            naga::proc::BoundsCheckPolicies::default(),
        )
        .map_err(|e| format!("{name}::{}: {e}", ep.name))?;
        let reflection = writer.write().map_err(|e| format!("{name}::{}: {e}", ep.name))?;
        let module = &single;

        // Uniform blocks: reflection.uniforms maps the global to the block name.
        let mut ep_bindings: Vec<BindingName> = Vec::new();
        for (handle, gl_name) in &reflection.uniforms {
            let var = &module.global_variables[*handle];
            if let Some(rb) = &var.binding {
                ep_bindings.push(BindingName {
                    entry_point: ep.name.clone(),
                    group: rb.group,
                    binding: rb.binding,
                    kind: "UniformBlock",
                    gl_name: gl_name.clone(),
                });
            }
        }
        // Combined samplers: the texture's binding names the sampler2D uniform.
        for (gl_name, mapping) in &reflection.texture_mapping {
            let var = &module.global_variables[mapping.texture];
            if let Some(rb) = &var.binding {
                ep_bindings.push(BindingName {
                    entry_point: ep.name.clone(),
                    group: rb.group,
                    binding: rb.binding,
                    kind: "CombinedSampler",
                    gl_name: gl_name.clone(),
                });
            }
        }
        ep_bindings.sort_by(|a, b| (a.group, a.binding).cmp(&(b.group, b.binding)));
        bindings.extend(ep_bindings);

        // WebGL requires `#version 300 es` on the first line, so the banner goes after it.
        let wgsl_name = path.file_name().map(|f| f.to_string_lossy().into_owned()).unwrap_or_default();
        let (version_line, body) = text.split_once('\n').ok_or_else(|| format!("{name}::{}: empty output", ep.name))?;
        if !version_line.starts_with("#version") {
            return Err(format!("{name}::{}: expected #version first, got '{version_line}'", ep.name));
        }
        let mut contents = String::new();
        let _ = writeln!(contents, "{version_line}");
        let _ = writeln!(
            contents,
            "// Generated from wasm/shaders/{wgsl_name} ({}) by tools/wgsl_to_glsl - do not edit.",
            ep.name
        );
        contents.push_str(body);
        outputs.push(Output {
            rel_path: format!("{name}.{}.{ext}", ep.name),
            contents,
        });
    }

    Ok((outputs, bindings, skipped))
}

fn reflection_header(modules: &BTreeMap<String, (Vec<BindingName>, Vec<String>)>) -> String {
    let mut out = String::new();
    out.push_str("// Generated by tools/wgsl_to_glsl - do not edit.\n");
    out.push_str("// GLSL names naga gave each WGSL @group/@binding, per entry point.\n");
    out.push_str("// Included by WebGL2Renderer.cpp after GlslBindingName is declared.\n\n");
    for (name, (bindings, skipped)) in modules {
        let _ = writeln!(out, "static const GlslBindingName k{}GlslBindings[] = {{", camel(name));
        for b in bindings {
            let _ = writeln!(
                out,
                "   {{ \"{}\", {}, {}, GlslBindingKind::{}, \"{}\" }},",
                b.entry_point, b.group, b.binding, b.kind, b.gl_name
            );
        }
        out.push_str("};\n\n");
        let _ = writeln!(
            out,
            "// WebGPU-only (read var<storage>, which GLSL ES 3.00 lacks): {}\n",
            if skipped.is_empty() { "none".to_string() } else { skipped.join(", ") }
        );
    }
    out
}

fn camel(name: &str) -> String {
    let mut out = String::new();
    let mut upper = true;
    for c in name.chars() {
        if c == '_' || c == '-' {
            upper = true;
        } else if upper {
            out.extend(c.to_uppercase());
            upper = false;
        } else {
            out.push(c);
        }
    }
    out
}

fn run() -> Result<bool, String> {
    let mut check = false;
    let mut out_dir: Option<PathBuf> = None;
    let mut inputs: Vec<(String, PathBuf)> = Vec::new();

    let mut args = std::env::args().skip(1);
    while let Some(arg) = args.next() {
        match arg.as_str() {
            "--check" => check = true,
            "--out-dir" => out_dir = Some(args.next().ok_or("--out-dir needs a value")?.into()),
            "-h" | "--help" => {
                println!("usage: wgsl_to_glsl [--check] --out-dir <dir> <name>=<file.wgsl>...");
                return Ok(true);
            }
            other => {
                let (name, path) = other
                    .split_once('=')
                    .ok_or_else(|| format!("expected <name>=<file.wgsl>, got '{other}'"))?;
                inputs.push((name.to_string(), path.into()));
            }
        }
    }
    let out_dir = out_dir.ok_or("--out-dir is required")?;
    if inputs.is_empty() {
        return Err("no WGSL inputs given".into());
    }

    let mut outputs: Vec<Output> = Vec::new();
    let mut reflection: BTreeMap<String, (Vec<BindingName>, Vec<String>)> = BTreeMap::new();
    for (name, path) in &inputs {
        let (files, bindings, skipped) = translate_module(name, path)?;
        outputs.extend(files);
        reflection.insert(name.clone(), (bindings, skipped));
    }
    outputs.push(Output {
        rel_path: "GlslReflection.inc".into(),
        contents: reflection_header(&reflection),
    });
    outputs.sort_by(|a, b| a.rel_path.cmp(&b.rel_path));

    // Files in the output directory that this run would not write are stale.
    let expected: Vec<&str> = outputs.iter().map(|o| o.rel_path.as_str()).collect();
    let mut stale: Vec<PathBuf> = Vec::new();
    if let Ok(entries) = std::fs::read_dir(&out_dir) {
        for entry in entries.flatten() {
            let fname = entry.file_name().to_string_lossy().into_owned();
            let generated = fname.ends_with(".vert") || fname.ends_with(".frag") || fname == "GlslReflection.inc";
            if generated && !expected.contains(&fname.as_str()) {
                stale.push(entry.path());
            }
        }
    }

    if check {
        let mut ok = true;
        for o in &outputs {
            let path = out_dir.join(&o.rel_path);
            match std::fs::read_to_string(&path) {
                Ok(existing) if existing == o.contents => {}
                Ok(_) => {
                    eprintln!("stale: {}", path.display());
                    ok = false;
                }
                Err(_) => {
                    eprintln!("missing: {}", path.display());
                    ok = false;
                }
            }
        }
        for s in &stale {
            eprintln!("not generated any more: {}", s.display());
            ok = false;
        }
        if !ok {
            eprintln!("Generated GLSL is out of date: run `npm run gen:glsl` and commit the result.");
        }
        return Ok(ok);
    }

    std::fs::create_dir_all(&out_dir).map_err(|e| format!("{}: {e}", out_dir.display()))?;
    for o in &outputs {
        let path = out_dir.join(&o.rel_path);
        if std::fs::read_to_string(&path).ok().as_deref() != Some(o.contents.as_str()) {
            std::fs::write(&path, &o.contents).map_err(|e| format!("{}: {e}", path.display()))?;
        }
    }
    for s in &stale {
        std::fs::remove_file(s).map_err(|e| format!("{}: {e}", s.display()))?;
    }
    println!("wgsl_to_glsl: {} files in {}", outputs.len(), out_dir.display());
    Ok(true)
}

fn main() -> ExitCode {
    match run() {
        Ok(true) => ExitCode::SUCCESS,
        Ok(false) => ExitCode::FAILURE,
        Err(e) => {
            eprintln!("wgsl_to_glsl: {e}");
            ExitCode::from(2)
        }
    }
}
