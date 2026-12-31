use crate::search::Credentials;
use std::path::{Path, PathBuf};

const FILE_MAGIC_V1: &[u8] = b"AICRAFT-CREDENTIALS\0\x01";
const FILE_MAGIC_V2: &[u8] = b"AICRAFT-CREDENTIALS\0\x02";
/// 应用级附加熵：即使同一 Windows 账户下的其他程序调用 DPAPI，也无法直接解密凭据文件。
const FILE_ENTROPY: &[u8] = b"AICraft.DPAPI.Credentials.v2";

/// Civitai 当前用户接口：用于验证 API Key（401/403 表示无效，200 表示有效）。
const CIVITAI_VALIDATE_URL: &str = "https://civitai.red/api/v1/me";

/// 受 Windows DPAPI 保护的本地机密：模型服务凭据与 Git 代理地址（可能包含账号密码）。
#[derive(Clone, Debug, Default, PartialEq, Eq, serde::Serialize, serde::Deserialize)]
pub struct StoredSecrets {
    #[serde(default)]
    pub credentials: Credentials,
    #[serde(default)]
    pub git_proxy: String,
}

impl StoredSecrets {
    pub fn is_empty(&self) -> bool {
        self.credentials.huggingface.is_empty()
            && self.credentials.modelscope.is_empty()
            && self.credentials.civitai.is_empty()
            && self.git_proxy.trim().is_empty()
    }
}

/// 把旧版 settings.json 中的明文 Git 代理迁移到加密存储；已有加密值时不覆盖。
pub fn merge_legacy_git_proxy(stored: &mut StoredSecrets, legacy: &str) -> bool {
    let legacy = legacy.trim();
    if !legacy.is_empty() && stored.git_proxy.trim().is_empty() {
        stored.git_proxy = legacy.to_owned();
        true
    } else {
        false
    }
}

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

/// 加解密后端抽象：正式运行使用 Windows DPAPI，单元测试使用可移植的模拟后端，
/// 避免测试结果依赖测试机器是否加载了 Windows 用户配置。
trait Crypto {
    fn protect(input: &[u8], entropy: Option<&[u8]>) -> Result<Vec<u8>, String>;
    fn unprotect(input: &[u8], entropy: Option<&[u8]>) -> Result<Vec<u8>, String>;
}

struct PlatformCrypto;

impl Crypto for PlatformCrypto {
    fn protect(input: &[u8], entropy: Option<&[u8]>) -> Result<Vec<u8>, String> {
        platform::protect(input, entropy)
    }

    fn unprotect(input: &[u8], entropy: Option<&[u8]>) -> Result<Vec<u8>, String> {
        platform::unprotect(input, entropy)
    }
}

pub fn load_secrets() -> Result<StoredSecrets, String> {
    load_from(&path())
}

pub fn save_secrets(secrets: &StoredSecrets) -> Result<(), String> {
    save_to(&path(), secrets)
}

fn load_from(destination: &Path) -> Result<StoredSecrets, String> {
    load_from_with::<PlatformCrypto>(destination)
}

fn save_to(destination: &Path, secrets: &StoredSecrets) -> Result<(), String> {
    save_to_with::<PlatformCrypto>(destination, secrets)
}

fn load_from_with<C: Crypto>(destination: &Path) -> Result<StoredSecrets, String> {
    let bytes = match std::fs::read(destination) {
        Ok(bytes) => bytes,
        Err(error) if error.kind() == std::io::ErrorKind::NotFound => {
            return Ok(StoredSecrets::default())
        }
        Err(error) => return Err(format!("无法读取凭据文件：{error}")),
    };
    if let Some(encrypted) = bytes.strip_prefix(FILE_MAGIC_V2) {
        let mut plaintext = C::unprotect(encrypted, Some(FILE_ENTROPY)).map_err(|error| {
            format!("无法解密凭据文件，可能由其他 Windows 账户创建或文件已损坏：{error}")
        })?;
        let parsed = serde_json::from_slice::<StoredSecrets>(&plaintext)
            .map_err(|_| "凭据文件内容无法读取".to_owned());
        plaintext.fill(0);
        return parsed;
    }
    if let Some(encrypted) = bytes.strip_prefix(FILE_MAGIC_V1) {
        let mut plaintext = C::unprotect(encrypted, None).map_err(|error| {
            format!("无法解密旧版凭据文件，可能由其他 Windows 账户创建或文件已损坏：{error}")
        })?;
        let parsed = serde_json::from_slice::<Credentials>(&plaintext)
            .map_err(|_| "凭据文件内容无法读取".to_owned());
        plaintext.fill(0);
        let secrets = StoredSecrets {
            credentials: parsed?,
            git_proxy: String::new(),
        };
        // 旧版无附加熵文件在读取后自动升级为新版格式；升级失败不影响本次使用。
        if !secrets.is_empty() {
            let _ = save_to_with::<C>(destination, &secrets);
        }
        return Ok(secrets);
    }
    Err("凭据文件格式无法识别".into())
}

fn save_to_with<C: Crypto>(destination: &Path, secrets: &StoredSecrets) -> Result<(), String> {
    if secrets.is_empty() {
        match std::fs::remove_file(destination) {
            Ok(()) => return Ok(()),
            Err(error) if error.kind() == std::io::ErrorKind::NotFound => return Ok(()),
            Err(error) => return Err(format!("无法删除凭据文件：{error}")),
        }
    }
    let mut plaintext = serde_json::to_vec(secrets).map_err(|_| "无法编码访问凭据")?;
    let encrypted = C::protect(&plaintext, Some(FILE_ENTROPY));
    plaintext.fill(0);
    let encrypted = encrypted?;
    let mut bytes = FILE_MAGIC_V2.to_vec();
    bytes.extend_from_slice(&encrypted);
    let parent = destination.parent().ok_or("凭据文件路径无效")?;
    std::fs::create_dir_all(parent).map_err(|error| format!("无法创建凭据目录：{error}"))?;
    let temp = destination.with_extension("bin.tmp");
    std::fs::write(&temp, bytes).map_err(|error| format!("无法写入凭据文件：{error}"))?;
    // Windows 上 rename 会原子替换已有文件，避免先删除导致断电或崩溃时凭据丢失。
    if let Err(error) = std::fs::rename(&temp, destination) {
        let _ = std::fs::remove_file(&temp);
        return Err(format!("无法保存凭据文件：{error}"));
    }
    Ok(())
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
                // 优先使用 Authorization 头，避免把 Key 暴露在 URL 和访问日志中。
                validate_bearer(&client, CIVITAI_VALIDATE_URL, &credentials.civitai).await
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

    fn transform(input: &[u8], protect: bool, entropy: Option<&[u8]>) -> Result<Vec<u8>, String> {
        if input.len() > u32::MAX as usize {
            return Err("凭据内容过大".into());
        }
        let source = DataBlob {
            size: input.len() as u32,
            data: input.as_ptr() as *mut u8,
        };
        let entropy_blob = entropy
            .filter(|value| !value.is_empty())
            .map(|value| DataBlob {
                size: value.len() as u32,
                data: value.as_ptr() as *mut u8,
            });
        let entropy_ptr = entropy_blob
            .as_ref()
            .map_or(ptr::null(), |blob| blob as *const DataBlob);
        let mut output = DataBlob {
            size: 0,
            data: ptr::null_mut(),
        };
        // CRYPTPROTECT_UI_FORBIDDEN = 0x1：禁止弹出系统凭据界面。
        // 未设置 CRYPTPROTECT_LOCAL_MACHINE，使用当前 Windows 用户作用域。
        let flags = 1;
        let ok = unsafe {
            if protect {
                CryptProtectData(
                    &source,
                    ptr::null(),
                    entropy_ptr,
                    ptr::null_mut(),
                    ptr::null_mut(),
                    flags,
                    &mut output,
                )
            } else {
                CryptUnprotectData(
                    &source,
                    ptr::null_mut(),
                    entropy_ptr,
                    ptr::null_mut(),
                    ptr::null_mut(),
                    flags,
                    &mut output,
                )
            }
        };
        if ok == 0 || output.data.is_null() {
            let code = unsafe { GetLastError() };
            return Err(format!(
                "Windows 无法保护或读取访问凭据（系统错误 {code}）；请确认程序运行在已登录的 Windows 桌面用户下"
            ));
        }
        let result =
            unsafe { std::slice::from_raw_parts(output.data, output.size as usize).to_vec() };
        unsafe {
            LocalFree(output.data as *mut c_void);
        }
        Ok(result)
    }

    pub fn protect(input: &[u8], entropy: Option<&[u8]>) -> Result<Vec<u8>, String> {
        transform(input, true, entropy)
    }

    pub fn unprotect(input: &[u8], entropy: Option<&[u8]>) -> Result<Vec<u8>, String> {
        transform(input, false, entropy)
    }
}

#[cfg(not(windows))]
mod platform {
    pub fn protect(_: &[u8], _: Option<&[u8]>) -> Result<Vec<u8>, String> {
        Err("当前平台没有配置凭据加密存储".into())
    }
    pub fn unprotect(_: &[u8], _: Option<&[u8]>) -> Result<Vec<u8>, String> {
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

    fn temp_file(name: &str) -> PathBuf {
        let dir =
            std::env::temp_dir().join(format!("aicraft-credentials-{}-{name}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(&dir).unwrap();
        dir.join("credentials.bin")
    }

    /// 可移植的模拟加解密后端：用于验证凭据文件的格式、迁移、清除与篡改检测逻辑，
    /// 不依赖测试机器是否加载了 Windows 用户配置。
    struct MockCrypto;

    fn mock_key(entropy: Option<&[u8]>) -> Vec<u8> {
        let mut key = b"mock-dpapi-key".to_vec();
        if let Some(entropy) = entropy {
            key.extend_from_slice(entropy);
        }
        key
    }

    fn mock_checksum(entropy: Option<&[u8]>, data: &[u8]) -> u64 {
        let mut hash: u64 = 0xcbf2_9ce4_8422_2325;
        for byte in mock_key(entropy).iter().chain(data.iter()) {
            hash ^= u64::from(*byte);
            hash = hash.wrapping_mul(0x0000_0100_0000_01b3);
        }
        hash
    }

    impl Crypto for MockCrypto {
        fn protect(input: &[u8], entropy: Option<&[u8]>) -> Result<Vec<u8>, String> {
            let key = mock_key(entropy);
            let mut out = Vec::with_capacity(4 + input.len() + 8);
            out.extend_from_slice(&(input.len() as u32).to_le_bytes());
            for (index, byte) in input.iter().enumerate() {
                out.push(byte ^ key[index % key.len()] ^ (index as u8).wrapping_mul(37));
            }
            out.extend_from_slice(&mock_checksum(entropy, input).to_le_bytes());
            Ok(out)
        }

        fn unprotect(input: &[u8], entropy: Option<&[u8]>) -> Result<Vec<u8>, String> {
            if input.len() < 12 {
                return Err("模拟密文不完整".into());
            }
            let (body, tail) = input.split_at(input.len() - 8);
            let key = mock_key(entropy);
            let mut out = Vec::with_capacity(body.len() - 4);
            for (index, byte) in body[4..].iter().enumerate() {
                out.push(byte ^ key[index % key.len()] ^ (index as u8).wrapping_mul(37));
            }
            let expected = u64::from_le_bytes(tail.try_into().unwrap());
            if mock_checksum(entropy, &out) != expected {
                return Err("模拟密文校验失败".into());
            }
            let length = u32::from_le_bytes(body[..4].try_into().unwrap()) as usize;
            if length != out.len() {
                return Err("模拟密文长度不匹配".into());
            }
            Ok(out)
        }
    }

    #[cfg(windows)]
    #[test]
    fn dpapi_round_trip_binds_entropy_but_supports_legacy() {
        let plaintext = b"private token test";
        let entropy = Some(b"aicraft-entropy".as_slice());
        let ciphertext = match platform::protect(plaintext, entropy) {
            Ok(ciphertext) => ciphertext,
            Err(error) => {
                // 某些隔离的测试运行器没有加载 Windows 用户配置，DPAPI 不可用；
                // 其余格式、迁移与清除逻辑已由 MockCrypto 测试完整覆盖。
                eprintln!("跳过真实 DPAPI 往返测试：{error}");
                return;
            }
        };
        assert_ne!(ciphertext.as_slice(), plaintext.as_slice());
        assert_eq!(
            platform::unprotect(&ciphertext, entropy).unwrap(),
            plaintext
        );
        assert!(
            platform::unprotect(&ciphertext, None).is_err(),
            "protected data must fail without the application entropy"
        );
        let wrong = Some(b"other-entropy".as_slice());
        assert!(platform::unprotect(&ciphertext, wrong).is_err());

        let legacy = platform::protect(plaintext, None).unwrap();
        assert_eq!(platform::unprotect(&legacy, None).unwrap(), plaintext);
    }

    #[test]
    fn secrets_round_trip_binds_entropy_and_rejects_tampering() {
        let path = temp_file("roundtrip");
        let secrets = StoredSecrets {
            credentials: Credentials {
                huggingface: "hf_secret_token".into(),
                modelscope: "ms-secret-token".into(),
                civitai: String::new(),
            },
            git_proxy: "http://user:supersecret@127.0.0.1:7897".into(),
        };
        save_to_with::<MockCrypto>(&path, &secrets).unwrap();
        let raw = std::fs::read(&path).unwrap();
        assert!(raw.starts_with(FILE_MAGIC_V2));
        let raw_text = String::from_utf8_lossy(&raw);
        assert!(!raw_text.contains("hf_secret_token"));
        assert!(!raw_text.contains("ms-secret-token"));
        assert!(!raw_text.contains("supersecret"));
        let encrypted = raw.strip_prefix(FILE_MAGIC_V2).unwrap();
        assert!(
            MockCrypto::unprotect(encrypted, None).is_err(),
            "stored payload must require the application entropy"
        );
        assert_eq!(load_from_with::<MockCrypto>(&path).unwrap(), secrets);

        // 篡改密文会被完整性校验发现并给出明确提示。
        let mut tampered = raw.clone();
        let last = tampered.len() - 1;
        tampered[last] ^= 0xff;
        std::fs::write(&path, tampered).unwrap();
        let error = load_from_with::<MockCrypto>(&path).unwrap_err();
        assert!(
            error.contains("无法解密凭据文件"),
            "unexpected error: {error}"
        );
        assert!(error.contains("其他 Windows 账户") || error.contains("已损坏"));
        let _ = std::fs::remove_dir_all(path.parent().unwrap());
    }

    #[test]
    fn legacy_v1_credentials_upgrade_to_v2() {
        let path = temp_file("legacy");
        let credentials = Credentials {
            huggingface: "old-token".into(),
            ..Default::default()
        };
        let mut plaintext = serde_json::to_vec(&credentials).unwrap();
        let encrypted = MockCrypto::protect(&plaintext, None).unwrap();
        plaintext.fill(0);
        let mut bytes = FILE_MAGIC_V1.to_vec();
        bytes.extend_from_slice(&encrypted);
        std::fs::write(&path, bytes).unwrap();

        let loaded = load_from_with::<MockCrypto>(&path).unwrap();
        assert_eq!(loaded.credentials, credentials);
        assert!(loaded.git_proxy.is_empty());
        let raw = std::fs::read(&path).unwrap();
        assert!(
            raw.starts_with(FILE_MAGIC_V2),
            "legacy file should be upgraded to v2 on load"
        );
        assert_eq!(load_from_with::<MockCrypto>(&path).unwrap(), loaded);
        let _ = std::fs::remove_dir_all(path.parent().unwrap());
    }

    #[test]
    fn clearing_all_secrets_deletes_file_and_rejects_unknown_format() {
        let path = temp_file("clear");
        let secrets = StoredSecrets {
            credentials: Credentials::default(),
            git_proxy: "http://127.0.0.1:7897".into(),
        };
        save_to_with::<MockCrypto>(&path, &secrets).unwrap();
        assert!(path.exists());
        save_to_with::<MockCrypto>(&path, &StoredSecrets::default()).unwrap();
        assert!(!path.exists());
        assert_eq!(
            load_from_with::<MockCrypto>(&path).unwrap(),
            StoredSecrets::default()
        );

        std::fs::write(&path, b"not a credentials file").unwrap();
        assert!(load_from_with::<MockCrypto>(&path)
            .unwrap_err()
            .contains("凭据文件格式无法识别"));
        let mut truncated = FILE_MAGIC_V2.to_vec();
        truncated.extend_from_slice(b"broken");
        std::fs::write(&path, truncated).unwrap();
        assert!(load_from_with::<MockCrypto>(&path)
            .unwrap_err()
            .contains("无法解密凭据文件"));
        let _ = std::fs::remove_dir_all(path.parent().unwrap());
    }

    #[test]
    fn legacy_git_proxy_migrates_only_when_encrypted_value_is_missing() {
        let mut stored = StoredSecrets::default();
        assert!(!merge_legacy_git_proxy(&mut stored, "   "));
        assert!(stored.is_empty());
        assert!(merge_legacy_git_proxy(
            &mut stored,
            " http://user:pass@127.0.0.1:7897 "
        ));
        assert_eq!(stored.git_proxy, "http://user:pass@127.0.0.1:7897");
        assert!(!merge_legacy_git_proxy(&mut stored, "http://other:1"));
        assert_eq!(stored.git_proxy, "http://user:pass@127.0.0.1:7897");
    }

    #[test]
    fn civitai_validation_targets_current_user_endpoint() {
        assert_eq!(CIVITAI_VALIDATE_URL, "https://civitai.red/api/v1/me");
        assert!(!CIVITAI_VALIDATE_URL.ends_with("/user"));
    }

    fn mock_bearer_status(status_line: &'static str) -> (CredentialStatus, String) {
        use std::io::{Read, Write};
        let listener = std::net::TcpListener::bind("127.0.0.1:0").unwrap();
        let addr = listener.local_addr().unwrap();
        let handle = std::thread::spawn(move || {
            let (mut stream, _) = listener.accept().unwrap();
            let mut buffer = [0u8; 2048];
            let read = stream.read(&mut buffer).unwrap();
            let request = String::from_utf8_lossy(&buffer[..read]).into_owned();
            let response = format!(
                "{status_line}\r\nContent-Type: application/json\r\nContent-Length: 2\r\nConnection: close\r\n\r\n{{}}"
            );
            stream.write_all(response.as_bytes()).unwrap();
            request
        });
        let runtime = tokio::runtime::Builder::new_current_thread()
            .enable_all()
            .build()
            .unwrap();
        let client = reqwest::Client::builder()
            .timeout(std::time::Duration::from_secs(5))
            .build()
            .unwrap();
        let status = runtime.block_on(validate_bearer(
            &client,
            &format!("http://{addr}/api/v1/me"),
            " test-token ",
        ));
        (status, handle.join().unwrap())
    }

    #[test]
    fn civitai_bearer_validation_distinguishes_valid_and_invalid_keys() {
        let (status, request) = mock_bearer_status("HTTP/1.1 200 OK");
        assert_eq!(status, CredentialStatus::Valid);
        assert!(
            request.starts_with("GET /api/v1/me "),
            "unexpected request: {request}"
        );
        let lower = request.to_ascii_lowercase();
        assert!(
            lower.contains("authorization: bearer test-token"),
            "API key should be sent as a bearer header: {request}"
        );
        assert!(
            !request.contains("?token="),
            "API key must not leak into the URL"
        );

        let (status, _) = mock_bearer_status("HTTP/1.1 401 Unauthorized");
        assert_eq!(status, CredentialStatus::Invalid);
        let (status, _) = mock_bearer_status("HTTP/1.1 503 Service Unavailable");
        assert_eq!(status, CredentialStatus::Unavailable);
    }
}
