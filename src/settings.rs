use serde::{Deserialize, Serialize};
use std::path::PathBuf;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum PathField {
    Downloads,
    ComfyRoot,
    Python,
    ExtraModels,
}

pub fn log_file() -> PathBuf {
    Settings::path()
        .parent()
        .unwrap()
        .join("logs")
        .join("aicraft.log")
}

fn append_log(path: &std::path::Path, message: &str) -> std::io::Result<()> {
    use std::io::Write;
    std::fs::create_dir_all(path.parent().unwrap())?;
    let mut file = std::fs::OpenOptions::new()
        .create(true)
        .append(true)
        .open(path)?;
    let timestamp = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .unwrap_or_default()
        .as_secs();
    writeln!(file, "[{timestamp}] {message}")
}

pub fn log(message: &str) {
    let _ = append_log(&log_file(), message);
}

pub fn recent_log() -> Result<String, String> {
    read_recent_log(&log_file())
}

fn read_recent_log(path: &std::path::Path) -> Result<String, String> {
    use std::io::{Read, Seek, SeekFrom};
    if !path.exists() {
        return Ok(String::new());
    }
    let mut file = std::fs::File::open(path).map_err(|e| e.to_string())?;
    let length = file.metadata().map_err(|e| e.to_string())?.len();
    file.seek(SeekFrom::Start(length.saturating_sub(64 * 1024)))
        .map_err(|e| e.to_string())?;
    let mut bytes = Vec::new();
    file.read_to_end(&mut bytes).map_err(|e| e.to_string())?;
    let text = String::from_utf8_lossy(&bytes);
    Ok(if length > 64 * 1024 {
        text.split_once('\n')
            .map(|(_, rest)| rest)
            .unwrap_or("")
            .to_owned()
    } else {
        text.into_owned()
    })
}

pub fn open_log_directory() -> Result<(), String> {
    let file = log_file();
    let directory = file.parent().ok_or("日志目录无效")?;
    std::fs::create_dir_all(directory).map_err(|e| e.to_string())?;
    std::process::Command::new("explorer.exe")
        .arg(directory)
        .spawn()
        .map(|_| ())
        .map_err(|e| e.to_string())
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
    pub search_huggingface: bool,
    pub search_modelscope: bool,
    pub search_civitai: bool,
    pub search_priority: usize,
    pub task_columns: TaskColumns,
    #[serde(default = "default_installed_widths")]
    pub installed_widths: [u16; 3],
    pub directory: String,
    pub concurrency: usize,
    pub chunk_threads: usize,
    pub hf_mirror: bool,
    #[serde(default = "default_auto_resume")]
    pub auto_resume: bool,
    #[serde(default)]
    pub speed_limit_kbps: u64,
    #[serde(default = "default_auto_resume")]
    pub mirror_fallback: bool,
    #[serde(default = "default_auto_resume")]
    pub check_updates: bool,
    #[serde(default)]
    pub extra_model_paths: String,
    pub dark: bool,
    pub comfy_root: String,
    pub comfy_python: String,
    pub auto_install_comfy_dependencies: bool,
    #[serde(default)]
    pub git_proxy_enabled: bool,
    /// 解密后的 Git 代理地址，仅在内存中使用；写入磁盘时由 credentials 模块用 Windows DPAPI 加密。
    /// skip_serializing 保证 settings.json 不再出现明文，旧配置里的该字段仍可被读取并迁移。
    #[serde(default, skip_serializing)]
    pub git_proxy: String,
}

#[derive(Clone, Serialize, Deserialize)]
#[serde(default)]
pub struct TaskColumns {
    pub sort: usize,
    pub descending: bool,
    pub table_view: bool,
    #[serde(alias = "location")]
    pub size: bool,
    pub speed: bool,
    pub remaining: bool,
    pub order: [usize; 3],
    pub widths: [u16; 3],
    #[serde(
        default = "default_main_widths",
        deserialize_with = "deserialize_main_widths"
    )]
    pub main_widths: [u16; 3],
    /// 下载页表格列宽：文件名 / 已下载 / 总大小 / 状态 / 进度 / 操作。
    #[serde(
        default = "default_download_widths",
        deserialize_with = "deserialize_download_widths"
    )]
    pub download_widths: [u16; 6],
}

fn default_auto_resume() -> bool {
    true
}

pub const SPEED_LIMIT_MAX_KBPS: u64 = 1_048_576;

/// 规范化共享模型目录：只保留第一个有效路径（兼容旧版多行或分号分隔配置）。
pub fn normalize_extra_model_paths(value: &str) -> String {
    value
        .lines()
        .flat_map(|line| line.split(';'))
        .map(|part| part.trim().trim_matches('"').trim_matches('\'').trim())
        .find(|part| !part.is_empty() && !part.starts_with('#'))
        .unwrap_or("")
        .to_owned()
}

pub fn split_extra_model_paths(value: &str) -> Vec<std::path::PathBuf> {
    let normalized = normalize_extra_model_paths(value);
    if normalized.is_empty() {
        Vec::new()
    } else {
        vec![std::path::PathBuf::from(normalized)]
    }
}

pub const DOWNLOAD_WIDTHS_MIN: [u16; 6] = [140, 64, 64, 72, 120, 80];
pub const DOWNLOAD_WIDTH_MAX: u16 = 900;

fn default_download_widths() -> [u16; 6] {
    [268, 86, 86, 104, 196, 104]
}

fn deserialize_download_widths<'de, D>(deserializer: D) -> Result<[u16; 6], D::Error>
where
    D: serde::Deserializer<'de>,
{
    let values = Vec::<u16>::deserialize(deserializer)?;
    Ok(<[u16; 6]>::try_from(values.as_slice()).unwrap_or_else(|_| default_download_widths()))
}

fn default_main_widths() -> [u16; 3] {
    [280, 110, 260]
}

fn default_installed_widths() -> [u16; 3] {
    [300, 160, 380]
}

fn normalize_installed_widths(widths: &mut [u16; 3]) {
    for width in widths {
        *width = (*width).clamp(64, 1000);
    }
}

fn deserialize_main_widths<'de, D>(deserializer: D) -> Result<[u16; 3], D::Error>
where
    D: serde::Deserializer<'de>,
{
    let values = Vec::<u16>::deserialize(deserializer)?;
    Ok(match values.as_slice() {
        [name, state, progress] => [*name, *state, *progress],
        // Saved before the selection column was removed: drop its width.
        [_, name, state, progress] => [*name, *state, *progress],
        _ => default_main_widths(),
    })
}

impl Default for TaskColumns {
    fn default() -> Self {
        Self {
            sort: 0,
            descending: false,
            table_view: true,
            size: true,
            speed: true,
            remaining: true,
            order: [0, 1, 2],
            widths: [320, 100, 120],
            main_widths: default_main_widths(),
            download_widths: default_download_widths(),
        }
    }
}

impl TaskColumns {
    fn normalize(&mut self) {
        if self.sort >= 6 {
            self.sort = 0;
        }
        let mut order = self.order;
        order.sort();
        if order != [0, 1, 2] {
            self.order = [0, 1, 2];
        }
        for width in &mut self.widths {
            *width = (*width).clamp(60, 600);
        }
        for width in &mut self.main_widths {
            *width = (*width).clamp(48, 900);
        }
        for (width, min) in self.download_widths.iter_mut().zip(DOWNLOAD_WIDTHS_MIN) {
            *width = (*width).clamp(min, DOWNLOAD_WIDTH_MAX);
        }
    }
}

impl Default for Settings {
    fn default() -> Self {
        let home = std::env::var_os("USERPROFILE")
            .map(PathBuf::from)
            .unwrap_or_else(std::env::temp_dir);
        Self {
            search_huggingface: true,
            search_modelscope: true,
            search_civitai: true,
            search_priority: 0,
            task_columns: TaskColumns::default(),
            installed_widths: default_installed_widths(),
            directory: home.join("Downloads").display().to_string(),
            concurrency: 3,
            chunk_threads: 4,
            hf_mirror: false,
            auto_resume: true,
            speed_limit_kbps: 0,
            mirror_fallback: true,
            check_updates: true,
            extra_model_paths: String::new(),
            dark: false,
            comfy_root: String::new(),
            comfy_python: String::new(),
            auto_install_comfy_dependencies: false,
            git_proxy_enabled: false,
            git_proxy: String::new(),
        }
    }
}

impl Settings {
    pub fn validated(&self) -> Result<Self, String> {
        let mut settings = self.clone();
        settings.directory = settings.directory.trim().into();
        settings.comfy_root = settings.comfy_root.trim().into();
        settings.comfy_python = settings.comfy_python.trim().into();
        settings.git_proxy = settings.git_proxy.trim().into();
        if !std::path::Path::new(&settings.directory).is_absolute() {
            return Err("请输入绝对下载目录路径".into());
        }
        if !settings.comfy_root.is_empty()
            && crate::plugins::comfy_directory(std::path::Path::new(&settings.comfy_root)).is_none()
        {
            return Err("ComfyUI 目录中未找到 main.py 或 ComfyUI/main.py".into());
        }
        if !settings.comfy_python.is_empty()
            && !std::path::Path::new(&settings.comfy_python).is_file()
        {
            return Err("ComfyUI Python 路径必须指向存在的文件".into());
        }
        if settings.auto_install_comfy_dependencies && settings.comfy_python.is_empty() {
            return Err("自动安装依赖需要配置 ComfyUI Python 路径".into());
        }
        if settings.git_proxy_enabled {
            let proxy = reqwest::Url::parse(&settings.git_proxy)
                .map_err(|_| "Git 代理地址格式无效".to_owned())?;
            if !matches!(proxy.scheme(), "http" | "https" | "socks4" | "socks5")
                || proxy.host_str().is_none()
            {
                return Err("Git 代理地址需使用 HTTP、HTTPS、SOCKS4 或 SOCKS5".into());
            }
        }
        settings.concurrency = settings.concurrency.clamp(1, 8);
        settings.chunk_threads = settings
            .chunk_threads
            .clamp(1, crate::download::MAX_SEGMENT_THREADS);
        settings.search_priority = settings.search_priority.min(2);
        settings.speed_limit_kbps = settings.speed_limit_kbps.min(SPEED_LIMIT_MAX_KBPS);
        settings.extra_model_paths = normalize_extra_model_paths(&settings.extra_model_paths);
        settings.task_columns.normalize();
        normalize_installed_widths(&mut settings.installed_widths);
        settings.git_proxy = settings.git_proxy.trim().into();
        Ok(settings)
    }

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
        settings.chunk_threads = settings
            .chunk_threads
            .clamp(1, crate::download::MAX_SEGMENT_THREADS);
        settings.search_priority = settings.search_priority.min(2);
        settings.speed_limit_kbps = settings.speed_limit_kbps.min(SPEED_LIMIT_MAX_KBPS);
        settings.extra_model_paths = normalize_extra_model_paths(&settings.extra_model_paths);
        settings.task_columns.normalize();
        normalize_installed_widths(&mut settings.installed_widths);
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
    fn log_appends_without_replacing_existing_entries() {
        let root = std::env::temp_dir().join(format!("aicraft-log-test-{}", std::process::id()));
        let file = root.join("logs/aicraft.log");
        append_log(&file, "first").unwrap();
        append_log(&file, "second").unwrap();
        let contents = read_recent_log(&file).unwrap();
        assert!(contents.contains("first") && contents.contains("second"));
        std::fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn validates_optional_environment_and_trims_paths() {
        let root =
            std::env::temp_dir().join(format!("aicraft-settings-test-{}", std::process::id()));
        std::fs::create_dir_all(root.join("ComfyUI")).unwrap();
        std::fs::write(root.join("ComfyUI/main.py"), "").unwrap();
        let mut settings = Settings {
            directory: format!(" {} ", root.display()),
            comfy_root: format!(" {} ", root.display()),
            ..Default::default()
        };
        assert!(settings.validated().is_ok());
        settings.auto_install_comfy_dependencies = true;
        assert!(settings.validated().is_err());
        let python = root.join("python.exe");
        std::fs::write(&python, "").unwrap();
        settings.comfy_python = python.display().to_string();
        assert_eq!(
            settings.validated().unwrap().directory,
            root.display().to_string()
        );
        settings.comfy_root = root.join("missing").display().to_string();
        assert!(settings.validated().is_err());
        std::fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn missing_fields_use_defaults() {
        let settings: Settings = serde_json::from_str("{}").unwrap();
        assert_eq!(settings.concurrency, 3);
        assert_eq!(settings.chunk_threads, 4);
        assert!(
            settings.task_columns.size
                && settings.task_columns.speed
                && settings.task_columns.remaining
        );
        assert!(!settings.dark);
        assert!(!settings.auto_install_comfy_dependencies);
        assert!(settings.auto_resume);
        assert!(settings.mirror_fallback);
        assert!(settings.check_updates);
        assert_eq!(settings.speed_limit_kbps, 0);
    }

    #[test]
    fn task_column_widths_restore_and_stay_in_range() {
        let mut settings = Settings::default();
        settings.task_columns.main_widths = [12, 130, 510];
        settings.task_columns.widths = [700, 90, 140];
        let restored: Settings =
            serde_json::from_slice(&serde_json::to_vec(&settings).unwrap()).unwrap();
        assert_eq!(restored.task_columns.main_widths, [12, 130, 510]);
        assert_eq!(restored.task_columns.widths, [700, 90, 140]);

        let mut restored = restored;
        restored.task_columns.normalize();
        assert_eq!(restored.task_columns.main_widths, [48, 130, 510]);
        assert_eq!(restored.task_columns.widths, [600, 90, 140]);
    }

    #[test]
    fn download_table_widths_restore_and_clamp() {
        let mut settings = Settings::default();
        settings.task_columns.download_widths = [500, 90, 70, 120, 260, 96];
        let mut restored: Settings =
            serde_json::from_slice(&serde_json::to_vec(&settings).unwrap()).unwrap();
        assert_eq!(
            restored.task_columns.download_widths,
            [500, 90, 70, 120, 260, 96]
        );

        restored.task_columns.download_widths = [10, 10, 10, 10, 10, 10];
        restored.task_columns.normalize();
        assert_eq!(restored.task_columns.download_widths, DOWNLOAD_WIDTHS_MIN);

        restored.task_columns.download_widths = [999, 999, 999, 999, 999, 999];
        restored.task_columns.normalize();
        assert_eq!(
            restored.task_columns.download_widths,
            [DOWNLOAD_WIDTH_MAX; 6]
        );

        let legacy: Settings = serde_json::from_str("{}").unwrap();
        assert_eq!(
            legacy.task_columns.download_widths,
            default_download_widths()
        );
        let invalid: Settings =
            serde_json::from_str(r#"{"task_columns":{"download_widths":[1,2,3]}}"#).unwrap();
        assert_eq!(
            invalid.task_columns.download_widths,
            default_download_widths()
        );
    }

    #[test]
    fn legacy_main_widths_with_selection_column_migrate() {
        let settings: Settings =
            serde_json::from_str(r#"{"task_columns":{"main_widths":[48,280,110,260]}}"#).unwrap();
        assert_eq!(settings.task_columns.main_widths, [280, 110, 260]);
        assert_eq!(settings.task_columns.main_widths, default_main_widths());

        let invalid: Settings =
            serde_json::from_str(r#"{"task_columns":{"main_widths":[100,200]}}"#).unwrap();
        assert_eq!(invalid.task_columns.main_widths, default_main_widths());
    }

    #[test]
    fn old_location_column_preference_maps_to_size() {
        let settings: Settings =
            serde_json::from_str(r#"{"task_columns":{"location":false}}"#).unwrap();
        assert!(!settings.task_columns.size);
    }

    #[test]
    fn chunk_threads_allow_up_to_32_connections() {
        let settings = Settings {
            chunk_threads: 32,
            ..Default::default()
        };
        let restored: Settings =
            serde_json::from_slice(&serde_json::to_vec(&settings).unwrap()).unwrap();
        assert_eq!(restored.chunk_threads, 32);
        let too_many = Settings {
            chunk_threads: 99,
            ..Default::default()
        };
        assert_eq!(
            too_many.validated().unwrap().chunk_threads,
            crate::download::MAX_SEGMENT_THREADS
        );
    }

    #[test]
    fn settings_round_trip_preserves_preferences() {
        let settings = Settings {
            search_huggingface: true,
            search_modelscope: false,
            search_civitai: true,
            search_priority: 2,
            task_columns: TaskColumns::default(),
            installed_widths: [420, 210, 500],
            directory: "D:/Models".into(),
            concurrency: 6,
            chunk_threads: 2,
            hf_mirror: true,
            auto_resume: false,
            speed_limit_kbps: 4096,
            mirror_fallback: false,
            check_updates: false,
            extra_model_paths: "D:/shared".into(),
            dark: true,
            comfy_root: "D:/ComfyUI".into(),
            comfy_python: "D:/Python/python.exe".into(),
            auto_install_comfy_dependencies: true,
            git_proxy_enabled: true,
            git_proxy: "http://127.0.0.1:7897".into(),
        };
        let restored: Settings =
            serde_json::from_slice(&serde_json::to_vec(&settings).unwrap()).unwrap();
        assert_eq!(restored.directory, settings.directory);
        assert_eq!(restored.concurrency, 6);
        assert!(!restored.auto_resume);
        assert_eq!(restored.speed_limit_kbps, 4096);
        assert!(!restored.mirror_fallback);
        assert!(!restored.check_updates);
        assert_eq!(restored.extra_model_paths, "D:/shared");
        assert!(restored.dark && restored.auto_install_comfy_dependencies);
        assert_eq!(restored.comfy_python, settings.comfy_python);
        assert!(restored.git_proxy_enabled);
        assert!(
            restored.git_proxy.is_empty(),
            "git proxy must not be persisted in settings.json"
        );
        assert_eq!(restored.installed_widths, [420, 210, 500]);
        let json = String::from_utf8(serde_json::to_vec(&settings).unwrap()).unwrap();
        assert!(!json.contains("\"git_proxy\":"));
        assert!(!json.contains("7897"));

        let legacy: Settings = serde_json::from_str(
            r#"{"git_proxy_enabled":true,"git_proxy":"http://user:pass@127.0.0.1:7897"}"#,
        )
        .unwrap();
        assert!(legacy.git_proxy_enabled);
        assert_eq!(legacy.git_proxy, "http://user:pass@127.0.0.1:7897");
        let rewritten = String::from_utf8(serde_json::to_vec(&legacy).unwrap()).unwrap();
        assert!(!rewritten.contains("\"git_proxy\":"));
        assert!(!rewritten.contains("pass@"));
    }

    #[test]
    fn speed_limit_is_clamped_to_max() {
        let settings = Settings {
            speed_limit_kbps: u64::MAX,
            ..Default::default()
        };
        assert_eq!(
            settings.validated().unwrap().speed_limit_kbps,
            SPEED_LIMIT_MAX_KBPS
        );
    }

    #[test]
    fn extra_model_path_is_normalized_to_single_directory() {
        assert_eq!(
            normalize_extra_model_paths(" D:/models ; D:/other\n# comment\n"),
            "D:/models"
        );
        assert_eq!(
            normalize_extra_model_paths("\n  \"E:/shared\"  \n"),
            "E:/shared"
        );
        assert_eq!(normalize_extra_model_paths("  \n# only comment\n"), "");
        assert_eq!(
            split_extra_model_paths("D:/models; D:/other"),
            vec![PathBuf::from("D:/models")]
        );
        assert!(split_extra_model_paths(" ").is_empty());
        let settings = Settings {
            extra_model_paths: " D:/shared \n".into(),
            ..Default::default()
        };
        assert_eq!(settings.validated().unwrap().extra_model_paths, "D:/shared");
        let missing: Settings = serde_json::from_str("{}").unwrap();
        assert!(missing.extra_model_paths.is_empty());
    }

    #[test]
    fn installed_widths_restore_and_stay_in_range() {
        let mut settings = Settings::default();
        assert_eq!(settings.installed_widths, [300, 160, 380]);
        settings.installed_widths = [12, 260, 1500];
        let mut restored: Settings =
            serde_json::from_slice(&serde_json::to_vec(&settings).unwrap()).unwrap();
        assert_eq!(restored.installed_widths, [12, 260, 1500]);
        normalize_installed_widths(&mut restored.installed_widths);
        assert_eq!(restored.installed_widths, [64, 260, 1000]);

        let missing: Settings = serde_json::from_str("{}").unwrap();
        assert_eq!(missing.installed_widths, [300, 160, 380]);
    }

    #[test]
    fn invalid_enabled_git_proxy_is_rejected() {
        let settings = Settings {
            git_proxy_enabled: true,
            git_proxy: "file:///tmp/proxy".into(),
            ..Default::default()
        };
        assert!(matches!(settings.validated(), Err(error) if error.contains("Git 代理地址")));
    }

    #[test]
    fn old_settings_get_default_git_proxy_values() {
        let settings: Settings = serde_json::from_str(r#"{"directory":"D:/Models"}"#).unwrap();
        assert!(!settings.git_proxy_enabled);
        assert!(settings.git_proxy.is_empty());
    }
}
