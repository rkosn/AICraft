use crate::theme;
use eframe::egui;
use std::collections::HashSet;
use std::path::{Path, PathBuf};
use std::sync::mpsc;

/// 工作流中引用的模型文件类型。
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash, PartialOrd, Ord)]
pub enum DependencyKind {
    Checkpoint,
    Lora,
    Vae,
    Clip,
    Unet,
    ControlNet,
    Upscale,
    Model,
}

impl DependencyKind {
    pub fn label(self) -> &'static str {
        match self {
            Self::Checkpoint => "Checkpoint",
            Self::Lora => "LoRA",
            Self::Vae => "VAE",
            Self::Clip => "CLIP",
            Self::Unet => "UNET / 扩散模型",
            Self::ControlNet => "ControlNet",
            Self::Upscale => "放大模型",
            Self::Model => "其他模型",
        }
    }
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct ModelDependency {
    pub kind: DependencyKind,
    pub name: String,
    pub node_type: String,
    /// 节点 `properties.models` 中标注的官方下载地址。
    pub url: Option<String>,
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct CustomNodeDependency {
    pub node_type: String,
    /// UI 工作流中 `properties.aux_id` 给出的仓库提示（owner/repo）。
    pub repo: Option<String>,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum WorkflowFormat {
    Ui,
    Api,
}

impl WorkflowFormat {
    pub fn label(self) -> &'static str {
        match self {
            Self::Ui => "UI 工作流",
            Self::Api => "API 工作流",
        }
    }
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct WorkflowReport {
    pub format: WorkflowFormat,
    pub models: Vec<ModelDependency>,
    pub custom_nodes: Vec<CustomNodeDependency>,
    pub warnings: Vec<String>,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum LocalStatus {
    Found,
    Missing,
    Unchecked,
}

impl LocalStatus {
    pub fn label(self) -> &'static str {
        match self {
            Self::Found => "本地已找到",
            Self::Missing => "本地缺失",
            Self::Unchecked => "未检查",
        }
    }
}

/// 解析 ComfyUI workflow JSON（UI 格式的 `nodes` 或 API 格式的 `class_type/inputs`）。
pub fn parse_workflow(input: &str) -> Result<WorkflowReport, String> {
    let trimmed = input.trim().trim_start_matches('\u{feff}');
    if trimmed.is_empty() {
        return Err("工作流内容为空".into());
    }
    let value: serde_json::Value =
        serde_json::from_str(trimmed).map_err(|e| format!("JSON 解析失败：{e}"))?;
    let object = value
        .as_object()
        .ok_or_else(|| "工作流 JSON 顶层必须是对象".to_owned())?;
    if let Some(nodes) = object.get("nodes").and_then(|value| value.as_array()) {
        return Ok(parse_ui_workflow(nodes));
    }
    if object
        .values()
        .any(|value| value.get("class_type").is_some())
    {
        return Ok(parse_api_workflow(object));
    }
    Err("未识别的 ComfyUI 工作流格式：需要包含 nodes 数组或 class_type 节点".into())
}

fn parse_ui_workflow(nodes: &[serde_json::Value]) -> WorkflowReport {
    let mut models = Vec::new();
    let mut custom_nodes = Vec::new();
    let mut warnings = Vec::new();
    let mut seen_models = HashSet::new();
    let mut seen_nodes = HashSet::new();
    for node in nodes {
        let Some(node_type) = node.get("type").and_then(|value| value.as_str()) else {
            continue;
        };
        let node_type = node_type.trim();
        if node_type.is_empty() || frontend_only(node_type) {
            continue;
        }
        let properties = node.get("properties");
        if !core_node_with_properties(node_type, properties)
            && seen_nodes.insert(node_type.to_owned())
        {
            let repo = properties
                .and_then(|properties| properties.get("aux_id"))
                .and_then(|value| value.as_str())
                .map(str::trim)
                .filter(|value| !value.is_empty())
                .map(normalize_repo);
            custom_nodes.push(CustomNodeDependency {
                node_type: node_type.to_owned(),
                repo,
            });
        }
        let Some(widgets) = node.get("widgets_values") else {
            continue;
        };
        match widgets {
            serde_json::Value::Array(values) => {
                for value in values {
                    collect_model_strings(value, node_type, None, &mut models, &mut seen_models);
                }
            }
            serde_json::Value::Object(entries) => {
                for (key, value) in entries {
                    collect_model_strings(
                        value,
                        node_type,
                        Some(key.as_str()),
                        &mut models,
                        &mut seen_models,
                    );
                }
            }
            serde_json::Value::String(value) => {
                collect_model_strings(widgets, node_type, None, &mut models, &mut seen_models);
                let _ = value;
            }
            _ => {}
        }
    }
    attach_model_urls(nodes, &mut models);
    if models.is_empty() && custom_nodes.is_empty() && nodes.is_empty() {
        warnings.push("工作流中没有节点".into());
    }
    WorkflowReport {
        format: WorkflowFormat::Ui,
        models,
        custom_nodes,
        warnings,
    }
}

fn parse_api_workflow(nodes: &serde_json::Map<String, serde_json::Value>) -> WorkflowReport {
    let mut models = Vec::new();
    let mut custom_nodes = Vec::new();
    let mut seen_models = HashSet::new();
    let mut seen_nodes = HashSet::new();
    for node in nodes.values() {
        let Some(class_type) = node.get("class_type").and_then(|value| value.as_str()) else {
            continue;
        };
        let class_type = class_type.trim();
        if class_type.is_empty() || frontend_only(class_type) {
            continue;
        }
        if !core_node(class_type) && seen_nodes.insert(class_type.to_owned()) {
            custom_nodes.push(CustomNodeDependency {
                node_type: class_type.to_owned(),
                repo: None,
            });
        }
        let Some(inputs) = node.get("inputs").and_then(|value| value.as_object()) else {
            continue;
        };
        for (key, value) in inputs {
            collect_model_strings(
                value,
                class_type,
                Some(key.as_str()),
                &mut models,
                &mut seen_models,
            );
        }
    }
    WorkflowReport {
        format: WorkflowFormat::Api,
        models,
        custom_nodes,
        warnings: Vec::new(),
    }
}

fn collect_model_strings(
    value: &serde_json::Value,
    node_type: &str,
    input_name: Option<&str>,
    models: &mut Vec<ModelDependency>,
    seen: &mut HashSet<(DependencyKind, String)>,
) {
    match value {
        serde_json::Value::String(text) => {
            if let Some(kind) = classify_model_reference(node_type, input_name, text) {
                let name = text.trim().to_owned();
                if seen.insert((kind, name.clone())) {
                    models.push(ModelDependency {
                        kind,
                        name,
                        node_type: node_type.to_owned(),
                        url: None,
                    });
                }
            }
        }
        serde_json::Value::Array(items) => {
            for item in items {
                collect_model_strings(item, node_type, input_name, models, seen);
            }
        }
        serde_json::Value::Object(entries) => {
            for (key, item) in entries {
                collect_model_strings(item, node_type, Some(key.as_str()), models, seen);
            }
        }
        _ => {}
    }
}

/// 判断一个字符串是否是模型文件引用，并推断其依赖类型。
fn classify_model_reference(
    node_type: &str,
    input_name: Option<&str>,
    value: &str,
) -> Option<DependencyKind> {
    let name = value.trim();
    if !looks_like_model_file(name) {
        return None;
    }
    if let Some(kind) = input_name.and_then(|key| kind_from_input(key, node_type)) {
        return Some(kind);
    }
    Some(kind_from_node_type(node_type))
}

fn looks_like_model_file(name: &str) -> bool {
    if name.is_empty()
        || name.len() > 260
        || name.contains("://")
        || name.chars().any(|c| c.is_whitespace() || c.is_control())
    {
        return false;
    }
    let Some((_, extension)) = name.rsplit_once('.') else {
        return false;
    };
    matches!(
        extension.to_ascii_lowercase().as_str(),
        "safetensors" | "ckpt" | "pt" | "pth" | "bin" | "gguf" | "onnx" | "sft"
    )
}

fn kind_from_input(key: &str, node_type: &str) -> Option<DependencyKind> {
    let key = key.to_ascii_lowercase();
    if key == "ckpt_name" || key == "checkpoint" {
        return Some(DependencyKind::Checkpoint);
    }
    if key == "lora_name" || key == "lora" {
        return Some(DependencyKind::Lora);
    }
    if key == "vae_name" || key == "vae" {
        return Some(DependencyKind::Vae);
    }
    if key.starts_with("clip_name") || key == "clip_vision" || key == "clip_vision_name" {
        return Some(DependencyKind::Clip);
    }
    if key == "unet_name" || key == "diffusion_model" || key == "diffusion_model_name" {
        return Some(DependencyKind::Unet);
    }
    if key == "control_net_name" || key == "controlnet_name" {
        return Some(DependencyKind::ControlNet);
    }
    if key == "upscale_model" || key == "upscale_model_name" {
        return Some(DependencyKind::Upscale);
    }
    if key == "model_name" && node_type.to_ascii_lowercase().contains("upscale") {
        return Some(DependencyKind::Upscale);
    }
    None
}

fn kind_from_node_type(node_type: &str) -> DependencyKind {
    let lower = node_type.to_ascii_lowercase();
    if lower.contains("controlnet") || lower.contains("control_net") {
        DependencyKind::ControlNet
    } else if lower.contains("upscale") {
        DependencyKind::Upscale
    } else if lower.contains("lora") {
        DependencyKind::Lora
    } else if lower.contains("vae") {
        DependencyKind::Vae
    } else if lower.contains("checkpoint") || lower.contains("ckpt") {
        DependencyKind::Checkpoint
    } else if lower.contains("clip") {
        DependencyKind::Clip
    } else if lower.contains("unet") || lower.contains("diffusion") {
        DependencyKind::Unet
    } else {
        DependencyKind::Model
    }
}

fn normalize_repo(value: &str) -> String {
    let value = value
        .trim()
        .trim_end_matches(".git")
        .trim_start_matches("https://github.com/")
        .trim_start_matches("http://github.com/")
        .trim_start_matches("github.com/");
    value.trim_matches('/').to_owned()
}

fn frontend_only(node_type: &str) -> bool {
    matches!(
        node_type,
        "Note" | "MarkdownNote" | "Reroute" | "PrimitiveNode" | "GetNode" | "SetNode"
    )
}

fn core_node(node_type: &str) -> bool {
    CORE_NODES.contains(&node_type)
}

fn core_node_with_properties(node_type: &str, properties: Option<&serde_json::Value>) -> bool {
    core_node(node_type)
        || properties
            .and_then(|properties| properties.get("cnr_id"))
            .and_then(|value| value.as_str())
            .is_some_and(|id| id.eq_ignore_ascii_case("comfy-core"))
}

fn attach_model_urls(nodes: &[serde_json::Value], models: &mut [ModelDependency]) {
    let mut urls = std::collections::HashMap::new();
    for node in nodes {
        let Some(entries) = node
            .get("properties")
            .and_then(|properties| properties.get("models"))
            .and_then(|value| value.as_array())
        else {
            continue;
        };
        for entry in entries {
            let Some(name) = entry.get("name").and_then(|value| value.as_str()) else {
                continue;
            };
            let Some(url) = entry.get("url").and_then(|value| value.as_str()) else {
                continue;
            };
            let url = url.trim();
            if !(url.starts_with("https://") || url.starts_with("http://")) {
                continue;
            }
            let key = name.trim().replace('\\', "/").to_ascii_lowercase();
            if !key.is_empty() {
                urls.entry(key).or_insert_with(|| url.to_owned());
            }
        }
    }
    if urls.is_empty() {
        return;
    }
    for model in models {
        let key = model.name.trim().replace('\\', "/").to_ascii_lowercase();
        let basename = key.rsplit('/').next().unwrap_or(&key).to_owned();
        model.url = urls.get(&key).or_else(|| urls.get(&basename)).cloned();
    }
}

/// ComfyUI 内置节点类型；未列出的类型按自定义节点提示（启发式，可能包含新增内置节点）。
const CORE_NODES: &[&str] = &[
    "KSampler",
    "KSamplerAdvanced",
    "CheckpointLoaderSimple",
    "CheckpointLoader",
    "ImageOnlyCheckpointLoader",
    "unCLIPCheckpointLoader",
    "LoraLoader",
    "LoraLoaderModelOnly",
    "VAELoader",
    "CLIPLoader",
    "DualCLIPLoader",
    "TripleCLIPLoader",
    "QuadrupleCLIPLoader",
    "CLIPVisionLoader",
    "CLIPSetLastLayer",
    "CLIPTextEncode",
    "UNETLoader",
    "ControlNetLoader",
    "ControlNetApply",
    "ControlNetApplyAdvanced",
    "UpscaleModelLoader",
    "ImageUpscaleWithModel",
    "EmptyLatentImage",
    "EmptySD3LatentImage",
    "EmptyFluxLatentImage",
    "VAEDecode",
    "VAEDecodeTiled",
    "VAEEncode",
    "VAEEncodeTiled",
    "SaveImage",
    "PreviewImage",
    "LoadImage",
    "ImageScale",
    "ImageScaleBy",
    "ImageScaleToTotalPixels",
    "ImageBatch",
    "ImageInvert",
    "ImageBlend",
    "ImageCrop",
    "ImagePad",
    "ImageSharpen",
    "ImageBlur",
    "ImageCompositeMasked",
    "ImageFromBatch",
    "RepeatImageBatch",
    "LatentUpscale",
    "LatentUpscaleBy",
    "LatentFromBatch",
    "LatentBatch",
    "LatentInterpolate",
    "SetLatentNoiseMask",
    "ModelSamplingDiscrete",
    "ModelSamplingSD3",
    "ModelSamplingFlux",
    "ModelSamplingAuraFlow",
    "ModelSamplingContinuousEDM",
    "BasicScheduler",
    "KSamplerSelect",
    "RandomNoise",
    "SamplerCustom",
    "SamplerCustomAdvanced",
    "CFGGuider",
    "BasicGuider",
    "DualCFGGuider",
    "ConditioningCombine",
    "ConditioningConcat",
    "ConditioningSetArea",
    "ConditioningSetAreaPercentage",
    "ConditioningSetAreaStrength",
    "ConditioningSetMask",
    "ConditioningSetMaskAndCombine",
    "ConditioningAverage",
    "ConditioningZeroOut",
    "ConditioningSetTimestepRange",
    "ConditioningSetProperties",
    "ConditioningSetPropertiesAndCombine",
    "ConditioningToMask",
    "SaveLatent",
    "PreviewAny",
    "ResolutionSelector",
];

/// 配置了 ComfyUI 目录或额外模型目录时扫描本地依赖，用于标记缺失。
#[derive(Clone, Debug, Default)]
pub struct LocalInventory {
    pub configured: bool,
    pub comfy_dir: Option<PathBuf>,
    pub model_dirs: Vec<PathBuf>,
    pub warnings: Vec<String>,
    model_files: HashSet<String>,
    model_paths: HashSet<String>,
    models_scanned: bool,
    installed_nodes: Vec<String>,
    node_identifiers: HashSet<String>,
}

const MAX_SCAN_FILES: usize = 50_000;

pub fn scan_local(comfy_root: &str, extra_model_paths: &str) -> LocalInventory {
    let root = comfy_root.trim();
    let extra_dirs = crate::settings::split_extra_model_paths(extra_model_paths);
    let mut inventory = LocalInventory::default();
    if root.is_empty() && extra_dirs.is_empty() {
        return inventory;
    }
    inventory.configured = true;
    let mut model_dirs: Vec<PathBuf> = Vec::new();
    let mut seen_dirs: HashSet<String> = HashSet::new();
    let push_dir = |dir: PathBuf, model_dirs: &mut Vec<PathBuf>, seen: &mut HashSet<String>| {
        if !dir.is_dir() {
            return;
        }
        let key = dir.to_string_lossy().to_ascii_lowercase();
        if seen.insert(key) {
            model_dirs.push(dir);
        }
    };
    if !root.is_empty() {
        match crate::plugins::comfy_directory(Path::new(root)) {
            Some(comfy_dir) => {
                inventory.comfy_dir = Some(comfy_dir.clone());
                push_dir(comfy_dir.join("models"), &mut model_dirs, &mut seen_dirs);
                for yaml in ["extra_model_paths.yaml", "extra_model_paths.yml"] {
                    let path = comfy_dir.join(yaml);
                    if let Ok(text) = std::fs::read_to_string(&path) {
                        for dir in parse_extra_model_paths_yaml(&text, &comfy_dir) {
                            push_dir(dir, &mut model_dirs, &mut seen_dirs);
                        }
                    }
                }
                scan_custom_nodes(&comfy_dir, &mut inventory);
            }
            None => inventory
                .warnings
                .push("已配置的 ComfyUI 目录无效，未检查自定义节点".into()),
        }
    }
    for dir in extra_dirs {
        push_dir(dir, &mut model_dirs, &mut seen_dirs);
    }
    if !model_dirs.is_empty() {
        inventory.models_scanned = true;
        let mut scanned = 0usize;
        let mut visited = HashSet::new();
        for dir in &model_dirs {
            scan_model_dir(dir, &mut inventory, &mut scanned, &mut visited);
        }
    }
    inventory.model_dirs = model_dirs;
    inventory
}

fn scan_model_dir(
    root: &Path,
    inventory: &mut LocalInventory,
    scanned: &mut usize,
    visited: &mut HashSet<String>,
) {
    let mut stack = vec![(root.to_path_buf(), String::new(), 0usize)];
    while let Some((directory, relative, depth)) = stack.pop() {
        if depth > 8 || *scanned >= MAX_SCAN_FILES {
            continue;
        }
        let visit_key = std::fs::canonicalize(&directory)
            .map(|path| path.to_string_lossy().to_ascii_lowercase())
            .unwrap_or_else(|_| directory.to_string_lossy().to_ascii_lowercase());
        if !visited.insert(visit_key) {
            continue;
        }
        let Ok(entries) = std::fs::read_dir(&directory) else {
            continue;
        };
        for entry in entries.flatten() {
            if *scanned >= MAX_SCAN_FILES {
                break;
            }
            let path = entry.path();
            let name = entry.file_name().to_string_lossy().into_owned();
            if name.starts_with('.') {
                continue;
            }
            if path.is_dir() {
                let child = if relative.is_empty() {
                    name
                } else {
                    format!("{relative}/{name}")
                };
                stack.push((path, child, depth + 1));
            } else if path.is_file() {
                *scanned += 1;
                inventory.model_files.insert(name.to_ascii_lowercase());
                let relative_path = if relative.is_empty() {
                    name
                } else {
                    format!("{relative}/{name}")
                };
                inventory
                    .model_paths
                    .insert(relative_path.to_ascii_lowercase());
            }
        }
    }
}

fn scan_custom_nodes(comfy_dir: &Path, inventory: &mut LocalInventory) {
    let nodes_dir = comfy_dir.join("custom_nodes");
    let Ok(entries) = std::fs::read_dir(&nodes_dir) else {
        return;
    };
    for entry in entries.flatten() {
        let path = entry.path();
        if !path.is_dir() {
            continue;
        }
        let name = entry.file_name().to_string_lossy().to_ascii_lowercase();
        if name.starts_with('.') || name.starts_with("__pycache__") {
            continue;
        }
        collect_node_identifiers(&path, 0, &mut inventory.node_identifiers);
        inventory.installed_nodes.push(name);
    }
}

/// 解析 ComfyUI 的 extra_model_paths.yaml：收集各分组下 base_path 与模型目录条目。
fn parse_extra_model_paths_yaml(text: &str, base_dir: &Path) -> Vec<PathBuf> {
    let lines: Vec<&str> = text.lines().collect();
    let mut dirs = Vec::new();
    let mut section_base: Option<PathBuf> = None;
    let mut index = 0usize;
    let resolve = |value: &str, section_base: &Option<PathBuf>, dirs: &mut Vec<PathBuf>| {
        let value = value.trim().trim_matches('"').trim_matches('\'').trim();
        if value.is_empty() || matches!(value, "|" | ">" | "|-" | ">-" | "|+" | ">+") {
            return;
        }
        let candidate = PathBuf::from(value);
        let resolved = if candidate.is_absolute() {
            candidate
        } else {
            let base = section_base.as_deref().unwrap_or(base_dir);
            base.join(candidate)
        };
        dirs.push(resolved);
    };
    while index < lines.len() {
        let raw = strip_yaml_comment(lines[index]);
        let trimmed = raw.trim();
        if trimmed.is_empty() {
            index += 1;
            continue;
        }
        let indent = raw.len() - raw.trim_start().len();
        if indent == 0 {
            section_base = None;
            index += 1;
            continue;
        }
        let Some((key, value)) = trimmed.split_once(':') else {
            index += 1;
            continue;
        };
        let key = key.trim();
        let value = value.trim();
        if matches!(value, "|" | ">" | "|-" | ">-" | "|+" | ">+") {
            index += 1;
            while index < lines.len() {
                let next_raw = strip_yaml_comment(lines[index]);
                let next = next_raw.trim();
                if next.is_empty() {
                    index += 1;
                    continue;
                }
                let next_indent = next_raw.len() - next_raw.trim_start().len();
                if next_indent <= indent {
                    break;
                }
                let item = next.trim_start_matches("- ").trim();
                resolve(item, &section_base, &mut dirs);
                index += 1;
            }
            continue;
        }
        if key == "base_path" {
            let value = value.trim_matches('"').trim_matches('\'').trim();
            let candidate = PathBuf::from(value);
            let resolved = if candidate.is_absolute() {
                candidate
            } else {
                base_dir.join(candidate)
            };
            section_base = Some(resolved);
        } else if !value.is_empty() && !matches!(key, "is_default" | "download_model_base") {
            resolve(value, &section_base, &mut dirs);
        }
        index += 1;
    }
    dirs
}

fn strip_yaml_comment(line: &str) -> &str {
    match line.find('#') {
        Some(index)
            if index == 0
                || line[..index]
                    .chars()
                    .last()
                    .is_some_and(char::is_whitespace) =>
        {
            &line[..index]
        }
        _ => line,
    }
}

/// 扫描自定义节点目录下的 Python 源码，收集可能注册的节点类名/映射键。
fn collect_node_identifiers(directory: &Path, depth: usize, identifiers: &mut HashSet<String>) {
    const MAX_DEPTH: usize = 3;
    const MAX_FILES: usize = 300;
    const MAX_FILE_BYTES: u64 = 512 * 1024;
    const MAX_TOTAL_BYTES: u64 = 2 * 1024 * 1024;
    if depth > MAX_DEPTH || identifiers.len() > 200_000 {
        return;
    }
    let Ok(entries) = std::fs::read_dir(directory) else {
        return;
    };
    let mut files = 0usize;
    let mut bytes = 0u64;
    for entry in entries.flatten() {
        if files >= MAX_FILES || bytes >= MAX_TOTAL_BYTES {
            break;
        }
        let path = entry.path();
        let name = entry.file_name().to_string_lossy().to_ascii_lowercase();
        if name.starts_with('.')
            || name == "__pycache__"
            || name == "node_modules"
            || name == "venv"
        {
            continue;
        }
        if path.is_dir() {
            collect_node_identifiers(&path, depth + 1, identifiers);
        } else if path.is_file()
            && path
                .extension()
                .and_then(|ext| ext.to_str())
                .is_some_and(|ext| {
                    matches!(
                        ext.to_ascii_lowercase().as_str(),
                        "py" | "js" | "mjs" | "cjs" | "ts"
                    )
                })
        {
            files += 1;
            let Ok(metadata) = entry.metadata() else {
                continue;
            };
            if metadata.len() > MAX_FILE_BYTES {
                continue;
            }
            bytes = bytes.saturating_add(metadata.len());
            let Ok(text) = std::fs::read_to_string(&path) else {
                continue;
            };
            for token in text.split(|c: char| !(c.is_ascii_alphanumeric() || c == '_')) {
                if token.len() >= 4 {
                    identifiers.insert(token.to_ascii_lowercase());
                }
            }
            for literal in quoted_strings(&text) {
                let normalized = literal.trim().to_ascii_lowercase();
                if normalized.chars().count() >= 2 && normalized.chars().count() <= 200 {
                    identifiers.insert(normalized);
                }
            }
        } else if path.is_file()
            && path
                .extension()
                .and_then(|ext| ext.to_str())
                .is_some_and(|ext| {
                    matches!(ext.to_ascii_lowercase().as_str(), "pyd" | "dll" | "so")
                })
        {
            if let Some(stem) = path.file_stem().and_then(|stem| stem.to_str()) {
                let normalized = alnum_lower(stem);
                if normalized.len() >= 4 {
                    identifiers.insert(normalized);
                }
            }
        }
    }
}

/// 提取源码中的字符串字面量，用于识别前端 JS 注册的中文节点类型名（如“孤海注释”）。
fn quoted_strings(text: &str) -> Vec<String> {
    let mut literals = Vec::new();
    let mut chars = text.chars().peekable();
    while let Some(ch) = chars.next() {
        if !matches!(ch, '"' | '\'' | '`') {
            continue;
        }
        let quote = ch;
        let mut literal = String::new();
        let mut escaped = false;
        for next in chars.by_ref() {
            if escaped {
                literal.push(next);
                escaped = false;
            } else if next == '\\' {
                escaped = true;
            } else if next == quote || next == '\n' {
                break;
            } else {
                literal.push(next);
            }
        }
        if !literal.is_empty() && !literal.contains('\n') && !literal.contains('\r') {
            literals.push(literal);
        }
    }
    literals
}

fn node_type_tokens(node_type: &str) -> Vec<String> {
    const GENERIC: &[&str] = &[
        "comfy", "comfyui", "node", "nodes", "custom", "pack", "simple", "utils", "tools",
    ];
    let mut tokens = Vec::new();
    let mut current = String::new();
    let mut previous_lower = false;
    for ch in node_type.chars() {
        if !ch.is_ascii_alphanumeric() {
            if !current.is_empty() {
                tokens.push(std::mem::take(&mut current));
            }
            previous_lower = false;
            continue;
        }
        if ch.is_ascii_uppercase() && previous_lower && !current.is_empty() {
            tokens.push(std::mem::take(&mut current));
        }
        current.push(ch.to_ascii_lowercase());
        previous_lower = ch.is_ascii_lowercase() || ch.is_ascii_digit();
    }
    if !current.is_empty() {
        tokens.push(current);
    }
    tokens
        .into_iter()
        .filter(|token| token.len() >= 4 && !GENERIC.contains(&token.as_str()))
        .collect()
}

impl LocalInventory {
    pub fn has_model(&self, name: &str) -> bool {
        let normalized = name.trim().replace('\\', "/").to_ascii_lowercase();
        if normalized.is_empty() {
            return false;
        }
        if self.model_paths.contains(&normalized) {
            return true;
        }
        let basename = normalized.rsplit('/').next().unwrap_or(&normalized);
        self.model_files.contains(basename)
    }

    pub fn has_node(&self, node_type: &str) -> bool {
        let lower = node_type.trim().to_ascii_lowercase();
        if lower.is_empty() {
            return false;
        }
        if self.node_identifiers.contains(&lower) {
            return true;
        }
        let wanted = alnum_lower(node_type);
        if wanted.len() < 4 {
            return false;
        }
        if self.node_identifiers.contains(&wanted) {
            return true;
        }
        if self.installed_nodes.iter().any(|directory| {
            let directory = alnum_lower(directory);
            directory.len() >= 4 && (directory.contains(&wanted) || wanted.contains(&directory))
        }) {
            return true;
        }
        if self.node_identifiers.is_empty() {
            let tokens = node_type_tokens(node_type);
            return self.installed_nodes.iter().any(|directory| {
                let directory = alnum_lower(directory);
                tokens
                    .iter()
                    .any(|token| directory.contains(token.as_str()))
            });
        }
        false
    }

    pub fn model_status(&self, name: &str) -> LocalStatus {
        if !self.configured || !self.models_scanned {
            LocalStatus::Unchecked
        } else if self.has_model(name) {
            LocalStatus::Found
        } else {
            LocalStatus::Missing
        }
    }

    pub fn node_status(&self, node_type: &str) -> LocalStatus {
        if self.comfy_dir.is_none() {
            LocalStatus::Unchecked
        } else if self.has_node(node_type) {
            LocalStatus::Found
        } else {
            LocalStatus::Missing
        }
    }
}

fn alnum_lower(value: &str) -> String {
    value
        .chars()
        .filter(|c| c.is_ascii_alphanumeric())
        .map(|c| c.to_ascii_lowercase())
        .collect()
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum WorkflowAction {
    SearchModel,
    SearchNode,
    DownloadModel,
}

#[derive(Default)]
pub struct WorkflowUi {
    pub input: String,
    report: Option<Result<WorkflowReport, String>>,
    source_name: Option<String>,
    inventory: Option<LocalInventory>,
    inventory_root: String,
    inventory_dirty: bool,
    inventory_pending: Option<mpsc::Receiver<LocalInventory>>,
    pending_root: String,
    message: Option<String>,
}

impl WorkflowUi {
    pub fn notify(&mut self, message: impl Into<String>) {
        self.message = Some(message.into());
    }

    pub fn load_text(&mut self, text: String, source: Option<String>) {
        if text.len() > 4 * 1024 * 1024 {
            self.report = Some(Err("工作流文件过大（超过 4 MB）".into()));
            self.source_name = source;
            return;
        }
        self.input = text;
        self.source_name = source;
        self.parse();
    }

    pub fn load_file(&mut self, path: &Path) -> bool {
        if !path
            .extension()
            .is_some_and(|extension| extension.eq_ignore_ascii_case("json"))
        {
            self.message = Some("仅支持 .json 工作流文件".into());
            return false;
        }
        match std::fs::read_to_string(path) {
            Ok(text) => {
                let name = path
                    .file_name()
                    .map(|name| name.to_string_lossy().into_owned());
                self.load_text(text, name);
                true
            }
            Err(error) => {
                self.message = Some(format!("读取工作流文件失败：{error}"));
                false
            }
        }
    }

    pub fn parse(&mut self) {
        self.message = None;
        self.report = Some(parse_workflow(&self.input));
    }

    pub fn clear(&mut self) {
        self.input.clear();
        self.report = None;
        self.source_name = None;
        self.message = None;
    }

    #[cfg(test)]
    pub fn report(&self) -> Option<&Result<WorkflowReport, String>> {
        self.report.as_ref()
    }

    fn inventory_key(comfy_root: &str, extra_model_paths: &str) -> String {
        format!(
            "{}\n{}",
            comfy_root.trim(),
            crate::settings::normalize_extra_model_paths(extra_model_paths)
        )
    }

    fn poll_inventory(&mut self, ctx: &egui::Context) {
        let Some(receiver) = self.inventory_pending.take() else {
            return;
        };
        match receiver.try_recv() {
            Ok(inventory) => self.inventory = Some(inventory),
            Err(mpsc::TryRecvError::Empty) => {
                self.inventory_pending = Some(receiver);
                ctx.request_repaint_after(std::time::Duration::from_millis(50));
            }
            Err(mpsc::TryRecvError::Disconnected) => {}
        }
    }

    fn ensure_inventory(&mut self, ctx: &egui::Context, comfy_root: &str, extra_model_paths: &str) {
        let key = Self::inventory_key(comfy_root, extra_model_paths);
        if self.inventory_root != key {
            self.inventory = None;
            self.inventory_root = key.clone();
            self.inventory_dirty = false;
        }
        if self.inventory_pending.is_some() {
            if self.pending_root == key && !self.inventory_dirty {
                ctx.request_repaint_after(std::time::Duration::from_millis(50));
                return;
            }
        } else if self.inventory.is_some() && !self.inventory_dirty {
            return;
        }
        let root = comfy_root.trim().to_owned();
        let extra = extra_model_paths.trim().to_owned();
        let (sender, receiver) = mpsc::channel();
        std::thread::spawn(move || {
            let _ = sender.send(scan_local(&root, &extra));
        });
        self.inventory_pending = Some(receiver);
        self.pending_root = key;
        self.inventory_dirty = false;
        ctx.request_repaint_after(std::time::Duration::from_millis(50));
    }

    pub fn show(
        &mut self,
        ui: &mut egui::Ui,
        comfy_root: &str,
        extra_model_paths: &str,
        dark: bool,
    ) -> Option<(WorkflowAction, String)> {
        self.poll_inventory(ui.ctx());
        self.ensure_inventory(ui.ctx(), comfy_root, extra_model_paths);
        egui::ScrollArea::vertical()
            .id_salt("workflow_page_scroll")
            .auto_shrink([false, false])
            .max_height(ui.available_height())
            .show(ui, |ui| {
                let action = self.show_content(ui, dark);
                ui.add_space(16.0);
                action
            })
            .inner
    }

    fn show_content(&mut self, ui: &mut egui::Ui, dark: bool) -> Option<(WorkflowAction, String)> {
        let mut action = None;
        egui::Frame::new()
            .fill(theme::surface(dark))
            .stroke(egui::Stroke::new(1.0_f32, theme::border(dark)))
            .corner_radius(12.0)
            .inner_margin(egui::Margin::symmetric(14, 12))
            .show(ui, |ui| {
                ui.set_width(ui.available_width());
                ui.horizontal(|ui| {
                    ui.label(
                        egui::RichText::new("工作流依赖解析")
                            .size(14.0)
                            .strong()
                            .color(theme::text(dark)),
                    );
                    if let Some(name) = &self.source_name {
                        ui.label(
                            egui::RichText::new(name)
                                .size(11.5)
                                .color(theme::text3(dark)),
                        );
                    }
                    ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                        if ui.button("清空").clicked() {
                            self.clear();
                        }
                        if ui
                            .add(
                                egui::Button::new(
                                    egui::RichText::new("解析工作流")
                                        .strong()
                                        .color(egui::Color32::WHITE),
                                )
                                .fill(theme::accent_for(dark)),
                            )
                            .clicked()
                        {
                            if self.input.trim().is_empty() {
                                self.message = Some("请先粘贴工作流 JSON 或拖入 .json 文件".into());
                            } else {
                                self.parse();
                            }
                        }
                    });
                });
                ui.add_space(4.0);
                ui.label(
                    egui::RichText::new(
                        "粘贴 ComfyUI workflow JSON，或把 .json 文件拖进窗口；自动识别模型、VAE、LoRA 与自定义节点依赖。",
                    )
                    .size(11.5)
                    .color(theme::text3(dark)),
                );
                ui.add_space(8.0);
                egui::ScrollArea::vertical()
                    .id_salt("workflow_json_input")
                    .max_height(150.0)
                    .show(ui, |ui| {
                        ui.add(
                            egui::TextEdit::multiline(&mut self.input)
                                .id_salt("workflow_json_text")
                                .desired_rows(6)
                                .desired_width(f32::INFINITY)
                                .hint_text("{\"nodes\": [...]} 或 {\"3\": {\"class_type\": ...}}")
                                .text_color(theme::text(dark)),
                        );
                    });
                ui.add_space(6.0);
                if self.inventory_pending.is_some() {
                    ui.label(
                        egui::RichText::new("正在后台扫描本地 ComfyUI 与共享模型目录…")
                            .size(11.5)
                            .color(theme::text3(dark)),
                    );
                    ui.add_space(4.0);
                }
                if let Some(inventory) = &self.inventory {
                    let (text, color) = if !inventory.configured {
                        (
                            "未配置 ComfyUI 目录或额外模型目录：仅列出依赖，不检查本地是否已有文件。"
                                .to_owned(),
                            theme::text3(dark),
                        )
                    } else if let Some(warning) = inventory.warnings.first() {
                        (warning.clone(), theme::warning(dark))
                    } else if inventory.comfy_dir.is_none() {
                        (
                            format!(
                                "已检查 {} 个额外模型目录（未配置有效 ComfyUI 目录，未检查自定义节点）",
                                inventory.model_dirs.len()
                            ),
                            theme::success(dark),
                        )
                    } else {
                        (
                            format!(
                                "已检查本地 ComfyUI：{}（{} 个模型目录）",
                                inventory
                                    .comfy_dir
                                    .as_ref()
                                    .map(|path| path.display().to_string())
                                    .unwrap_or_default(),
                                inventory.model_dirs.len()
                            ),
                            theme::success(dark),
                        )
                    };
                    ui.horizontal(|ui| {
                        ui.label(egui::RichText::new(text).size(11.5).color(color));
                        if inventory.configured && ui.small_button("重新检查").clicked() {
                            self.inventory_dirty = true;
                        }
                    });
                }
                if let Some(message) = &self.message {
                    ui.add_space(4.0);
                    ui.label(
                        egui::RichText::new(message)
                            .size(11.5)
                            .color(theme::warning(dark)),
                    );
                }
            });
        ui.add_space(12.0);
        let Some(result) = self.report.clone() else {
            ui.label(
                egui::RichText::new("还没有解析结果：粘贴工作流 JSON 后点击“解析工作流”。")
                    .size(12.5)
                    .color(theme::text3(dark)),
            );
            return action;
        };
        match result {
            Err(error) => {
                egui::Frame::new()
                    .fill(theme::danger_soft(dark))
                    .corner_radius(10.0)
                    .inner_margin(egui::Margin::symmetric(14, 12))
                    .show(ui, |ui| {
                        ui.set_width(ui.available_width());
                        ui.label(
                            egui::RichText::new(format!("解析失败：{error}"))
                                .size(12.5)
                                .color(theme::danger(dark)),
                        );
                    });
            }
            Ok(report) => {
                let inventory = self.inventory.clone().unwrap_or_default();
                action = workflow_report_ui(ui, &report, &inventory, dark);
            }
        }
        action
    }
}

fn workflow_report_ui(
    ui: &mut egui::Ui,
    report: &WorkflowReport,
    inventory: &LocalInventory,
    dark: bool,
) -> Option<(WorkflowAction, String)> {
    let mut action = None;
    let missing_models = report
        .models
        .iter()
        .filter(|model| inventory.model_status(&model.name) == LocalStatus::Missing)
        .count();
    let missing_nodes = report
        .custom_nodes
        .iter()
        .filter(|node| inventory.node_status(&node.node_type) == LocalStatus::Missing)
        .count();
    ui.horizontal(|ui| {
        summary_chip(
            ui,
            report.format.label(),
            theme::accent_soft(dark),
            theme::accent_for(dark),
        );
        summary_chip(
            ui,
            &format!("模型依赖 {}", report.models.len()),
            theme::surface2(dark),
            theme::text2(dark),
        );
        summary_chip(
            ui,
            &format!("自定义节点 {}", report.custom_nodes.len()),
            theme::surface2(dark),
            theme::text2(dark),
        );
        if inventory.configured && inventory.comfy_dir.is_some() {
            summary_chip(
                ui,
                &format!(
                    "本地缺失 {} 个模型 / {} 个节点",
                    missing_models, missing_nodes
                ),
                if missing_models + missing_nodes > 0 {
                    theme::warning_soft(dark)
                } else {
                    theme::success_soft(dark)
                },
                if missing_models + missing_nodes > 0 {
                    theme::warning(dark)
                } else {
                    theme::success(dark)
                },
            );
        }
    });
    for warning in &report.warnings {
        ui.add_space(4.0);
        ui.label(
            egui::RichText::new(warning)
                .size(11.5)
                .color(theme::warning(dark)),
        );
    }
    ui.add_space(10.0);
    if report.models.is_empty() && report.custom_nodes.is_empty() {
        ui.label(
            egui::RichText::new("未发现模型文件或自定义节点依赖，工作流只使用内置节点。")
                .size(12.5)
                .color(theme::text3(dark)),
        );
        return action;
    }
    let available = ui.available_width();
    if !report.models.is_empty() {
        section_title(ui, "模型依赖", dark);
        for model in &report.models {
            let status = inventory.model_status(&model.name);
            egui::Frame::new()
                .fill(theme::surface2(dark))
                .stroke(egui::Stroke::new(1.0_f32, theme::border(dark)))
                .corner_radius(8.0)
                .inner_margin(egui::Margin::symmetric(10, 8))
                .show(ui, |ui| {
                    ui.set_width((available - 2.0).max(200.0));
                    ui.horizontal(|ui| {
                        kind_chip(ui, model.kind, dark);
                        ui.vertical(|ui| {
                            ui.add(
                                egui::Label::new(
                                    egui::RichText::new(&model.name)
                                        .size(12.5)
                                        .strong()
                                        .color(theme::text(dark)),
                                )
                                .truncate(),
                            );
                            ui.label(
                                egui::RichText::new(format!("节点 {}", model.node_type))
                                    .size(11.0)
                                    .color(theme::text3(dark)),
                            );
                        });
                        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                            if ui.button("搜索模型").clicked() {
                                action = Some((WorkflowAction::SearchModel, model.name.clone()));
                            }
                            if status != LocalStatus::Found {
                                if let Some(url) = &model.url {
                                    if ui.button("直接下载").clicked() {
                                        action = Some((WorkflowAction::DownloadModel, url.clone()));
                                    }
                                }
                            }
                            status_label(ui, status, dark);
                        });
                    });
                });
            ui.add_space(6.0);
        }
    }
    if !report.custom_nodes.is_empty() {
        ui.add_space(4.0);
        section_title(ui, "自定义节点", dark);
        for node in &report.custom_nodes {
            let status = inventory.node_status(&node.node_type);
            let query = node.repo.clone().unwrap_or_else(|| node.node_type.clone());
            egui::Frame::new()
                .fill(theme::surface2(dark))
                .stroke(egui::Stroke::new(1.0_f32, theme::border(dark)))
                .corner_radius(8.0)
                .inner_margin(egui::Margin::symmetric(10, 8))
                .show(ui, |ui| {
                    ui.set_width((available - 2.0).max(200.0));
                    ui.horizontal(|ui| {
                        node_chip(ui, dark);
                        ui.vertical(|ui| {
                            ui.add(
                                egui::Label::new(
                                    egui::RichText::new(&node.node_type)
                                        .size(12.5)
                                        .strong()
                                        .color(theme::text(dark)),
                                )
                                .truncate(),
                            );
                            ui.label(
                                egui::RichText::new(match &node.repo {
                                    Some(repo) => {
                                        format!("仓库提示 {repo} · 未内置则需安装自定义节点")
                                    }
                                    None => {
                                        "未标注仓库 · 若未安装需搜索并安装自定义节点".to_owned()
                                    }
                                })
                                .size(11.0)
                                .color(theme::text3(dark)),
                            );
                        });
                        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                            if ui.button("搜索插件").clicked() {
                                action = Some((WorkflowAction::SearchNode, query.clone()));
                            }
                            status_label(ui, status, dark);
                        });
                    });
                });
            ui.add_space(6.0);
        }
    }
    action
}

fn section_title(ui: &mut egui::Ui, title: &str, dark: bool) {
    ui.label(
        egui::RichText::new(title)
            .size(12.5)
            .strong()
            .color(theme::text2(dark)),
    );
    ui.add_space(6.0);
}

fn summary_chip(ui: &mut egui::Ui, text: &str, fill: egui::Color32, color: egui::Color32) {
    egui::Frame::new()
        .fill(fill)
        .corner_radius(999.0)
        .inner_margin(egui::Margin::symmetric(9, 3))
        .show(ui, |ui| {
            ui.label(egui::RichText::new(text).size(11.0).color(color));
        });
}

fn kind_chip(ui: &mut egui::Ui, kind: DependencyKind, dark: bool) {
    let (text, fill, color) = match kind {
        DependencyKind::Model => ("MDL", theme::surface3(dark), theme::text2(dark)),
        _ => (
            kind.label(),
            theme::accent_soft(dark),
            theme::accent_for(dark),
        ),
    };
    let short = match kind {
        DependencyKind::Checkpoint => "CKPT",
        DependencyKind::Lora => "LoRA",
        DependencyKind::Vae => "VAE",
        DependencyKind::Clip => "CLIP",
        DependencyKind::Unet => "UNET",
        DependencyKind::ControlNet => "CNET",
        DependencyKind::Upscale => "UPSC",
        DependencyKind::Model => text,
    };
    egui::Frame::new()
        .fill(fill)
        .corner_radius(5.0)
        .inner_margin(egui::Margin::symmetric(6, 2))
        .show(ui, |ui| {
            ui.set_min_width(34.0);
            ui.label(egui::RichText::new(short).size(10.5).strong().color(color));
        });
}

fn node_chip(ui: &mut egui::Ui, dark: bool) {
    egui::Frame::new()
        .fill(theme::surface3(dark))
        .corner_radius(5.0)
        .inner_margin(egui::Margin::symmetric(6, 2))
        .show(ui, |ui| {
            ui.set_min_width(34.0);
            ui.label(
                egui::RichText::new("NODE")
                    .size(10.5)
                    .strong()
                    .color(theme::text2(dark)),
            );
        });
}

fn status_label(ui: &mut egui::Ui, status: LocalStatus, dark: bool) {
    let color = match status {
        LocalStatus::Found => theme::success(dark),
        LocalStatus::Missing => theme::danger(dark),
        LocalStatus::Unchecked => theme::text3(dark),
    };
    ui.label(egui::RichText::new(status.label()).size(11.0).color(color));
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_ui_workflow_models_and_custom_nodes() {
        let json = r#"{
            "nodes": [
                {"id": 1, "type": "CheckpointLoaderSimple", "widgets_values": ["sd_xl_base_1.0.safetensors"]},
                {"id": 2, "type": "LoraLoader", "widgets_values": ["detail.safetensors", 0.8, 1.0]},
                {"id": 3, "type": "VAELoader", "widgets_values": ["sdxl_vae.safetensors"]},
                {"id": 4, "type": "ControlNetLoader", "widgets_values": ["control_canny.pth"]},
                {"id": 5, "type": "UpscaleModelLoader", "widgets_values": ["4x-UltraSharp.pth"]},
                {"id": 6, "type": "DualCLIPLoader", "widgets_values": ["clip_l.safetensors", "t5xxl.safetensors"]},
                {"id": 7, "type": "UNETLoader", "widgets_values": ["flux1-dev.safetensors"]},
                {"id": 8, "type": "ImpactWildcardProcessor", "properties": {"aux_id": "https://github.com/ltdrdata/ComfyUI-Impact-Pack.git"}, "widgets_values": ["prompt"]},
                {"id": 9, "type": "Note", "widgets_values": ["not a node"]},
                {"id": 10, "type": "Reroute"},
                {"id": 11, "type": "KSampler", "widgets_values": [123, "randomize", 20, 8.0, "euler", "normal", 1.0]}
            ]
        }"#;
        let report = parse_workflow(json).unwrap();
        assert_eq!(report.format, WorkflowFormat::Ui);
        let kinds: Vec<_> = report
            .models
            .iter()
            .map(|m| (m.kind, m.name.as_str()))
            .collect();
        assert_eq!(
            kinds,
            vec![
                (DependencyKind::Checkpoint, "sd_xl_base_1.0.safetensors"),
                (DependencyKind::Lora, "detail.safetensors"),
                (DependencyKind::Vae, "sdxl_vae.safetensors"),
                (DependencyKind::ControlNet, "control_canny.pth"),
                (DependencyKind::Upscale, "4x-UltraSharp.pth"),
                (DependencyKind::Clip, "clip_l.safetensors"),
                (DependencyKind::Clip, "t5xxl.safetensors"),
                (DependencyKind::Unet, "flux1-dev.safetensors"),
            ]
        );
        assert_eq!(report.custom_nodes.len(), 1);
        assert_eq!(report.custom_nodes[0].node_type, "ImpactWildcardProcessor");
        assert_eq!(
            report.custom_nodes[0].repo.as_deref(),
            Some("ltdrdata/ComfyUI-Impact-Pack")
        );
    }

    #[test]
    fn keeps_frontend_js_nodes_as_custom_dependencies_and_collects_model_urls() {
        let json = r##"{
            "nodes": [
                {"id": 1, "type": "UNETLoader", "properties": {"cnr_id": "comfy-core", "models": [{"name": "model.safetensors", "url": "https://huggingface.co/Comfy-Org/Krea-2/resolve/main/diffusion_models/model.safetensors"}]}, "widgets_values": ["model.safetensors"]},
                {"id": 2, "type": "ResolutionSelector", "properties": {"cnr_id": "comfy-core"}, "widgets_values": ["3:4", 2, 8]},
                {"id": 3, "type": "孤海注释", "properties": {"text": "hello", "backgroundColor": "#1B4669", "fontSize": 200, "borderRadius": 300}, "widgets_values": null},
                {"id": 4, "type": "Note", "widgets_values": ["builtin note"]}
            ]
        }"##;
        let report = parse_workflow(json).unwrap();
        let nodes: Vec<_> = report
            .custom_nodes
            .iter()
            .map(|node| node.node_type.as_str())
            .collect();
        assert_eq!(nodes, vec!["孤海注释"]);
        assert_eq!(report.models.len(), 1);
        assert_eq!(
            report.models[0].url.as_deref(),
            Some("https://huggingface.co/Comfy-Org/Krea-2/resolve/main/diffusion_models/model.safetensors")
        );
    }

    #[test]
    fn parses_api_workflow_and_dedupes_model_references() {
        let json = r#"{
            "3": {"class_type": "KSampler", "inputs": {"model": ["4", 0], "seed": 42}},
            "4": {"class_type": "CheckpointLoaderSimple", "inputs": {"ckpt_name": "model.safetensors"}},
            "5": {"class_type": "LoraLoader", "inputs": {"lora_name": "model.safetensors", "model": ["4", 0]}},
            "6": {"class_type": "LoraLoader", "inputs": {"lora_name": "style.safetensors"}},
            "7": {"class_type": "SomeCustomNode", "inputs": {"value": "https://example.com/a.bin"}}
        }"#;
        let report = parse_workflow(json).unwrap();
        assert_eq!(report.format, WorkflowFormat::Api);
        assert_eq!(report.models.len(), 3);
        assert_eq!(report.models[0].name, "model.safetensors");
        assert_eq!(report.models[0].kind, DependencyKind::Checkpoint);
        assert_eq!(report.models[1].kind, DependencyKind::Lora);
        assert_eq!(report.models[2].kind, DependencyKind::Lora);
        assert_eq!(report.custom_nodes.len(), 1);
        assert_eq!(report.custom_nodes[0].node_type, "SomeCustomNode");
    }

    #[test]
    fn rejects_empty_or_invalid_workflow() {
        assert!(parse_workflow("").is_err());
        assert!(parse_workflow("{}").is_err());
        assert!(parse_workflow("{bad json").is_err());
        assert!(parse_workflow("[]").is_err());
        assert!(parse_workflow(r#"{"foo":"bar"}"#).is_err());
    }

    #[test]
    fn ignores_embedded_workflow_metadata_models_in_nested_arrays() {
        let json = r#"{"nodes":[
            {"type":"SomeLoader","widgets_values":[["nested.safetensors"],{"lora_name":"inner.gguf"},"readme" ]}
        ]}"#;
        let report = parse_workflow(json).unwrap();
        assert_eq!(report.models.len(), 2);
        assert_eq!(report.models[0].name, "nested.safetensors");
        assert_eq!(report.models[1].kind, DependencyKind::Lora);
        assert_eq!(report.custom_nodes.len(), 1);
    }

    fn temp_root(tag: &str) -> PathBuf {
        let root =
            std::env::temp_dir().join(format!("aicraft-workflow-{tag}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&root);
        std::fs::create_dir_all(root.join("ComfyUI/models/checkpoints/sub")).unwrap();
        std::fs::create_dir_all(root.join("ComfyUI/models/loras")).unwrap();
        std::fs::create_dir_all(root.join("ComfyUI/custom_nodes/ComfyUI-Impact-Pack")).unwrap();
        std::fs::write(root.join("ComfyUI/main.py"), "").unwrap();
        std::fs::write(
            root.join("ComfyUI/models/checkpoints/sub/model.safetensors"),
            b"x",
        )
        .unwrap();
        std::fs::write(root.join("ComfyUI/models/loras/style.safetensors"), b"x").unwrap();
        root
    }

    #[test]
    fn local_inventory_marks_found_and_missing_dependencies() {
        let root = temp_root("inventory");
        let comfy_root = root.join("ComfyUI/").display().to_string();
        let inventory = scan_local(&comfy_root, "");
        assert!(inventory.configured && inventory.comfy_dir.is_some());
        assert!(inventory.has_model("sub/model.safetensors"));
        assert!(inventory.has_model("model.safetensors"));
        assert!(inventory.has_model("STYLE.safetensors"));
        assert!(!inventory.has_model("missing.safetensors"));
        assert_eq!(
            inventory.model_status("model.safetensors"),
            LocalStatus::Found
        );
        assert_eq!(
            inventory.model_status("missing.safetensors"),
            LocalStatus::Missing
        );
        assert_eq!(
            inventory.node_status("ImpactWildcardProcessor"),
            LocalStatus::Found
        );
        assert_eq!(
            inventory.node_status("UnknownCustomNode"),
            LocalStatus::Missing
        );
        std::fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn local_inventory_matches_custom_nodes_from_python_sources() {
        let root = temp_root("py-scan");
        let pack = root.join("ComfyUI/custom_nodes/Arbitrary-Tools");
        std::fs::create_dir_all(&pack).unwrap();
        std::fs::write(
            pack.join("nodes.py"),
            "NODE_CLASS_MAPPINGS = {\"FancyUpscaleNode\": FancyUpscaleNode}\n",
        )
        .unwrap();
        let inventory = scan_local(&root.join("ComfyUI").display().to_string(), "");
        assert_eq!(
            inventory.node_status("FancyUpscaleNode"),
            LocalStatus::Found
        );
        assert_eq!(
            inventory.node_status("TotallyUnknownNode"),
            LocalStatus::Missing
        );
        std::fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn local_inventory_matches_frontend_js_nodes_by_quoted_type_name() {
        let root = temp_root("js-scan");
        let pack = root.join("ComfyUI/custom_nodes/Goohaitools-comfyui");
        std::fs::create_dir_all(pack.join("web/js")).unwrap();
        std::fs::write(
            pack.join("web/js/GoohaiNote.js"),
            "class TextEditorNode {}\nTextEditorNode.type = \"孤海注释\";\n",
        )
        .unwrap();
        let inventory = scan_local(&root.join("ComfyUI").display().to_string(), "");
        assert_eq!(inventory.node_status("孤海注释"), LocalStatus::Found);
        assert_eq!(
            inventory.node_status("TotallyUnknownNode"),
            LocalStatus::Missing
        );
        std::fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn local_inventory_matches_compiled_pyd_node_files() {
        let root = temp_root("pyd-scan");
        let pack = root.join("ComfyUI/custom_nodes/TE_MAN");
        std::fs::create_dir_all(&pack).unwrap();
        std::fs::write(pack.join("TE_Text_Display.pyd"), b"binary").unwrap();
        std::fs::write(pack.join("logger.py"), "def log():\n    pass\n").unwrap();
        let inventory = scan_local(&root.join("ComfyUI").display().to_string(), "");
        assert_eq!(inventory.node_status("TE_text_display"), LocalStatus::Found);
        assert_eq!(
            inventory.node_status("TotallyUnknownNode"),
            LocalStatus::Missing
        );
        std::fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn unconfigured_local_inventory_reports_unchecked() {
        let inventory = scan_local("", "");
        assert!(!inventory.configured);
        assert_eq!(
            inventory.model_status("model.safetensors"),
            LocalStatus::Unchecked
        );
        assert_eq!(
            inventory.node_status("SomeCustomNode"),
            LocalStatus::Unchecked
        );
        let invalid = scan_local(
            &std::env::temp_dir()
                .join("aicraft-missing-comfy-dir")
                .display()
                .to_string(),
            "",
        );
        assert!(invalid.configured);
        assert_eq!(
            invalid.model_status("model.safetensors"),
            LocalStatus::Unchecked
        );
        assert!(!invalid.warnings.is_empty());
    }

    #[test]
    fn extra_model_paths_detect_shared_models_outside_comfyui() {
        let root = temp_root("extra-paths");
        let shared = root.join("SharedModels");
        std::fs::create_dir_all(shared.join("checkpoints")).unwrap();
        std::fs::write(shared.join("checkpoints/shared_model.safetensors"), b"x").unwrap();
        let comfy_root = root.join("ComfyUI").display().to_string();
        let inventory = scan_local(&comfy_root, &shared.display().to_string());
        assert!(inventory.configured);
        assert_eq!(inventory.model_dirs.len(), 2);
        assert_eq!(
            inventory.model_status("shared_model.safetensors"),
            LocalStatus::Found
        );
        assert_eq!(
            inventory.model_status("checkpoints/shared_model.safetensors"),
            LocalStatus::Found
        );
        assert_eq!(
            inventory.model_status("missing.safetensors"),
            LocalStatus::Missing
        );
        assert_eq!(
            inventory.node_status("UnknownCustomNode"),
            LocalStatus::Missing
        );

        let extra_only = scan_local("", &shared.display().to_string());
        assert!(extra_only.configured);
        assert!(extra_only.comfy_dir.is_none());
        assert_eq!(
            extra_only.model_status("shared_model.safetensors"),
            LocalStatus::Found
        );
        assert_eq!(
            extra_only.node_status("UnknownCustomNode"),
            LocalStatus::Unchecked
        );
        std::fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn extra_model_paths_yaml_is_parsed_for_shared_directories() {
        let root = temp_root("yaml");
        let shared = root.join("SharedAIModels");
        std::fs::create_dir_all(shared.join("loras")).unwrap();
        std::fs::write(shared.join("loras/yaml_lora.safetensors"), b"x").unwrap();
        let comfy_root = root.join("ComfyUI");
        std::fs::write(
            comfy_root.join("extra_model_paths.yaml"),
            format!(
                "shared:\n    base_path: {}\n    is_default: true\n    loras: loras/\n    # checkpoints: commented/\n    vae: |\n        vae/\n        more_vae/\n",
                shared.display()
            ),
        )
        .unwrap();
        let inventory = scan_local(&comfy_root.display().to_string(), "");
        assert_eq!(
            inventory.model_status("yaml_lora.safetensors"),
            LocalStatus::Found
        );
        assert!(inventory
            .model_dirs
            .iter()
            .any(|dir| dir.ends_with("loras")));
        std::fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn yaml_parser_handles_comments_quotes_and_block_lists() {
        let base = std::env::temp_dir();
        let dirs = parse_extra_model_paths_yaml(
            "a1111:\n  base_path: shared\n  checkpoints: ckpt\n  # loras: ignored\n  vae: |\n    vae1\n    vae2\n  custom: \"C:/custom\" # inline comment\n",
            &base,
        );
        assert_eq!(
            dirs,
            vec![
                base.join("shared").join("ckpt"),
                base.join("shared").join("vae1"),
                base.join("shared").join("vae2"),
                PathBuf::from("C:/custom"),
            ]
        );
    }

    fn find_text_y(output: &egui::FullOutput, text: &str) -> Option<f32> {
        fn visit(shape: &egui::epaint::Shape, text: &str) -> Option<f32> {
            match shape {
                egui::epaint::Shape::Text(shape) => {
                    (shape.galley.text() == text).then_some(shape.pos.y)
                }
                egui::epaint::Shape::Vec(shapes) => {
                    shapes.iter().find_map(|shape| visit(shape, text))
                }
                _ => None,
            }
        }
        output
            .shapes
            .iter()
            .find_map(|clipped| visit(&clipped.shape, text))
    }

    #[test]
    fn workflow_model_list_scrolls_to_later_dependencies() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut workflow = WorkflowUi::default();
        let nodes: Vec<String> = (0..20)
            .map(|i| {
                format!(
                    r#"{{"type":"LoraLoader","widgets_values":["model-{i:02}.safetensors", 1.0, 1.0]}}"#
                )
            })
            .collect();
        workflow.load_text(
            format!(r#"{{"nodes":[{}]}}"#, nodes.join(",")),
            Some("long.json".into()),
        );
        workflow.inventory = Some(LocalInventory::default());
        workflow.inventory_root = WorkflowUi::inventory_key("", "");
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(900.0, 520.0));
        let run = |workflow: &mut WorkflowUi, events: Vec<egui::Event>| {
            ctx.run(
                egui::RawInput {
                    screen_rect: Some(screen),
                    events,
                    ..Default::default()
                },
                |ctx| {
                    egui::CentralPanel::default().show(ctx, |ui| {
                        let _ = workflow.show(ui, "", "", false);
                    });
                },
            )
        };
        let mut output = run(&mut workflow, vec![]);
        assert!(find_text_y(&output, "model-00.safetensors").is_some());
        assert!(find_text_y(&output, "model-19.safetensors").is_none());
        let pointer = egui::pos2(450.0, 300.0);
        for _ in 0..12 {
            output = run(
                &mut workflow,
                vec![
                    egui::Event::PointerMoved(pointer),
                    egui::Event::MouseWheel {
                        unit: egui::MouseWheelUnit::Point,
                        delta: egui::vec2(0.0, -400.0),
                        modifiers: egui::Modifiers::default(),
                    },
                ],
            );
        }
        assert!(
            find_text_y(&output, "model-19.safetensors").is_some(),
            "scrolling should reveal later model dependencies"
        );
    }

    #[test]
    fn workflow_inventory_scan_runs_in_background() {
        let root = temp_root("async-scan");
        let comfy_root = root.join("ComfyUI").display().to_string();
        let ctx = egui::Context::default();
        let mut ui = WorkflowUi::default();
        ui.load_text(
            r#"{"nodes":[{"type":"CheckpointLoaderSimple","widgets_values":["model.safetensors"]}]}"#
                .into(),
            Some("wf.json".into()),
        );
        let started = std::time::Instant::now();
        ui.ensure_inventory(&ctx, &comfy_root, "");
        assert!(started.elapsed() < std::time::Duration::from_millis(200));
        assert!(ui.inventory_pending.is_some() || ui.inventory.is_some());
        let deadline = std::time::Instant::now() + std::time::Duration::from_secs(5);
        while ui.inventory.is_none() && std::time::Instant::now() < deadline {
            ui.poll_inventory(&ctx);
            std::thread::sleep(std::time::Duration::from_millis(10));
        }
        let inventory = ui.inventory.as_ref().expect("inventory scanned");
        assert_eq!(
            inventory.model_status("model.safetensors"),
            LocalStatus::Found
        );
        std::fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn load_file_rejects_non_json_and_parses_json() {
        let root = temp_root("load");
        let mut ui = WorkflowUi::default();
        let text_path = root.join("notes.txt");
        std::fs::write(&text_path, "hello").unwrap();
        assert!(!ui.load_file(&text_path));
        let workflow = root.join("workflow.json");
        std::fs::write(
            &workflow,
            r#"{"nodes":[{"type":"VAELoader","widgets_values":["vae.safetensors"]}]}"#,
        )
        .unwrap();
        assert!(ui.load_file(&workflow));
        let report = ui.report().unwrap().as_ref().unwrap();
        assert_eq!(report.models.len(), 1);
        assert_eq!(report.models[0].name, "vae.safetensors");
        std::fs::remove_dir_all(root).unwrap();
    }
}
