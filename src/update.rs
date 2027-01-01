use std::sync::mpsc;

const RELEASES_API: &str = "https://api.github.com/repos/rkosn/AICraft/releases/latest";
const RELEASES_FALLBACK: &str = "https://github.com/rkosn/AICraft/releases";

/// GitHub Releases 上可用的新版本信息。
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct UpdateInfo {
    pub version: String,
    pub url: String,
}

pub fn current_version() -> &'static str {
    env!("CARGO_PKG_VERSION")
}

fn version_tuple(version: &str) -> Option<(u64, u64, u64)> {
    let version = version.trim().trim_start_matches(['v', 'V']);
    let core = version.split(['-', '+']).next().unwrap_or(version);
    let mut parts = core.split('.');
    let major = parts.next()?.parse().ok()?;
    let minor = parts.next()?.parse().ok()?;
    let patch = parts.next().unwrap_or("0").parse().ok()?;
    Some((major, minor, patch))
}

/// 判断 `remote` 是否比 `current` 更新；无法解析的版本号视为不更新。
pub fn is_newer(remote: &str, current: &str) -> bool {
    match (version_tuple(remote), version_tuple(current)) {
        (Some(remote), Some(current)) => remote > current,
        _ => false,
    }
}

/// 解析 GitHub Releases API 响应，返回比 `current` 更新的版本信息。
pub fn parse_latest_release(body: &str, current: &str) -> Result<Option<UpdateInfo>, String> {
    let value: serde_json::Value =
        serde_json::from_str(body).map_err(|error| format!("更新信息解析失败：{error}"))?;
    let Some(tag) = value
        .get("tag_name")
        .and_then(|tag| tag.as_str())
        .map(str::trim)
        .filter(|tag| !tag.is_empty())
    else {
        if let Some(message) = value.get("message").and_then(|message| message.as_str()) {
            return Err(format!("GitHub API 返回：{message}"));
        }
        return Err("未找到最新版本标签".into());
    };
    let version = tag.trim_start_matches(['v', 'V']).to_owned();
    let url = value
        .get("html_url")
        .and_then(|url| url.as_str())
        .map(str::trim)
        .filter(|url| !url.is_empty())
        .map(str::to_owned)
        .unwrap_or_else(|| format!("{RELEASES_FALLBACK}/tag/{tag}"));
    if is_newer(&version, current) {
        Ok(Some(UpdateInfo { version, url }))
    } else {
        Ok(None)
    }
}

fn fetch_latest() -> Result<Option<UpdateInfo>, String> {
    let runtime = tokio::runtime::Builder::new_current_thread()
        .enable_all()
        .build()
        .map_err(|error| format!("检查更新失败：{error}"))?;
    runtime.block_on(async {
        let client = reqwest::Client::builder()
            .user_agent(crate::USER_AGENT)
            .timeout(std::time::Duration::from_secs(10))
            .build()
            .map_err(|error| format!("检查更新失败：{error}"))?;
        let response = client
            .get(RELEASES_API)
            .header("Accept", "application/vnd.github+json")
            .send()
            .await
            .map_err(|error| format!("检查更新失败：{error}"))?;
        if !response.status().is_success() {
            return Err(format!("检查更新失败：HTTP {}", response.status().as_u16()));
        }
        let body = response
            .text()
            .await
            .map_err(|error| format!("读取更新信息失败：{error}"))?;
        parse_latest_release(&body, current_version())
    })
}

/// 在后台线程检查 GitHub 最新发布，结果通过通道返回。
pub fn start_check() -> mpsc::Receiver<Result<Option<UpdateInfo>, String>> {
    let (tx, rx) = mpsc::channel();
    std::thread::spawn(move || {
        let _ = tx.send(fetch_latest());
    });
    rx
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn compares_semantic_versions() {
        assert!(is_newer("0.2.0", "0.1.1"));
        assert!(is_newer("v1.0.0", "0.9.9"));
        assert!(is_newer("0.1.10", "0.1.9"));
        assert!(!is_newer("0.1.1", "0.1.1"));
        assert!(!is_newer("0.1.0", "0.1.1"));
        assert!(!is_newer("not-a-version", "0.1.1"));
    }

    #[test]
    fn parses_latest_release_and_ignores_older_or_invalid() {
        let body = r#"{
            "tag_name": "v0.2.0",
            "html_url": "https://github.com/rkosn/AICraft/releases/tag/v0.2.0"
        }"#;
        let info = parse_latest_release(body, "0.1.1").unwrap().unwrap();
        assert_eq!(info.version, "0.2.0");
        assert_eq!(
            info.url,
            "https://github.com/rkosn/AICraft/releases/tag/v0.2.0"
        );
        assert!(parse_latest_release(body, "0.2.0").unwrap().is_none());
        assert!(parse_latest_release(body, "0.3.0").unwrap().is_none());
        let fallback = parse_latest_release(r#"{"tag_name":"0.2.0"}"#, "0.1.1")
            .unwrap()
            .unwrap();
        assert_eq!(
            fallback.url,
            "https://github.com/rkosn/AICraft/releases/tag/0.2.0"
        );
        assert!(parse_latest_release(r#"{"message":"Not Found"}"#, "0.1.1").is_err());
        assert!(parse_latest_release("not json", "0.1.1").is_err());
        assert!(parse_latest_release("{}", "0.1.1").is_err());
    }
}
