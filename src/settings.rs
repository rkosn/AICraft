use serde::{Deserialize, Serialize};
use std::path::PathBuf;

#[derive(Clone, Copy)]
pub enum PathField {
    Downloads,
    ComfyRoot,
    Python,
}

pub fn choose_path(field: PathField) -> std::sync::mpsc::Receiver<Result<Option<String>, String>> {
    let (tx, rx) = std::sync::mpsc::channel();
    std::thread::spawn(move || {
        let dialog = match field {
            PathField::Python => "$d = New-Object System.Windows.Forms.OpenFileDialog; $d.Filter = 'Python (python.exe)|python.exe|Executable (*.exe)|*.exe' ",
            _ => "$d = New-Object System.Windows.Forms.FolderBrowserDialog ",
        };
        let script = format!(
            "[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false); Add-Type -AssemblyName System.Windows.Forms; {dialog}; if ($d.ShowDialog() -eq 'OK') {{ [Console]::Write($d.SelectedPath) }}; $d.Dispose()"
        );
        let script = if matches!(field, PathField::Python) {
            script.replace("$d.SelectedPath", "$d.FileName")
        } else {
            script
        };
        let mut command = std::process::Command::new("powershell.exe");
        command.args(["-NoProfile", "-NonInteractive", "-STA", "-Command", &script]);
        #[cfg(windows)]
        {
            use std::os::windows::process::CommandExt;
            command.creation_flags(0x08000000);
        }
        let result = command
            .output()
            .map_err(|e| e.to_string())
            .and_then(|output| {
                if !output.status.success() {
                    return Err(String::from_utf8_lossy(&output.stderr).into_owned());
                }
                let path = String::from_utf8_lossy(&output.stdout).into_owned();
                Ok((!path.is_empty()).then_some(path))
            });
        let _ = tx.send(result);
    });
    rx
}

#[derive(Clone, Serialize, Deserialize)]
#[serde(default)]
pub struct Settings {
    pub directory: String,
    pub concurrency: usize,
    pub chunk_threads: usize,
    pub hf_mirror: bool,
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
            chunk_threads: 4,
            hf_mirror: false,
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
        settings.chunk_threads = settings.chunk_threads.clamp(1, 8);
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
        assert_eq!(settings.chunk_threads, 4);
        assert!(!settings.dark);
        assert!(!settings.auto_install_comfy_dependencies);
    }

    #[test]
    fn settings_round_trip_preserves_preferences() {
        let settings = Settings {
            directory: "D:/Models".into(),
            concurrency: 6,
            chunk_threads: 2,
            hf_mirror: true,
            dark: true,
            comfy_root: "D:/ComfyUI".into(),
            comfy_python: "D:/Python/python.exe".into(),
            auto_install_comfy_dependencies: true,
        };
        let restored: Settings =
            serde_json::from_slice(&serde_json::to_vec(&settings).unwrap()).unwrap();
        assert_eq!(restored.directory, settings.directory);
        assert_eq!(restored.concurrency, 6);
        assert!(restored.dark && restored.auto_install_comfy_dependencies);
        assert_eq!(restored.comfy_python, settings.comfy_python);
    }
}
