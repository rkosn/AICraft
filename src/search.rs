use percent_encoding::percent_decode_str;
use reqwest::{Client, Url};
use serde_json::Value;
use std::cmp::Ordering;
use std::sync::mpsc::{self, Receiver, Sender};
use std::sync::Arc;
use std::time::Duration;
use tokio::sync::{oneshot, Semaphore};
use tokio::task::JoinSet;

#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub enum Source {
    HuggingFace,
    ModelScope,
    Civitai,
    Direct,
}

#[derive(Clone, Debug, Default, PartialEq, Eq, serde::Serialize, serde::Deserialize)]
pub struct Credentials {
    pub huggingface: String,
    pub modelscope: String,
    pub civitai: String,
}

impl Credentials {
    pub(crate) fn token(&self, source: Source) -> Option<&str> {
        let token = match source {
            Source::HuggingFace => &self.huggingface,
            Source::ModelScope => &self.modelscope,
            Source::Civitai => &self.civitai,
            Source::Direct => return None,
        };
        (!token.trim().is_empty()).then_some(token.trim())
    }
}

impl Source {
    pub const ALL: [Self; 3] = [Self::HuggingFace, Self::ModelScope, Self::Civitai];

    pub fn label(self) -> &'static str {
        match self {
            Self::HuggingFace => "Hugging Face",
            Self::ModelScope => "魔塔",
            Self::Civitai => "Civitai",
            Self::Direct => "直链",
        }
    }
}

fn source_for_host(host: Option<&str>) -> Source {
    match host {
        Some("huggingface.co" | "hf.co") => Source::HuggingFace,
        Some("modelscope.cn" | "www.modelscope.cn") => Source::ModelScope,
        Some("civitai.com" | "www.civitai.com" | "civitai.red" | "www.civitai.red") => {
            Source::Civitai
        }
        _ => Source::Direct,
    }
}

fn client_with_credentials(
    timeout: Duration,
    _source: Source,
    _credentials: &Credentials,
) -> Result<Client, String> {
    Client::builder()
        .timeout(timeout)
        .user_agent(crate::USER_AGENT)
        .build()
        .map_err(|error| error.to_string())
}

#[derive(Clone, Debug)]
pub struct ModelFile {
    pub source: Source,
    pub model: String,
    pub repository: String,
    pub path: String,
    pub size: Option<u64>,
    pub sha256: Option<String>,
    pub downloads: u64,
    pub url: String,
    pub relevance: u32,
    /// 下载时在保存目录下创建的相对子目录（整仓库下载时使用仓库名）。
    pub target_subdir: Option<String>,
}

#[derive(Debug)]
pub struct SearchResult {
    pub source: Source,
    pub files: Vec<ModelFile>,
    pub warning: Option<String>,
}

pub struct SearchHandle {
    pub results: Receiver<SearchResult>,
    cancel: Option<oneshot::Sender<()>>,
}

pub fn bare_repository(input: &str) -> bool {
    let parts: Vec<_> = input.split('/').collect();
    parts.len() == 2
        && parts.iter().all(|part| {
            !part.is_empty()
                && *part != "."
                && *part != ".."
                && part
                    .chars()
                    .all(|c| c.is_ascii_alphanumeric() || "-_.".contains(c))
        })
}

fn model_link(input: &str) -> Result<(Source, Repository, Option<String>), String> {
    let url = Url::parse(input).map_err(|_| "链接格式无效")?;
    if !matches!(url.scheme(), "http" | "https") {
        return Err("仅支持 HTTP 或 HTTPS 链接".into());
    }
    let source = match url.host_str() {
        Some("huggingface.co" | "hf.co") => Source::HuggingFace,
        Some("modelscope.cn" | "www.modelscope.cn") => Source::ModelScope,
        _ => return Err("暂不支持此平台链接".into()),
    };
    let mut parts: Vec<String> = url
        .path_segments()
        .into_iter()
        .flatten()
        .filter(|s| !s.is_empty())
        .map(|s| {
            percent_encoding::percent_decode_str(s)
                .decode_utf8_lossy()
                .into_owned()
        })
        .collect();
    if parts
        .first()
        .is_some_and(|s| matches!(s.as_str(), "models" | "datasets" | "spaces"))
    {
        parts.remove(0);
    }
    if parts.len() < 2
        || parts
            .iter()
            .any(|s| s == "." || s == ".." || s.contains(['/', '\\']))
    {
        return Err("仓库路径无效".into());
    }
    let id = format!("{}/{}", parts[0], parts[1]);
    let mut revision = if source == Source::HuggingFace {
        "main"
    } else {
        "master"
    }
    .to_owned();
    let mut file = None;
    match parts.get(2).map(String::as_str) {
        None | Some("summary") => {}
        Some("tree") if parts.len() >= 4 => revision = parts[3].clone(),
        Some("resolve" | "blob") if parts.len() >= 5 => {
            revision = parts[3].clone();
            file = Some(parts[4..].join("/"));
        }
        Some("file") if parts.len() >= 6 && parts[3] == "view" => {
            revision = parts[4].clone();
            file = Some(parts[5..].join("/"));
        }
        _ => return Err("不支持的仓库链接格式".into()),
    }
    Ok((
        source,
        Repository {
            name: parts[1].clone(),
            id,
            revision,
            downloads: 0,
        },
        file,
    ))
}

pub fn start_link(input: String) -> SearchHandle {
    start_link_authenticated(input, Credentials::default())
}

pub fn start_link_authenticated(input: String, credentials: Credentials) -> SearchHandle {
    let (tx, results) = mpsc::channel();
    let (cancel, cancelled) = oneshot::channel();
    std::thread::spawn(move || {
        if let Ok(url) = Url::parse(&input) {
            if matches!(url.scheme(), "http" | "https")
                && (!matches!(
                    url.host_str(),
                    Some(
                        "huggingface.co"
                            | "hf.co"
                            | "modelscope.cn"
                            | "www.modelscope.cn"
                            | "civitai.com"
                            | "www.civitai.com"
                            | "civitai.red"
                            | "www.civitai.red"
                    )
                ) || (matches!(
                    url.host_str(),
                    Some("civitai.com" | "www.civitai.com" | "civitai.red" | "www.civitai.red")
                ) && url.path().starts_with("/api/download/models/")))
            {
                let result = tokio::runtime::Builder::new_current_thread()
                    .enable_all()
                    .build()
                    .map_err(|e| e.to_string())
                    .and_then(|rt| {
                        rt.block_on(async {
                            let source = source_for_host(url.host_str());
                            let client = client_with_credentials(
                                Duration::from_secs(30),
                                source,
                                &credentials,
                            )?;
                            tokio::select! {
                                result = direct_file(&client, url, credentials.token(source)) => result,
                                _ = cancelled => Err("已取消".into()),
                            }
                        })
                    });
                let (files, warning) = match result {
                    Ok(file) => (vec![file], None),
                    Err(error) => (vec![], Some(error)),
                };
                let _ = tx.send(SearchResult {
                    source: Source::Direct,
                    files,
                    warning,
                });
                return;
            }
        }
        if bare_repository(&input) {
            let result = tokio::runtime::Builder::new_current_thread().enable_all().build()
                .map_err(|e| e.to_string()).and_then(|rt| rt.block_on(async {
                    let client = client_with_credentials(Duration::from_secs(30), Source::ModelScope, &credentials)?;
                    let mut repo = Repository {
                        name: input.split('/').next_back().unwrap_or(&input).into(),
                        id: input.clone(),
                        revision: "master".into(),
                        downloads: 0,
                    };
                    tokio::select! {
                        result = async {
                            match list_files_pages_authenticated(&client, Source::ModelScope, &repo, 1000, credentials.token(Source::ModelScope)).await {
                                Err(error) if error.contains("404 Not Found") => {
                                    repo.revision = "main".into();
                                    list_files_pages_authenticated(&client, Source::HuggingFace, &repo, 1000, credentials.token(Source::HuggingFace)).await.map(|files| (Source::HuggingFace, files))
                                }
                                result => result.map(|files| (Source::ModelScope, files)),
                            }
                        } => result,
                        _ = cancelled => Err("已取消".into()),
                    }
                }));
            let (source, files, warning) = match result {
                Ok((source, files)) => (source, files, None),
                Err(error) => (Source::ModelScope, vec![], Some(error)),
            };
            let _ = tx.send(SearchResult {
                source,
                files,
                warning,
            });
            return;
        }
        if let Some((endpoint, version)) = civitai_link(&input) {
            let result = tokio::runtime::Builder::new_current_thread().enable_all().build()
                .map_err(|e| e.to_string()).and_then(|rt| rt.block_on(async {
                    let client = client_with_credentials(Duration::from_secs(30), Source::Civitai, &credentials)?;
                    let mut request = client.get(endpoint);
                    if let Some(token) = credentials.token(Source::Civitai) { request = request.query(&[("token", token)]); }
                    let response = request.send().await.map_err(|e| e.without_url().to_string())?;
                    let body = json(response).await?;
                    let body = if version { serde_json::json!({"items": [{"id": body["modelId"], "name": body["model"]["name"], "modelVersions": [body]}]}) }
                        else { serde_json::json!({"items": [body]}) };
                    Ok(civitai_files(&body))
                }));
            let (files, warning) = match result {
                Ok(files) => (files, None),
                Err(error) => (vec![], Some(error)),
            };
            let _ = tx.send(SearchResult {
                source: Source::Civitai,
                files,
                warning,
            });
            return;
        }
        let parsed = model_link(&input);
        let source = parsed.as_ref().map(|p| p.0).unwrap_or(Source::HuggingFace);
        let runtime = tokio::runtime::Builder::new_current_thread()
            .enable_all()
            .build();
        let result = match (runtime, parsed) {
            (Ok(rt), Ok((source, repo, file))) => rt.block_on(async {
                let client = client_with_credentials(Duration::from_secs(30), source, &credentials)?;
                tokio::select! {
                    result = list_files_pages_authenticated(&client, source, &repo, 1000, credentials.token(source)) => result.map(|mut files| {
                        if let Some(path) = file { files.retain(|f| f.path == path); }
                        files
                    }),
                    _ = cancelled => Err("已取消".into()),
                }
            }),
            (_, Err(error)) => Err(error),
            (Err(error), _) => Err(error.to_string()),
        };
        let (files, warning) = match result {
            Ok(files) => (files, None),
            Err(error) => (vec![], Some(error)),
        };
        let _ = tx.send(SearchResult {
            source,
            files,
            warning,
        });
    });
    SearchHandle {
        results,
        cancel: Some(cancel),
    }
}

fn disposition_filename(header: &str) -> Option<String> {
    let mut plain = None;
    for part in header.split(';').skip(1).map(str::trim) {
        if let Some(value) = part
            .strip_prefix("filename*=UTF-8''")
            .or_else(|| part.strip_prefix("filename*=utf-8''"))
        {
            return Some(
                percent_encoding::percent_decode_str(value)
                    .decode_utf8_lossy()
                    .into_owned(),
            );
        }
        if let Some(value) = part.strip_prefix("filename=") {
            plain = Some(value.trim_matches('"').to_owned());
        }
    }
    plain
}

async fn direct_file(client: &Client, url: Url, token: Option<&str>) -> Result<ModelFile, String> {
    let mut head_request = client.head(url.clone());
    if let Some(token) = token {
        head_request = head_request.bearer_auth(token);
    }
    let head = head_request
        .send()
        .await
        .map_err(|e| e.without_url().to_string())?;
    let response = if matches!(head.status().as_u16(), 405 | 501) {
        let mut request = client.get(url.clone()).header("Range", "bytes=0-0");
        if let Some(token) = token {
            request = request.bearer_auth(token);
        }
        request
            .send()
            .await
            .map_err(|e| e.without_url().to_string())?
    } else {
        head
    }
    .error_for_status()
    .map_err(|e| e.without_url().to_string())?;
    if response
        .headers()
        .get("content-type")
        .and_then(|v| v.to_str().ok())
        .is_some_and(|v| v.starts_with("text/html") || v.starts_with("application/json"))
    {
        return Err("链接返回网页或 JSON，请输入模型文件直链".into());
    }
    let name = response
        .headers()
        .get("content-disposition")
        .and_then(|v| v.to_str().ok())
        .and_then(disposition_filename)
        .or_else(|| {
            url.path_segments()?.rfind(|s| !s.is_empty()).map(|s| {
                percent_encoding::percent_decode_str(s)
                    .decode_utf8_lossy()
                    .into_owned()
            })
        })
        .ok_or("无法识别文件名")?;
    let name = name.rsplit(['/', '\\']).next().unwrap_or("").to_owned();
    if !is_weight(&name) {
        return Err("直链未提供可识别的模型文件名".into());
    }
    Ok(ModelFile {
        source: Source::Direct,
        model: name.clone(),
        repository: String::new(),
        path: name,
        size: if response.status() == reqwest::StatusCode::PARTIAL_CONTENT {
            response
                .headers()
                .get("content-range")
                .and_then(|v| v.to_str().ok())
                .and_then(|v| v.rsplit('/').next()?.parse().ok())
        } else {
            response.content_length()
        },
        sha256: None,
        downloads: 0,
        url: url.into(),
        relevance: 0,
        target_subdir: None,
    })
}

fn civitai_link(input: &str) -> Option<(Url, bool)> {
    let url = Url::parse(input).ok()?;
    let host = url.host_str()?;
    if !matches!(
        host,
        "civitai.com" | "civitai.red" | "www.civitai.com" | "www.civitai.red"
    ) || !matches!(url.scheme(), "http" | "https")
    {
        return None;
    }
    let parts: Vec<_> = url.path_segments()?.collect();
    if parts.len() < 2 || parts[0] != "models" || !parts[1].bytes().all(|b| b.is_ascii_digit()) {
        return None;
    }
    let version = url
        .query_pairs()
        .find(|(k, _)| k == "modelVersionId")
        .map(|(_, v)| v.into_owned())
        .filter(|v| v.bytes().all(|b| b.is_ascii_digit()) && !v.is_empty());
    let base = if host.ends_with(".red") {
        "https://civitai.red/"
    } else {
        "https://civitai.com/"
    };
    let mut endpoint = Url::parse(base).ok()?;
    endpoint.set_path(&format!(
        "api/v1/{}/{}",
        if version.is_some() {
            "model-versions"
        } else {
            "models"
        },
        version.as_deref().unwrap_or(parts[1])
    ));
    Some((endpoint, version.is_some()))
}

impl Drop for SearchHandle {
    fn drop(&mut self) {
        if let Some(cancel) = self.cancel.take() {
            let _ = cancel.send(());
        }
    }
}

pub fn start_search(query: String) -> SearchHandle {
    start_search_authenticated(query, Credentials::default())
}

pub fn start_search_authenticated(query: String, credentials: Credentials) -> SearchHandle {
    let (tx, results) = mpsc::channel();
    let (cancel, cancelled) = oneshot::channel();
    std::thread::spawn(move || {
        let runtime = tokio::runtime::Builder::new_multi_thread()
            .enable_all()
            .build();
        match runtime {
            Ok(runtime) => runtime.block_on(async {
                tokio::select! {
                    _ = run_search(query, tx, credentials) => {}
                    _ = cancelled => {}
                }
            }),
            Err(error) => {
                for source in Source::ALL {
                    let _ = tx.send(SearchResult {
                        source,
                        files: vec![],
                        warning: Some(format!("无法启动搜索任务：{error}")),
                    });
                }
            }
        }
    });
    SearchHandle {
        results,
        cancel: Some(cancel),
    }
}

pub fn start_repository(input: String, sources: Vec<Source>) -> SearchHandle {
    start_repository_authenticated(input, sources, Credentials::default())
}

pub fn start_repository_authenticated(
    input: String,
    sources: Vec<Source>,
    credentials: Credentials,
) -> SearchHandle {
    let (tx, results) = mpsc::channel();
    let (cancel, cancelled) = oneshot::channel();
    std::thread::spawn(move || {
        let runtime = tokio::runtime::Builder::new_multi_thread()
            .enable_all()
            .build();
        let Ok(runtime) = runtime else {
            let error = runtime.err().unwrap().to_string();
            for source in sources {
                let _ = tx.send(SearchResult {
                    source,
                    files: Vec::new(),
                    warning: Some(format!("无法启动搜索任务：{error}")),
                });
            }
            return;
        };

        runtime.block_on(async move {
            if sources.is_empty() {
                let _ = tx.send(SearchResult {
                    source: Source::ModelScope,
                    files: Vec::new(),
                    warning: Some("请至少启用 Hugging Face 或魔塔平台".into()),
                });
                return;
            }
            let client = match Client::builder()
                .timeout(Duration::from_secs(60))
                .user_agent(crate::USER_AGENT)
                .build()
            {
                Ok(client) => client,
                Err(error) => {
                    for source in sources {
                        let _ = tx.send(SearchResult {
                            source,
                            files: Vec::new(),
                            warning: Some(format!("无法创建 HTTP 客户端：{error}")),
                        });
                    }
                    return;
                }
            };
            let mut tasks = JoinSet::new();
            for source in sources {
                let client = client.clone();
                let repo = Repository {
                    name: input.rsplit('/').next().unwrap_or(&input).to_owned(),
                    id: input.clone(),
                    revision: if source == Source::HuggingFace {
                        "main"
                    } else {
                        "master"
                    }
                    .into(),
                    downloads: 0,
                };
                let credentials = credentials.clone();
                tasks.spawn(async move {
                    let result = list_files_pages_authenticated(
                        &client,
                        source,
                        &repo,
                        1000,
                        credentials.token(source),
                    )
                    .await;
                    (source, result)
                });
            }
            let mut cancelled = cancelled;
            while !tasks.is_empty() {
                tokio::select! {
                    result = tasks.join_next() => {
                        let Some(Ok((source, result))) = result else { continue };
                        let (files, warning) = match result {
                            Ok(mut files) => {
                                for file in &mut files {
                                    file.relevance = 100;
                                }
                                (files, None)
                            }
                            Err(error) => (Vec::new(), Some(error)),
                        };
                        let _ = tx.send(SearchResult { source, files, warning });
                    }
                    _ = &mut cancelled => return,
                }
            }
        });
    });
    SearchHandle {
        results,
        cancel: Some(cancel),
    }
}

async fn run_search(query: String, tx: Sender<SearchResult>, credentials: Credentials) {
    let client = match Client::builder()
        .timeout(Duration::from_secs(25))
        .user_agent(crate::USER_AGENT)
        .build()
    {
        Ok(client) => client,
        Err(error) => {
            for source in Source::ALL {
                let _ = tx.send(SearchResult {
                    source,
                    files: vec![],
                    warning: Some(error.to_string()),
                });
            }
            return;
        }
    };
    let mut tasks = JoinSet::new();
    for source in Source::ALL {
        let client = client.clone();
        let query = query.clone();
        let credentials = credentials.clone();
        tasks.spawn(async move {
            search_source_authenticated(&client, source, &query, &credentials).await
        });
    }
    while let Some(result) = tasks.join_next().await {
        if let Ok(result) = result {
            if tx.send(result).is_err() {
                break;
            }
        }
    }
}

async fn json(response: reqwest::Response) -> Result<Value, String> {
    response
        .error_for_status()
        .map_err(|e| e.without_url().to_string())?
        .json()
        .await
        .map_err(|e| e.to_string())
}

#[cfg(test)]
async fn search_source(client: &Client, source: Source, query: &str) -> SearchResult {
    search_source_authenticated(client, source, query, &Credentials::default()).await
}

async fn search_source_authenticated(
    client: &Client,
    source: Source,
    query: &str,
    credentials: &Credentials,
) -> SearchResult {
    let repo_query = repository_query(query);
    let result = match source {
        Source::HuggingFace => {
            search_hf(client, query, &repo_query, credentials.token(source)).await
        }
        Source::ModelScope => search_ms(client, &repo_query, credentials.token(source)).await,
        Source::Civitai => search_civitai(client, &repo_query, credentials.token(source)).await,
        Source::Direct => unreachable!(),
    };
    match result {
        Ok((mut files, failures)) => {
            rank_files(&mut files, query);
            SearchResult {
                source,
                files,
                warning: (failures > 0).then(|| format!("{failures} 个仓库的文件清单加载失败")),
            }
        }
        Err(error) => SearchResult {
            source,
            files: vec![],
            warning: Some(error),
        },
    }
}

#[derive(Clone, Debug)]
struct Repository {
    name: String,
    id: String,
    revision: String,
    downloads: u64,
}

fn string(value: &Value, keys: &[&str]) -> Option<String> {
    keys.iter()
        .find_map(|key| value.get(key)?.as_str().map(str::to_owned))
}

fn number(value: &Value, keys: &[&str]) -> u64 {
    keys.iter()
        .find_map(|key| value.get(key)?.as_u64())
        .unwrap_or(0)
}

fn array_at<'a>(value: &'a Value, paths: &[&str]) -> &'a [Value] {
    paths
        .iter()
        .find_map(|path| value.pointer(path)?.as_array())
        .map(Vec::as_slice)
        .unwrap_or(&[])
}

fn hf_repositories(value: &Value) -> Vec<Repository> {
    array_at(value, &[""])
        .iter()
        .filter_map(|item| {
            let id = string(item, &["id", "modelId"])?;
            Some(Repository {
                name: id.rsplit('/').next()?.to_owned(),
                id,
                revision: "main".into(),
                downloads: number(item, &["downloads"]),
            })
        })
        .collect()
}

fn ms_repositories(value: &Value) -> Vec<Repository> {
    array_at(
        value,
        &[
            "/Data/Model/Models",
            "/Data/Models",
            "/Data/ModelList",
            "/Data/ModelsList",
            "/data/models",
            "/Data",
            "",
        ],
    )
    .iter()
    .filter_map(|item| {
        if let Some(id) = string(item, &["id"]) {
            let name = string(item, &["display_name"])
                .filter(|s| !s.is_empty())
                .unwrap_or_else(|| id.rsplit('/').next().unwrap_or(&id).to_owned());
            return Some(Repository {
                name,
                id,
                revision: "master".into(),
                downloads: number(item, &["downloads"]),
            });
        }
        let name = string(item, &["Name", "name"])?;
        let path = string(item, &["Path", "path"])?;
        let id = if path.contains('/') {
            path
        } else {
            format!("{path}/{name}")
        };
        Some(Repository {
            name: string(item, &["ChineseName", "Name", "name"])
                .filter(|s| !s.is_empty())
                .unwrap_or(name),
            id,
            revision: string(item, &["Revision", "revision"])
                .filter(|s| !s.is_empty())
                .unwrap_or_else(|| "master".into()),
            downloads: number(item, &["Downloads", "downloads"]),
        })
    })
    .collect()
}

async fn search_hf(
    client: &Client,
    query: &str,
    repo_query: &str,
    token: Option<&str>,
) -> Result<(Vec<ModelFile>, usize), String> {
    let mut request = client.get("https://huggingface.co/api/models").query(&[
        ("search", repo_query),
        ("limit", "20"),
        ("sort", "downloads"),
        ("direction", "-1"),
    ]);
    if let Some(token) = token {
        request = request.bearer_auth(token);
    }
    let response = request
        .send()
        .await
        .map_err(|e| e.without_url().to_string())?;
    let mut repos = hf_repositories(&json(response).await?);
    if weight_filename(query).is_some() {
        for repo in discover_hf_repos_by_filename(client, query, token).await {
            if !repos
                .iter()
                .any(|existing| existing.id.eq_ignore_ascii_case(&repo.id))
            {
                repos.push(repo);
            }
        }
    }
    repos.truncate(20);
    list_repositories(client, Source::HuggingFace, repos, token).await
}

/// 通过必应 RSS 搜索精确文件名，发现包含该文件的 Hugging Face 仓库。
async fn discover_hf_repos_by_filename(
    client: &Client,
    filename: &str,
    token: Option<&str>,
) -> Vec<Repository> {
    let query = format!("\"{}\" site:huggingface.co", filename.trim());
    let request = client
        .get("https://www.bing.com/search")
        .query(&[("format", "rss"), ("q", query.as_str()), ("setlang", "en")])
        .timeout(Duration::from_secs(8));
    let Ok(response) = request.send().await else {
        return Vec::new();
    };
    if !response.status().is_success() {
        return Vec::new();
    }
    let Ok(body) = response.text().await else {
        return Vec::new();
    };
    let ids = parse_bing_rss_hf_repos(&body);
    let mut tasks = JoinSet::new();
    for id in ids.into_iter().take(8) {
        let client = client.clone();
        let token = token.map(str::to_owned);
        tasks.spawn(async move { fetch_hf_repository(&client, &id, token.as_deref()).await });
    }
    let mut repos = Vec::new();
    while let Some(result) = tasks.join_next().await {
        if let Ok(Some(repo)) = result {
            repos.push(repo);
        }
    }
    repos
}

async fn fetch_hf_repository(client: &Client, id: &str, token: Option<&str>) -> Option<Repository> {
    let url = format!("https://huggingface.co/api/models/{id}");
    let mut request = client.get(url);
    if let Some(token) = token {
        request = request.bearer_auth(token);
    }
    let response = request.send().await.ok()?;
    if !response.status().is_success() {
        return None;
    }
    let value: Value = response.json().await.ok()?;
    let model_id = value.get("id").and_then(Value::as_str)?.to_owned();
    Some(Repository {
        name: model_id.rsplit('/').next().unwrap_or(&model_id).to_owned(),
        id: model_id,
        revision: "main".into(),
        downloads: number(&value, &["downloads"]),
    })
}

async fn search_ms(
    client: &Client,
    query: &str,
    token: Option<&str>,
) -> Result<(Vec<ModelFile>, usize), String> {
    let mut request = client
        .get("https://modelscope.cn/openapi/v1/models")
        .query(&[
            ("search", query),
            ("page_size", "20"),
            ("page_number", "1"),
            ("sort", "downloads"),
        ]);
    if let Some(token) = token {
        request = request.bearer_auth(token);
    }
    let response = request
        .send()
        .await
        .map_err(|e| e.without_url().to_string())?;
    let repos = ms_repositories(&json(response).await?);
    list_repositories(client, Source::ModelScope, repos, token).await
}

async fn list_repositories(
    client: &Client,
    source: Source,
    repos: Vec<Repository>,
    token: Option<&str>,
) -> Result<(Vec<ModelFile>, usize), String> {
    let limit = Arc::new(Semaphore::new(5));
    let mut tasks = JoinSet::new();
    let token = token.map(str::to_owned);
    for repo in repos.into_iter().take(20) {
        let client = client.clone();
        let limit = limit.clone();
        let token = token.clone();
        tasks.spawn(async move {
            let _permit = limit.acquire_owned().await.map_err(|e| e.to_string())?;
            list_files_pages_authenticated(&client, source, &repo, 5, token.as_deref()).await
        });
    }
    let mut files = Vec::new();
    let mut failures = 0;
    while let Some(result) = tasks.join_next().await {
        match result {
            Ok(Ok(mut found)) => files.append(&mut found),
            _ => failures += 1,
        }
    }
    Ok((files, failures))
}

async fn list_files_pages_authenticated(
    client: &Client,
    source: Source,
    repo: &Repository,
    max_pages: usize,
    token: Option<&str>,
) -> Result<Vec<ModelFile>, String> {
    if source == Source::ModelScope && max_pages > 5 {
        return list_modelscope_tree(client, repo, token).await;
    }
    let mut url = match source {
        Source::HuggingFace => Url::parse("https://huggingface.co/api/models/"),
        Source::ModelScope => Url::parse("https://www.modelscope.cn/api/v1/models/"),
        Source::Civitai | Source::Direct => unreachable!(),
    }
    .map_err(|e| e.to_string())?;
    {
        let mut segments = url.path_segments_mut().map_err(|_| "无法构建仓库地址")?;
        segments.pop_if_empty().extend(repo.id.split('/'));
        match source {
            Source::HuggingFace => {
                segments.extend(["tree", "main"]);
            }
            Source::ModelScope => {
                segments.extend(["repo", "files"]);
            }
            Source::Civitai | Source::Direct => unreachable!(),
        }
    }
    match source {
        Source::HuggingFace => {
            url.query_pairs_mut().append_pair("recursive", "true");
        }
        Source::ModelScope => {
            url.query_pairs_mut()
                .append_pair("Revision", &repo.revision)
                .append_pair("Recursive", "true");
        }
        Source::Civitai | Source::Direct => unreachable!(),
    }
    let mut files = Vec::new();
    let mut visited = std::collections::HashSet::new();
    let mut paths = std::collections::HashSet::new();
    for page in 0..max_pages {
        if !visited.insert(url.to_string()) {
            return Err("仓库分页出现重复地址".into());
        }
        let mut request = client.get(url.clone());
        if let Some(token) = token {
            request = request.bearer_auth(token);
        }
        let response = request.send().await.map_err(|e| e.to_string())?;
        let next = response
            .headers()
            .get(reqwest::header::LINK)
            .and_then(|h| h.to_str().ok())
            .and_then(next_link);
        let body = json(response).await?;
        let entries = match source {
            Source::HuggingFace => array_at(&body, &[""]),
            Source::ModelScope => {
                array_at(&body, &["/Data/Files", "/Data/FileList", "/data/files", ""])
            }
            Source::Civitai | Source::Direct => unreachable!(),
        };
        for entry in entries {
            let file = if max_pages > 5 {
                repository_entry(source, repo, entry)
            } else {
                repository_file(source, repo, entry)
            };
            if let Some(file) = file {
                if paths.insert(file.path.clone()) {
                    files.push(file);
                }
            }
        }
        match next.and_then(|link| url.join(&link).ok()) {
            Some(next) if next.origin() == url.origin() && next != url => {
                if page + 1 == max_pages && max_pages > 5 {
                    return Err("仓库分页超过读取上限".into());
                }
                url = next;
            }
            _ => break,
        }
    }
    Ok(files)
}

async fn list_modelscope_tree(
    client: &Client,
    repo: &Repository,
    token: Option<&str>,
) -> Result<Vec<ModelFile>, String> {
    use std::collections::{HashSet, VecDeque};
    let mut base =
        Url::parse("https://www.modelscope.cn/api/v1/models/").map_err(|e| e.to_string())?;
    base.path_segments_mut()
        .map_err(|_| "无法构建仓库地址")?
        .pop_if_empty()
        .extend(repo.id.split('/'))
        .extend(["repo", "files"]);
    let mut directories = VecDeque::from([String::new()]);
    let mut visited = HashSet::new();
    let mut paths = HashSet::new();
    let mut files = Vec::new();
    let mut requests = 0usize;
    while let Some(directory) = directories.pop_front() {
        if !visited.insert(directory.clone()) {
            continue;
        }
        let mut recursive = true;
        loop {
            requests += 1;
            if requests > 5000 {
                return Err("魔塔仓库目录请求超过上限".into());
            }
            let mut url = base.clone();
            url.query_pairs_mut()
                .append_pair("Revision", &repo.revision)
                .append_pair("Recursive", if recursive { "true" } else { "false" });
            if !directory.is_empty() {
                url.query_pairs_mut().append_pair("Root", &directory);
            }
            let mut request = client.get(url);
            if let Some(token) = token {
                request = request.bearer_auth(token);
            }
            let response = request.send().await.map_err(|e| e.to_string())?;
            let body = json(response).await?;
            let entries = array_at(&body, &["/Data/Files", "/Data/FileList", "/data/files", ""]);
            if recursive && entries.len() >= 3000 {
                recursive = false;
                continue;
            }
            if !recursive && entries.len() >= 3000 {
                return Err("魔塔单层目录超过接口上限，清单不完整".into());
            }
            for entry in entries {
                if !recursive && is_directory_entry(entry) {
                    if let Some(path) = string(entry, &["Path", "path"]) {
                        if path != directory && !path.split('/').any(|p| p == "..") {
                            directories.push_back(path);
                        }
                    }
                } else if let Some(file) = repository_entry(Source::ModelScope, repo, entry) {
                    if paths.insert(file.path.clone()) {
                        files.push(file);
                    }
                }
            }
            break;
        }
    }
    files.sort_by_key(|a| a.path.to_lowercase());
    Ok(files)
}

fn is_directory_entry(entry: &Value) -> bool {
    string(entry, &["type", "Type"]).is_some_and(|kind| {
        matches!(
            kind.to_ascii_lowercase().as_str(),
            "tree" | "directory" | "folder"
        )
    })
}

fn next_link(header: &str) -> Option<String> {
    header.split(',').find_map(|part| {
        if part.contains("rel=\"next\"") || part.contains("rel=next") {
            Some(part.split('<').nth(1)?.split('>').next()?.to_owned())
        } else {
            None
        }
    })
}

fn repository_file(source: Source, repo: &Repository, entry: &Value) -> Option<ModelFile> {
    let file = repository_entry(source, repo, entry)?;
    is_weight(&file.path).then_some(file)
}

fn repository_entry(source: Source, repo: &Repository, entry: &Value) -> Option<ModelFile> {
    if string(entry, &["type", "Type"]).is_some_and(|kind| {
        matches!(
            kind.to_ascii_lowercase().as_str(),
            "tree" | "directory" | "folder"
        )
    }) {
        return None;
    }
    let path = string(entry, &["path", "Path"])?;
    let url = match source {
        Source::HuggingFace => {
            let mut url = Url::parse("https://huggingface.co/").ok()?;
            url.path_segments_mut()
                .ok()?
                .pop_if_empty()
                .extend(repo.id.split('/'))
                .extend(["resolve", &repo.revision])
                .extend(path.split('/'));
            url
        }
        Source::ModelScope => {
            let mut url = Url::parse("https://modelscope.cn/api/v1/models/").ok()?;
            url.path_segments_mut()
                .ok()?
                .pop_if_empty()
                .extend(repo.id.split('/'))
                .push("repo");
            url.query_pairs_mut()
                .append_pair("Revision", &repo.revision)
                .append_pair("FilePath", &path);
            url
        }
        Source::Civitai | Source::Direct => return None,
    };
    Some(ModelFile {
        source,
        model: repo.name.clone(),
        repository: repo.id.clone(),
        path,
        size: entry
            .get("size")
            .or_else(|| entry.get("Size"))
            .and_then(Value::as_u64),
        sha256: hash_value(&entry["lfs"]["oid"])
            .or_else(|| hash_value(&entry["sha256"]))
            .or_else(|| hash_value(&entry["Sha256"])),
        downloads: repo.downloads,
        url: url.into(),
        relevance: 0,
        target_subdir: None,
    })
}

async fn search_civitai(
    client: &Client,
    query: &str,
    token: Option<&str>,
) -> Result<(Vec<ModelFile>, usize), String> {
    let mut request = client.get("https://civitai.com/api/v1/models").query(&[
        ("query", query),
        ("limit", "20"),
        ("sort", "Most Downloaded"),
        ("nsfw", "false"),
    ]);
    if let Some(token) = token {
        request = request.query(&[("token", token)]);
    }
    let response = request
        .send()
        .await
        .map_err(|e| e.without_url().to_string())?;
    Ok((civitai_files(&json(response).await?), 0))
}

fn civitai_files(body: &Value) -> Vec<ModelFile> {
    let mut files = Vec::new();
    for model in array_at(body, &["/items"]) {
        let Some(name) = string(model, &["name"]) else {
            continue;
        };
        let id = number(model, &["id"]).to_string();
        let downloads = number(&model["stats"], &["downloadCount"]);
        for version in array_at(model, &["/modelVersions"]) {
            for file in array_at(version, &["/files"]) {
                let Some(path) = string(file, &["name"]) else {
                    continue;
                };
                let Some(url) = string(file, &["downloadUrl"]) else {
                    continue;
                };
                if !is_weight(&path) || string(file, &["type"]).is_some_and(|t| t != "Model") {
                    continue;
                }
                files.push(ModelFile {
                    source: Source::Civitai,
                    model: name.clone(),
                    repository: id.clone(),
                    path,
                    size: file
                        .get("sizeKB")
                        .and_then(Value::as_f64)
                        .map(|n| (n * 1024.0) as u64),
                    sha256: hash_value(&file["hashes"]["SHA256"]),
                    downloads,
                    url,
                    relevance: 0,
                    target_subdir: None,
                });
            }
        }
    }
    files
}

fn hash_value(value: &Value) -> Option<String> {
    let hash = value.as_str()?;
    (hash.len() == 64 && hash.bytes().all(|b| b.is_ascii_hexdigit()))
        .then(|| hash.to_ascii_lowercase())
}

pub fn is_weight(path: &str) -> bool {
    let extension = path
        .rsplit('/')
        .next()
        .unwrap_or(path)
        .rsplit_once('.')
        .map(|(_, ext)| ext.to_ascii_lowercase());
    matches!(
        extension.as_deref(),
        Some("safetensors" | "gguf" | "ckpt" | "pt" | "pth" | "bin")
    )
}

const WEIGHT_EXTENSIONS: &[&str] = &[
    "safetensors",
    "ckpt",
    "pt",
    "pth",
    "bin",
    "gguf",
    "onnx",
    "sft",
];

/// 判断查询是否形如单个模型文件名（含权重扩展名且不含空白）。
pub fn weight_filename(query: &str) -> Option<&str> {
    let trimmed = query.trim();
    if trimmed.is_empty() || trimmed.chars().any(char::is_whitespace) || trimmed.contains("://") {
        return None;
    }
    let (stem, extension) = trimmed.rsplit_once('.')?;
    if !stem.is_empty() && WEIGHT_EXTENSIONS.contains(&extension.to_ascii_lowercase().as_str()) {
        Some(trimmed)
    } else {
        None
    }
}

fn filename_stem(filename: &str) -> &str {
    filename
        .rsplit_once('.')
        .map(|(stem, _)| stem)
        .filter(|stem| !stem.is_empty())
        .unwrap_or(filename)
}

/// 关键词搜索实际使用的查询：模型文件名去掉扩展名后更容易匹配到同名仓库。
pub fn repository_query(query: &str) -> String {
    match weight_filename(query) {
        Some(filename) => filename_stem(filename).to_owned(),
        None => query.trim().to_owned(),
    }
}

fn decode_url_segment(segment: &str) -> String {
    percent_decode_str(segment).decode_utf8_lossy().into_owned()
}

/// 根据直链或 Hugging Face 文件链接构造下载条目（用于工作流节点标注的模型下载地址）。
pub fn model_file_from_url(input: &str) -> Result<ModelFile, String> {
    let url = Url::parse(input.trim()).map_err(|_| "链接格式无效")?;
    if !matches!(url.scheme(), "http" | "https") {
        return Err("链接需使用 HTTP 或 HTTPS".into());
    }
    let source = source_for_host(url.host_str());
    let segments: Vec<String> = url
        .path_segments()
        .map(|segments| {
            segments
                .filter(|segment| !segment.is_empty())
                .map(decode_url_segment)
                .collect()
        })
        .unwrap_or_default();
    let Some(filename) = segments.last().cloned() else {
        return Err("链接缺少文件名".into());
    };
    if filename.trim().is_empty() {
        return Err("链接缺少文件名".into());
    }
    let (repository, path) = if source == Source::HuggingFace
        && segments.len() >= 5
        && matches!(segments[2].as_str(), "resolve" | "blob")
    {
        (
            format!("{}/{}", segments[0], segments[1]),
            segments[4..].join("/"),
        )
    } else if source == Source::HuggingFace && segments.len() >= 2 {
        (format!("{}/{}", segments[0], segments[1]), filename.clone())
    } else {
        (
            url.host_str().unwrap_or("直链").to_owned(),
            filename.clone(),
        )
    };
    let model = repository
        .rsplit('/')
        .next()
        .unwrap_or(&repository)
        .to_owned();
    Ok(ModelFile {
        source,
        model,
        repository,
        path,
        size: None,
        sha256: None,
        downloads: 0,
        url: url.into(),
        relevance: 100,
        target_subdir: None,
    })
}

/// 从 Hugging Face 链接中提取 `owner/repo`，忽略数据集、文档等非模型页面。
pub fn parse_hf_repo_id(url: &str) -> Option<String> {
    const RESERVED_OWNERS: &[&str] = &[
        "datasets",
        "spaces",
        "models",
        "papers",
        "docs",
        "blog",
        "pricing",
        "join",
        "login",
        "logout",
        "new",
        "settings",
        "search",
        "organizations",
        "tasks",
        "enterprise",
        "support",
        "terms",
        "privacy",
        "security",
        "brand",
        "changelog",
        "mobile",
        "posts",
        "learn",
        "audio",
        "images",
        "video",
    ];
    let parsed = Url::parse(url).ok()?;
    let host = parsed.host_str()?;
    if !matches!(host, "huggingface.co" | "www.huggingface.co") {
        return None;
    }
    let segments: Vec<&str> = parsed
        .path_segments()?
        .filter(|segment| !segment.is_empty())
        .collect();
    if segments.len() < 2 {
        return None;
    }
    let owner = segments[0];
    let repo = segments[1];
    if RESERVED_OWNERS.contains(&owner.to_ascii_lowercase().as_str()) {
        return None;
    }
    let valid = |part: &str| {
        !part.is_empty()
            && part
                .chars()
                .all(|c| c.is_ascii_alphanumeric() || "-_.".contains(c))
    };
    if !valid(owner) || !valid(repo) {
        return None;
    }
    Some(format!("{owner}/{repo}"))
}

/// 解析必应 RSS 搜索结果中的 Hugging Face 仓库链接（去重并保持顺序）。
pub fn parse_bing_rss_hf_repos(xml: &str) -> Vec<String> {
    let mut repos = Vec::new();
    let mut rest = xml;
    while let Some(start) = rest.find("<link>") {
        let after = &rest[start + "<link>".len()..];
        let Some(end) = after.find("</link>") else {
            break;
        };
        let link = after[..end].trim();
        if let Some(id) = parse_hf_repo_id(link) {
            if !repos
                .iter()
                .any(|existing: &String| existing.eq_ignore_ascii_case(&id))
            {
                repos.push(id);
            }
        }
        rest = &after[end + "</link>".len()..];
    }
    repos
}

fn words(text: &str) -> Vec<String> {
    text.split(|c: char| !c.is_alphanumeric())
        .filter(|word| !word.is_empty())
        .map(str::to_lowercase)
        .collect()
}

pub fn relevance(query: &str, model: &str, repository: &str, path: &str) -> u32 {
    let terms = words(query);
    if terms.is_empty() {
        return 0;
    }
    let names = format!("{model} {repository} {path}").to_lowercase();
    let hits = terms
        .iter()
        .filter(|term| names.contains(term.as_str()))
        .count();
    (hits * 100 / terms.len()) as u32
}

pub fn rank_files(files: &mut Vec<ModelFile>, query: &str) {
    for file in files.iter_mut() {
        file.relevance = relevance(query, &file.model, &file.repository, &file.path);
    }
    files.retain(|file| file.relevance > 0 && is_weight(&file.path));
    files.sort_by(|a, b| {
        b.relevance
            .cmp(&a.relevance)
            .then_with(|| b.downloads.cmp(&a.downloads))
            .then_with(|| a.source.cmp(&b.source))
            .then_with(|| {
                let order = a.repository.cmp(&b.repository);
                if order == Ordering::Equal {
                    a.path.cmp(&b.path)
                } else {
                    order
                }
            })
    });
}

#[cfg(test)]
mod tests {
    use super::*;

    #[tokio::test]
    async fn direct_link_falls_back_to_range_when_head_is_unsupported() {
        use std::io::{Read, Write};
        let listener = std::net::TcpListener::bind("127.0.0.1:0").unwrap();
        let address = listener.local_addr().unwrap();
        let server = std::thread::spawn(move || {
            for method in ["HEAD", "GET"] {
                let (mut stream, _) = listener.accept().unwrap();
                let mut buffer = [0u8; 4096];
                let count = stream.read(&mut buffer).unwrap();
                let request = String::from_utf8_lossy(&buffer[..count]);
                assert!(request.starts_with(method));
                if method == "HEAD" {
                    stream.write_all(b"HTTP/1.1 405 Method Not Allowed\r\nContent-Length: 0\r\nConnection: close\r\n\r\n").unwrap();
                } else {
                    assert!(request.to_ascii_lowercase().contains("range: bytes=0-0"));
                    stream.write_all(b"HTTP/1.1 206 Partial Content\r\nContent-Length: 1\r\nContent-Range: bytes 0-0/12345\r\nConnection: close\r\n\r\nx").unwrap();
                }
            }
        });
        let file = direct_file(
            &Client::new(),
            Url::parse(&format!("http://{address}/model.gguf")).unwrap(),
            None,
        )
        .await
        .unwrap();
        assert_eq!(file.size, Some(12345));
        server.join().unwrap();
    }

    #[test]
    fn parses_model_links() {
        assert_eq!(
            disposition_filename("attachment; filename=\"model.gguf\"").as_deref(),
            Some("model.gguf")
        );
        assert_eq!(
            disposition_filename("attachment; filename*=UTF-8''a%20b.gguf").as_deref(),
            Some("a b.gguf")
        );
        assert!(is_directory_entry(
            &serde_json::json!({"Type": "tree", "Path": "weights"})
        ));
        assert!(!is_directory_entry(
            &serde_json::json!({"Type": "blob", "Path": "model.bin"})
        ));
        assert!(bare_repository("org/repo-name"));
        assert!(!bare_repository("two words"));
        assert!(!bare_repository("org/repo/file"));
        let (source, repo, file) =
            model_link("https://huggingface.co/org/repo/blob/main/a%20b.gguf").unwrap();
        assert_eq!(source, Source::HuggingFace);
        assert_eq!(repo.id, "org/repo");
        assert_eq!(file.as_deref(), Some("a b.gguf"));
        let (source, repo, file) =
            model_link("https://modelscope.cn/models/org/repo/file/view/master/a.safetensors")
                .unwrap();
        assert_eq!(source, Source::ModelScope);
        assert_eq!(repo.revision, "master");
        assert_eq!(file.as_deref(), Some("a.safetensors"));
        assert!(model_link("https://example.com/org/repo").is_err());
        let (endpoint, version) =
            civitai_link("https://civitai.com/models/123?modelVersionId=456").unwrap();
        assert!(version);
        assert_eq!(endpoint.path(), "/api/v1/model-versions/456");
    }
    use serde_json::json;

    #[tokio::test]
    #[ignore = "requires access to public model services"]
    async fn live_public_search() {
        let client = Client::builder()
            .timeout(Duration::from_secs(25))
            .build()
            .unwrap();
        let (hf, ms, civitai) = tokio::join!(
            search_source(&client, Source::HuggingFace, "flux"),
            search_source(&client, Source::ModelScope, "flux"),
            search_source(&client, Source::Civitai, "flux"),
        );
        let mut passed = true;
        for result in [hf, ms, civitai] {
            let source = result.source;
            println!(
                "{}: {} files, warning: {:?}",
                source.label(),
                result.files.len(),
                result.warning
            );
            passed &= result.warning.is_none() && !result.files.is_empty();
        }
        assert!(passed, "one or more public sources failed");
    }

    #[test]
    fn repository_match_includes_generic_weight_names() {
        let repos = hf_repositories(&json!([{"id":"org/Flux-Dev","downloads":42}]));
        let file = repository_file(
            Source::HuggingFace,
            &repos[0],
            &json!({"type":"file","path":"model.safetensors","size":123}),
        )
        .unwrap();
        assert_eq!(file.size, Some(123));
        assert!(file
            .url
            .contains("/org/Flux-Dev/resolve/main/model.safetensors"));
        assert_eq!(
            relevance("flux dev", &file.model, &file.repository, &file.path),
            100
        );
        assert!(
            repository_file(Source::HuggingFace, &repos[0], &json!({"path":"README.md"})).is_none()
        );
    }

    #[test]
    fn modelscope_files_and_names_are_preserved() {
        let openapi = ms_repositories(&json!({"success":true,"data":{"models":[
            {"id":"Qwen/Qwen2.5-0.5B-Instruct","display_name":"千问","downloads":123}
        ]}}));
        assert_eq!(openapi[0].id, "Qwen/Qwen2.5-0.5B-Instruct");
        assert_eq!(openapi[0].name, "千问");
        assert_eq!(openapi[0].downloads, 123);
        let repos = ms_repositories(&json!({"Data":{"Models":[
            {"Path":"owner","Name":"Example","ChineseName":"示例","Downloads":10}
        ]}}));
        assert_eq!(repos[0].id, "owner/Example");
        assert_eq!(repos[0].name, "示例");
        let file = repository_file(
            Source::ModelScope,
            &repos[0],
            &json!({"Path":"weights/model.gguf","Size":200}),
        )
        .unwrap();
        assert!(file.url.contains("FilePath=weights%2Fmodel.gguf"));
        assert_eq!(file.size, Some(200));
    }

    #[test]
    fn civitai_returns_only_model_weights() {
        let files = civitai_files(&json!({"items":[{
            "id":1,"name":"Flux","stats":{"downloadCount":20},
            "modelVersions":[{"files":[
                {"name":"flux.safetensors","type":"Model","sizeKB":2.5,"downloadUrl":"https://example.com/model"},
                {"name":"preview.png","type":"Image","downloadUrl":"https://example.com/image"}
            ]}]
        }]}));
        assert_eq!(files.len(), 1);
        assert_eq!(files[0].size, Some(2560));
        assert_eq!(files[0].downloads, 20);
    }

    #[test]
    fn ranking_filters_auxiliary_files_and_breaks_ties_by_downloads() {
        let make = |path: &str, model: &str, downloads| ModelFile {
            source: Source::HuggingFace,
            model: model.into(),
            repository: model.into(),
            path: path.into(),
            size: None,
            sha256: None,
            downloads,
            url: String::new(),
            relevance: 0,
            target_subdir: None,
        };
        let mut files = vec![
            make("model.gguf", "flux", 1),
            make("model.gguf", "flux", 9),
            make("flux.json", "flux", 99),
            make("other.bin", "other", 100),
        ];
        rank_files(&mut files, "flux");
        assert_eq!(files.len(), 2);
        assert_eq!(files[0].downloads, 9);
        assert_eq!(relevance("", "flux", "flux", "flux"), 0);
    }

    #[test]
    fn pagination_extracts_next_link() {
        assert_eq!(
            next_link(
                "<https://example.com/2>; rel=\"next\", <https://example.com/3>; rel=\"last\""
            ),
            Some("https://example.com/2".into())
        );
        assert_eq!(next_link("<https://example.com/3>; rel=\"last\""), None);
    }

    #[tokio::test]
    #[ignore = "requires access to public model services"]
    async fn live_filename_search_finds_hf_repo() {
        let client = Client::builder()
            .timeout(Duration::from_secs(25))
            .build()
            .unwrap();
        let result = search_source(
            &client,
            Source::HuggingFace,
            "realism_engine_krea2_v2.safetensors",
        )
        .await;
        println!(
            "{} files, warning: {:?}",
            result.files.len(),
            result.warning
        );
        assert!(result
            .files
            .iter()
            .any(|file| file.path.ends_with("realism_engine_krea2_v2.safetensors")));
        assert!(result
            .files
            .iter()
            .any(|file| file.repository.to_ascii_lowercase().contains("kr3a")));
    }

    #[test]
    fn filename_queries_search_repositories_by_stem() {
        assert_eq!(
            weight_filename("realism_engine_krea2_v2.safetensors"),
            Some("realism_engine_krea2_v2.safetensors")
        );
        assert_eq!(
            repository_query("realism_engine_krea2_v2.safetensors"),
            "realism_engine_krea2_v2"
        );
        assert_eq!(repository_query("flux lora"), "flux lora");
        assert_eq!(weight_filename("flux lora"), None);
        assert_eq!(weight_filename("model.txt"), None);
        assert_eq!(weight_filename("https://example.com/a.gguf"), None);
    }

    #[test]
    fn builds_model_files_from_direct_and_huggingface_urls() {
        let hf = model_file_from_url(
            "https://huggingface.co/Comfy-Org/Krea-2/resolve/main/diffusion_models/krea2_turbo_fp8_scaled.safetensors",
        )
        .unwrap();
        assert_eq!(hf.source, Source::HuggingFace);
        assert_eq!(hf.repository, "Comfy-Org/Krea-2");
        assert_eq!(hf.model, "Krea-2");
        assert_eq!(
            hf.path,
            "diffusion_models/krea2_turbo_fp8_scaled.safetensors"
        );
        let direct = model_file_from_url("https://example.com/files/a%20b.safetensors").unwrap();
        assert_eq!(direct.source, Source::Direct);
        assert_eq!(direct.repository, "example.com");
        assert_eq!(direct.path, "a b.safetensors");
        assert!(model_file_from_url("ftp://example.com/a.safetensors").is_err());
        assert!(model_file_from_url("https://example.com/").is_err());
        assert!(model_file_from_url("not a url").is_err());
    }

    #[test]
    fn parses_huggingface_repo_links_from_bing_rss() {
        let rss = r#"<rss><channel>
            <link>http://www.bing.com:80/search?q=test</link>
            <item><link>https://huggingface.co/Kutches/Kr3a/blob/main/realism_engine_krea2_v2.safetensors</link></item>
            <item><link>https://huggingface.co/Kutches/Kr3a/tree/main</link></item>
            <item><link>https://huggingface.co/Buattensorart2/dari_civitai/blob/main/krea2/realism_engine_krea2_v2.safetensors</link></item>
            <item><link>https://huggingface.co/datasets/foo/bar</link></item>
            <item><link>https://huggingface.co/docs/transformers/index</link></item>
            <item><link>https://civitai.red/models/1</link></item>
            <item><link>https://huggingface.co/uzumix/realism_engine_krea2_v2</link></item>
        </channel></rss>"#;
        assert_eq!(
            parse_bing_rss_hf_repos(rss),
            vec![
                "Kutches/Kr3a".to_owned(),
                "Buattensorart2/dari_civitai".to_owned(),
                "uzumix/realism_engine_krea2_v2".to_owned(),
            ]
        );
        assert_eq!(
            parse_hf_repo_id("https://huggingface.co/owner/repo/resolve/main/a.safetensors"),
            Some("owner/repo".into())
        );
        assert_eq!(parse_hf_repo_id("https://example.com/owner/repo"), None);
    }
}
