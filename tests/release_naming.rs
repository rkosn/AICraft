use std::fs;
use std::path::PathBuf;

fn project_file(relative: &str) -> String {
    let root = PathBuf::from(env!("CARGO_MANIFEST_DIR"));
    fs::read_to_string(root.join(relative)).expect("read project file")
}

fn manifest_version(manifest: &str) -> &str {
    manifest
        .lines()
        .find_map(|line| line.trim().strip_prefix("version = \""))
        .and_then(|rest| rest.strip_suffix('\"'))
        .expect("package version in Cargo.toml")
}

#[test]
fn windows_release_uses_capitalized_aicraft_name() {
    let manifest = project_file("Cargo.toml");
    assert!(manifest.contains("[[bin]]\nname = \"Aicraft\"\npath = \"src/main.rs\""));
    let script = project_file("scripts/package-windows.ps1");
    let usage = project_file("scripts/使用说明.txt");
    assert!(script.contains("release\\Aicraft.exe"));
    assert!(script.contains("\"Aicraft-\" + $Version + \"-windows-x64.zip\""));
    assert!(script.contains("\"Aicraft-\" + $Version + \"-\""));
    assert!(usage.contains("Aicraft.exe"));
    assert!(!usage.contains("aicraft.exe"));
    let version = manifest_version(&manifest);
    assert!(script.contains(&format!("param([string]$Version = \"{version}\")")));
    let requirements = project_file("AICraft-重写需求文档.md");
    assert!(requirements.contains("Aicraft.exe"));
    assert!(requirements.contains(&format!("Aicraft-{version}-windows-x64.zip")));
    assert!(!requirements.contains("`aicraft.exe`"));
    let readme = project_file("README.md");
    assert!(readme.contains("Aicraft.exe"));
}
