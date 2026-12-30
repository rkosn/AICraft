use crate::search::Credentials;
use std::path::PathBuf;

const FILE_MAGIC: &[u8] = b"AICRAFT-CREDENTIALS\0\x01";

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum CredentialStatus {
    #[default]
    NotSet,
    Checking,
    NeedsValidation,
    Valid,
    Invalid,
    Unavailable,
}

impl CredentialStatus {
    pub fn label(self) -> &'static str {
        match self {
            Self::NotSet => "未设置",
            Self::Checking => "正在验证…",
            Self::NeedsValidation => "修改后需重新验证",
            Self::Valid => "凭据有效",
            Self::Invalid => "凭据无效、过期或权限不足",
            Self::Unavailable => "暂时无法验证",
        }
    }

    pub fn color(self) -> eframe::egui::Color32 {
        match self {
            Self::NotSet | Self::Checking | Self::NeedsValidation | Self::Unavailable => {
                eframe::egui::Color32::from_rgb(105, 119, 130)
            }
            Self::Valid => eframe::egui::Color32::from_rgb(48, 139, 93),
            Self::Invalid => eframe::egui::Color32::from_rgb(190, 72, 65),
        }
    }
}

pub fn path() -> PathBuf {
    std::env::var_os("LOCALAPPDATA")
        .map(PathBuf::from)
        .unwrap_or_else(std::env::temp_dir)
        .join("AICraft")
        .join("credentials.bin")
}

pub fn load() -> Result<Credentials, String> {
    let bytes = match std::fs::read(path()) {
        Ok(bytes) => bytes,
        Err(error) if error.kind() == std::io::ErrorKind::NotFound => {
            return Ok(Credentials::default())
        }
        Err(error) => return Err(format!("无法读取凭据文件：{error}")),
    };
    let encrypted = bytes
        .strip_prefix(FILE_MAGIC)
        .ok_or("凭据文件格式无法识别")?;
    let mut plaintext = platform::unprotect(encrypted)?;
    let parsed = serde_json::from_slice(&plaintext).map_err(|_| "凭据文件内容无法读取");
    plaintext.fill(0);
    let credentials = parsed?;
    Ok(credentials)
}

pub fn save(credentials: &Credentials) -> Result<(), String> {
    if credentials.huggingface.is_empty()
        && credentials.modelscope.is_empty()
        && credentials.civitai.is_empty()
    {
        match std::fs::remove_file(path()) {
            Ok(()) => return Ok(()),
            Err(error) if error.kind() == std::io::ErrorKind::NotFound => return Ok(()),
            Err(error) => return Err(format!("无法删除凭据文件：{error}")),
        }
    }
    let mut plaintext = serde_json::to_vec(credentials).map_err(|_| "无法编码访问凭据")?;
    let encrypted = platform::protect(&plaintext);
    plaintext.fill(0);
    let encrypted = encrypted?;
    let mut bytes = FILE_MAGIC.to_vec();
    bytes.extend_from_slice(&encrypted);
    let destination = path();
    let parent = destination.parent().ok_or("凭据文件路径无效")?;
    std::fs::create_dir_all(parent).map_err(|error| format!("无法创建凭据目录：{error}"))?;
    let temp = destination.with_extension("bin.tmp");
    std::fs::write(&temp, bytes).map_err(|error| format!("无法写入凭据文件：{error}"))?;
    if destination.exists() {
        std::fs::remove_file(&destination).map_err(|error| format!("无法替换凭据文件：{error}"))?;
    }
    std::fs::rename(&temp, &destination).map_err(|error| format!("无法保存凭据文件：{error}"))
}

pub fn start_validation(
    credentials: Credentials,
) -> std::sync::mpsc::Receiver<[CredentialStatus; 3]> {
    let (tx, rx) = std::sync::mpsc::channel();
    std::thread::spawn(move || {
        let result = tokio::runtime::Builder::new_current_thread()
            .enable_all()
            .build()
            .map(|runtime| runtime.block_on(validate(&credentials)))
            .unwrap_or([CredentialStatus::Unavailable; 3]);
        let _ = tx.send(result);
    });
    rx
}

async fn validate(credentials: &Credentials) -> [CredentialStatus; 3] {
    let client = match reqwest::Client::builder()
        .timeout(std::time::Duration::from_secs(12))
        .user_agent(crate::USER_AGENT)
        .build()
    {
        Ok(client) => client,
        Err(_) => return [CredentialStatus::Unavailable; 3],
    };
    let (hf, modelscope, civitai) = tokio::join!(
        async {
            if credentials.huggingface.trim().is_empty() {
                CredentialStatus::NotSet
            } else {
                validate_bearer(
                    &client,
                    "https://huggingface.co/api/whoami-v2",
                    &credentials.huggingface,
                )
                .await
            }
        },
        async {
            if credentials.modelscope.trim().is_empty() {
                CredentialStatus::NotSet
            } else {
                validate_bearer(
                    &client,
                    "https://www.modelscope.cn/api/v1/user/info",
                    &credentials.modelscope,
                )
                .await
            }
        },
        async {
            if credentials.civitai.trim().is_empty() {
                CredentialStatus::NotSet
            } else {
                let response = client
                    .get("https://civitai.red/api/v1/user")
                    .query(&[("token", credentials.civitai.trim())])
                    .send()
                    .await;
                status_from_response(response)
            }
        },
    );
    [hf, modelscope, civitai]
}

async fn validate_bearer(client: &reqwest::Client, url: &str, token: &str) -> CredentialStatus {
    let response = client.get(url).bearer_auth(token.trim()).send().await;
    status_from_response(response)
}

fn status_from_response(response: Result<reqwest::Response, reqwest::Error>) -> CredentialStatus {
    match response {
        Ok(response) if response.status().is_success() => CredentialStatus::Valid,
        Ok(response) if matches!(response.status().as_u16(), 401 | 403) => {
            CredentialStatus::Invalid
        }
        _ => CredentialStatus::Unavailable,
    }
}

#[cfg(windows)]
mod platform {
    use std::ffi::c_void;
    use std::ptr;

    #[repr(C)]
    struct DataBlob {
        size: u32,
        data: *mut u8,
    }

    #[link(name = "Crypt32")]
    unsafe extern "system" {
        fn CryptProtectData(
            input: *const DataBlob,
            description: *const u16,
            entropy: *const DataBlob,
            reserved: *mut c_void,
            prompt: *mut c_void,
            flags: u32,
            output: *mut DataBlob,
        ) -> i32;
        fn CryptUnprotectData(
            input: *const DataBlob,
            description: *mut *mut u16,
            entropy: *const DataBlob,
            reserved: *mut c_void,
            prompt: *mut c_void,
            flags: u32,
            output: *mut DataBlob,
        ) -> i32;
    }

    #[link(name = "Kernel32")]
    unsafe extern "system" {
        fn LocalFree(memory: *mut c_void) -> *mut c_void;
        fn GetLastError() -> u32;
    }

    fn transform(input: &[u8], protect: bool) -> Result<Vec<u8>, String> {
        if input.len() > u32::MAX as usize {
            return Err("凭据内容过大".into());
        }
        let source = DataBlob {
            size: input.len() as u32,
            data: input.as_ptr() as *mut u8,
        };
        let mut output = DataBlob {
            size: 0,
            data: ptr::null_mut(),
        };
        let ok = unsafe {
            if protect {
                CryptProtectData(
                    &source,
                    ptr::null(),
                    ptr::null(),
                    ptr::null_mut(),
                    ptr::null_mut(),
                    1,
                    &mut output,
                )
            } else {
                CryptUnprotectData(
                    &source,
                    ptr::null_mut(),
                    ptr::null(),
                    ptr::null_mut(),
                    ptr::null_mut(),
                    1,
                    &mut output,
                )
            }
        };
        if ok == 0 || output.data.is_null() {
            let code = unsafe { GetLastError() };
            return Err(format!("Windows 无法保护或读取访问凭据（系统错误 {code}）"));
        }
        let result =
            unsafe { std::slice::from_raw_parts(output.data, output.size as usize).to_vec() };
        unsafe {
            LocalFree(output.data as *mut c_void);
        }
        Ok(result)
    }

    pub fn protect(input: &[u8]) -> Result<Vec<u8>, String> {
        transform(input, true)
    }

    pub fn unprotect(input: &[u8]) -> Result<Vec<u8>, String> {
        transform(input, false)
    }
}

#[cfg(not(windows))]
mod platform {
    pub fn protect(_: &[u8]) -> Result<Vec<u8>, String> {
        Err("当前平台没有配置凭据加密存储".into())
    }
    pub fn unprotect(_: &[u8]) -> Result<Vec<u8>, String> {
        Err("当前平台没有配置凭据解密".into())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn credential_status_labels_distinguish_validity() {
        assert_ne!(
            CredentialStatus::Valid.label(),
            CredentialStatus::Invalid.label()
        );
        assert_eq!(CredentialStatus::NotSet.label(), "未设置");
    }

    #[cfg(windows)]
    #[test]
    #[ignore = "this test runner has no loaded Windows DPAPI user profile; desktop profile is required"]
    fn dpapi_round_trip() {
        let plaintext = b"private token test";
        let ciphertext = platform::protect(plaintext).unwrap();
        assert_ne!(ciphertext, plaintext);
        assert_eq!(platform::unprotect(&ciphertext).unwrap(), plaintext);
    }
}
