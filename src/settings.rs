use serde::{Deserialize, Serialize};
use std::path::PathBuf;

#[derive(Clone, Serialize, Deserialize)]
#[serde(default)]
pub struct Settings {
    pub directory: String,
    pub concurrency: usize,
    pub dark: bool,
    pub comfy_root: String,
    pub comfy_python: String,
    pub auto_install_comfy_dependencies: bool,
}

impl Default for Settings {
    fn default() -> Self {
        let home = std::env::var_os("USERPROFILE")
            .map(PathBuf::from)
            .unwrap_or_else(std::env::temp_dir);
        Self {
            directory: home.join("Downloads").display().to_string(),
            concurrency: 3,
            dark: false,
            comfy_root: String::new(),
            comfy_python: String::new(),
            auto_install_comfy_dependencies: false,
        }
    }
}

impl Settings {
    fn path() -> PathBuf {
        std::env::var_os("LOCALAPPDATA")
            .map(PathBuf::from)
            .unwrap_or_else(std::env::temp_dir)
            .join("AICraft")
            .join("settings.json")
    }

    pub fn load() -> Self {
        let mut settings: Self = std::fs::read(Self::path())
            .ok()
            .and_then(|bytes| serde_json::from_slice(&bytes).ok())
            .unwrap_or_default();
        settings.concurrency = settings.concurrency.clamp(1, 8);
        if !PathBuf::from(&settings.directory).is_absolute() {
            settings.directory = Self::default().directory;
        }
        settings
    }

    pub fn save(&self) -> Result<(), String> {
        let path = Self::path();
        let save = || -> std::io::Result<()> {
            std::fs::create_dir_all(path.parent().unwrap())?;
            let temp = path.with_extension("tmp");
            std::fs::write(&temp, serde_json::to_vec_pretty(self)?)?;
            std::fs::rename(temp, path)
        };
        save().map_err(|e| e.to_string())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn missing_fields_use_defaults() {
        let settings: Settings = serde_json::from_str("{}").unwrap();
        assert_eq!(settings.concurrency, 3);
        assert!(!settings.dark);
        assert!(!settings.auto_install_comfy_dependencies);
    }
}
