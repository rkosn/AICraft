use std::path::{Path, PathBuf};
use std::time::SystemTime;

pub struct Plugin {
    pub name: String,
    pub path: PathBuf,
    pub modified: Option<SystemTime>,
    pub git: bool,
    pub requirements: Vec<PathBuf>,
}

pub fn comfy_directory(root: &Path) -> Option<PathBuf> {
    if root.join("main.py").is_file() {
        Some(root.to_owned())
    } else if root.join("ComfyUI").join("main.py").is_file() {
        Some(root.join("ComfyUI"))
    } else {
        None
    }
}

pub fn installed(root: &Path) -> Result<Vec<Plugin>, String> {
    let comfy = comfy_directory(root).ok_or("未找到 ComfyUI 的 main.py")?;
    let nodes = comfy.join("custom_nodes");
    if !nodes.exists() {
        return Ok(Vec::new());
    }
    let mut plugins = Vec::new();
    for entry in std::fs::read_dir(nodes).map_err(|e| e.to_string())? {
        let entry = entry.map_err(|e| e.to_string())?;
        let path = entry.path();
        if !path.is_dir() {
            continue;
        }
        let mut requirements: Vec<_> = std::fs::read_dir(&path)
            .map_err(|e| e.to_string())?
            .filter_map(Result::ok)
            .map(|e| e.path())
            .filter(|p| {
                p.is_file()
                    && p.file_name().and_then(|n| n.to_str()).is_some_and(|n| {
                        let n = n.to_ascii_lowercase();
                        n.starts_with("requirements") && n.ends_with(".txt")
                    })
            })
            .collect();
        requirements.sort();
        plugins.push(Plugin {
            name: entry.file_name().to_string_lossy().into_owned(),
            modified: entry.metadata().ok().and_then(|m| m.modified().ok()),
            git: path.join(".git").exists(),
            path,
            requirements,
        });
    }
    plugins.sort_by_key(|p| p.name.to_lowercase());
    Ok(plugins)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn scans_nested_comfy_directory() {
        let root = std::env::temp_dir().join(format!("aicraft-comfy-test-{}", std::process::id()));
        let comfy = root.join("ComfyUI");
        let node = comfy.join("custom_nodes").join("example");
        std::fs::create_dir_all(node.join(".git")).unwrap();
        std::fs::write(comfy.join("main.py"), "").unwrap();
        std::fs::write(node.join("requirements.txt"), "").unwrap();
        let plugins = installed(&root).unwrap();
        assert_eq!(plugins.len(), 1);
        assert!(plugins[0].git);
        assert_eq!(plugins[0].requirements.len(), 1);
        std::fs::remove_file(node.join("requirements.txt")).unwrap();
        std::fs::remove_dir(node.join(".git")).unwrap();
        std::fs::remove_dir(node).unwrap();
        std::fs::remove_dir(comfy.join("custom_nodes")).unwrap();
        std::fs::remove_file(comfy.join("main.py")).unwrap();
        std::fs::remove_dir(comfy).unwrap();
        std::fs::remove_dir(root).unwrap();
    }
}
