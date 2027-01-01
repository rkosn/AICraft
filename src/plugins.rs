use std::path::{Path, PathBuf};
use std::sync::mpsc;
use std::sync::{
    atomic::{AtomicBool, Ordering},
    Arc,
};
use std::time::SystemTime;

#[derive(Clone, Debug)]
pub struct Repository {
    pub name: String,
    pub url: String,
    pub description: String,
}

pub enum ResultEvent {
    Search(Vec<Repository>, Vec<String>),
    Operation(Result<String, String>),
    Progress(String),
    Output(String),
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum OutcomeKind {
    Success,
    Failed,
    Cancelled,
}

/// 最近一次插件操作的结果，供日志区和结果弹窗使用。
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct OperationOutcome {
    pub kind: OutcomeKind,
    pub message: String,
}

pub fn progress_percent(message: &str) -> Option<u8> {
    message
        .match_indices('%')
        .filter_map(|(index, _)| {
            let digits: String = message[..index]
                .chars()
                .rev()
                .take_while(|c| c.is_ascii_digit())
                .collect();
            let number: String = digits.chars().rev().collect();
            number.parse::<u8>().ok().filter(|n| *n <= 100)
        })
        .next_back()
}

pub struct Manager {
    pub query: String,
    pub results: Vec<Repository>,
    pub message: Option<String>,
    pub busy: bool,
    /// 是否正在执行插件仓库搜索（搜索不属于插件安装任务，不显示任务日志）。
    pub searching: bool,
    pub progress: Option<String>,
    pub output: std::collections::VecDeque<String>,
    pub outcome: Option<OperationOutcome>,
    pub git_proxy: Option<String>,
    cancel: Option<Arc<AtomicBool>>,
    tx: mpsc::Sender<ResultEvent>,
    rx: mpsc::Receiver<ResultEvent>,
}

impl Default for Manager {
    fn default() -> Self {
        let (tx, rx) = mpsc::channel();
        Self {
            query: String::new(),
            results: Vec::new(),
            message: None,
            busy: false,
            searching: false,
            progress: None,
            output: std::collections::VecDeque::new(),
            outcome: None,
            git_proxy: None,
            cancel: None,
            tx,
            rx,
        }
    }
}

fn repository_url(input: &str) -> Result<(String, String), String> {
    let input = input.trim();
    let input = input.strip_prefix("git clone ").unwrap_or(input).trim();
    let url = reqwest::Url::parse(input).map_err(|_| "仓库地址无效")?;
    if url.scheme() != "https"
        || !matches!(url.host_str(), Some("github.com" | "gitlab.com"))
        || !url.username().is_empty()
        || url.password().is_some()
        || url.query().is_some()
        || url.fragment().is_some()
    {
        return Err("请输入 GitHub 或 GitLab 的 HTTPS 仓库地址".into());
    }
    let segments: Vec<_> = url
        .path_segments()
        .into_iter()
        .flatten()
        .filter(|s| !s.is_empty())
        .collect();
    if segments.len() < 2
        || segments
            .iter()
            .any(|s| *s == "." || *s == ".." || s.contains('%'))
    {
        return Err("仓库路径无效".into());
    }
    let name = segments.last().unwrap().trim_end_matches(".git");
    if name.is_empty()
        || !name
            .chars()
            .all(|c| c.is_ascii_alphanumeric() || "-_.".contains(c))
    {
        return Err("插件名称无效".into());
    }
    Ok((url.to_string(), name.to_owned()))
}

impl Manager {
    pub fn poll(&mut self, ctx: &eframe::egui::Context) -> bool {
        let mut refresh = false;
        for event in self.rx.try_iter() {
            match event {
                ResultEvent::Progress(message) => self.progress = Some(message),
                ResultEvent::Output(line) => {
                    self.output.push_back(line);
                    while self.output.iter().map(String::len).sum::<usize>() > 16 * 1024 {
                        self.output.pop_front();
                    }
                }
                ResultEvent::Search(results, errors) => {
                    self.busy = false;
                    self.searching = false;
                    self.results = results;
                    self.message = Some(if errors.is_empty() {
                        format!("找到 {} 个仓库", self.results.len())
                    } else {
                        errors.join("；")
                    });
                }
                ResultEvent::Operation(result) => {
                    let outcome = match result {
                        Ok(message) => OperationOutcome {
                            kind: OutcomeKind::Success,
                            message,
                        },
                        Err(error) if error == "已取消" || error.ends_with("已取消") => {
                            OperationOutcome {
                                kind: OutcomeKind::Cancelled,
                                message: error,
                            }
                        }
                        Err(error) => OperationOutcome {
                            kind: OutcomeKind::Failed,
                            message: error,
                        },
                    };
                    crate::settings::log(match outcome.kind {
                        OutcomeKind::Success => "插件操作完成",
                        OutcomeKind::Cancelled => "插件操作已取消",
                        OutcomeKind::Failed => "插件操作失败",
                    });
                    self.busy = false;
                    self.searching = false;
                    self.cancel = None;
                    self.progress = None;
                    self.message = Some(match outcome.kind {
                        OutcomeKind::Success => outcome.message.clone(),
                        OutcomeKind::Cancelled => "已取消".into(),
                        OutcomeKind::Failed => format!("操作失败：{}", outcome.message),
                    });
                    self.outcome = Some(outcome);
                    refresh = true;
                }
            }
        }
        if self.busy {
            ctx.request_repaint_after(std::time::Duration::from_millis(200));
        }
        refresh
    }

    pub fn cancel_git(&mut self) {
        if let Some(cancel) = &self.cancel {
            cancel.store(true, Ordering::Relaxed);
            self.progress = Some("正在取消…".into());
        }
    }

    pub fn can_cancel(&self) -> bool {
        self.cancel.is_some()
    }

    pub fn search(&mut self) {
        if self.busy || self.query.trim().is_empty() {
            return;
        }
        self.outcome = None;
        self.output.clear();
        let query = self.query.trim().to_owned();
        if query.starts_with("https://") || query.starts_with("git clone ") {
            match repository_url(&query) {
                Ok((url, name)) => {
                    self.results = vec![Repository {
                        name,
                        url,
                        description: "手动输入的仓库".into(),
                    }];
                    self.message = None;
                }
                Err(error) => self.message = Some(error),
            }
            return;
        }
        self.busy = true;
        self.searching = true;
        self.message = Some("正在搜索插件…".into());
        let tx = self.tx.clone();
        std::thread::spawn(move || {
            let result = tokio::runtime::Builder::new_current_thread()
                .enable_all()
                .build()
                .map_err(|e| e.to_string())
                .map(|rt| rt.block_on(search_repositories(&query)));
            let (repos, errors) = result.unwrap_or_else(|e| (vec![], vec![e]));
            let _ = tx.send(ResultEvent::Search(repos, errors));
        });
    }

    pub fn install(&mut self, root: &Path, url: &str, auto_python: Option<&Path>) {
        if self.busy {
            return;
        }
        self.outcome = None;
        crate::settings::log("开始安装 ComfyUI 插件");
        let result = (|| {
            let python = auto_python
                .map(|path| {
                    if !path.is_file() {
                        return Err("请先配置有效的 ComfyUI Python 路径".to_owned());
                    }
                    path.canonicalize().map_err(|e| e.to_string())
                })
                .transpose()?;
            let (url, name) = repository_url(url)?;
            let comfy = comfy_directory(root).ok_or("未找到 ComfyUI 的 main.py")?;
            let dest = comfy.join("custom_nodes").join(name);
            if dest.exists() {
                return Err("插件目录已存在".to_owned());
            }
            std::fs::create_dir_all(dest.parent().unwrap()).map_err(|e| e.to_string())?;
            Ok((url, dest, python))
        })();
        match result {
            Ok((url, dest, python)) => self.run_git(
                vec![
                    "clone".into(),
                    "--depth".into(),
                    "1".into(),
                    "--progress".into(),
                    "--".into(),
                    url,
                    dest.to_string_lossy().into_owned(),
                ],
                python.map(|python| (dest, python)),
            ),
            Err(error) => self.message = Some(error),
        }
    }

    pub fn update(&mut self, plugin: &Plugin) {
        if self.busy || !plugin.git {
            return;
        }
        crate::settings::log(&format!("更新插件：{}", plugin.name));
        self.run_git(
            vec![
                "-C".into(),
                plugin.path.to_string_lossy().into_owned(),
                "pull".into(),
                "--ff-only".into(),
            ],
            None,
        );
    }

    pub fn install_dependencies(&mut self, python: &Path, plugin: &Plugin) {
        if self.busy {
            return;
        }
        self.outcome = None;
        crate::settings::log(&format!("请求安装插件依赖：{}", plugin.name));
        if !python.is_file() {
            self.message = Some("请在设置中填写有效的 ComfyUI Python 路径".into());
            return;
        }
        let Some(requirements) = plugin
            .requirements
            .iter()
            .find(|p| p.file_name().is_some_and(|name| name == "requirements.txt"))
        else {
            self.message = Some("未找到 requirements.txt".into());
            return;
        };
        let requirements = match requirements.canonicalize() {
            Ok(path) => path,
            Err(error) => {
                self.message = Some(error.to_string());
                return;
            }
        };
        let python = match python.canonicalize() {
            Ok(path) => path,
            Err(error) => {
                self.message = Some(error.to_string());
                return;
            }
        };
        let directory = plugin.path.clone();
        self.busy = true;
        self.searching = false;
        self.output.clear();
        let cancel = Arc::new(AtomicBool::new(false));
        self.cancel = Some(cancel.clone());
        self.message = Some("正在安装 Python 依赖…".into());
        let tx = self.tx.clone();
        std::thread::spawn(move || {
            let result = install_requirements(&python, &directory, &requirements, &cancel, &tx)
                .map(|summary| format!("Python 依赖安装完成：{summary}"));
            let _ = tx.send(ResultEvent::Operation(result));
        });
    }

    pub fn uninstall(&mut self, root: &Path, path: &Path) {
        if self.busy {
            return;
        }
        self.outcome = None;
        let target = match plugin_directory(root, path) {
            Ok(target) => target,
            Err(error) => {
                self.message = Some(error);
                return;
            }
        };
        crate::settings::log(&format!("卸载插件：{}", target.display()));
        self.busy = true;
        self.searching = false;
        self.output.clear();
        self.message = Some("正在卸载插件…".into());
        let tx = self.tx.clone();
        std::thread::spawn(move || {
            let result = std::fs::remove_dir_all(target)
                .map(|()| "插件已卸载".into())
                .map_err(|e| e.to_string());
            let _ = tx.send(ResultEvent::Operation(result));
        });
    }

    fn run_git(&mut self, args: Vec<String>, auto_dependencies: Option<(PathBuf, PathBuf)>) {
        let is_clone = args.first().is_some_and(|a| a == "clone");
        self.busy = true;
        self.searching = false;
        self.outcome = None;
        self.output.clear();
        let cancel = Arc::new(AtomicBool::new(false));
        self.cancel = Some(cancel.clone());
        self.message = Some("正在执行 Git 操作…".into());
        let tx = self.tx.clone();
        let proxy = self.git_proxy.clone();
        std::thread::spawn(move || {
            let destination = if args.first().is_some_and(|a| a == "clone") {
                args.last().map(PathBuf::from)
            } else {
                None
            };
            let git_result = run_git_process_with_proxy(&args, &cancel, &tx, proxy.as_deref());
            if cancel.load(Ordering::Relaxed) && git_result.is_err() {
                if let Some(directory) = destination {
                    let _ = std::fs::remove_dir_all(directory);
                }
                let _ = tx.send(ResultEvent::Operation(Err("已取消".into())));
                return;
            }
            let result = git_result.and_then(|()| {
                if let Some((directory, python)) = auto_dependencies {
                    let requirements = directory.join("requirements.txt");
                    if requirements.is_file() {
                        let summary =
                            install_requirements(&python, &directory, &requirements, &cancel, &tx)
                                .map_err(|e| {
                                    if e == "已取消" {
                                        "插件已安装，依赖安装已取消".into()
                                    } else {
                                        format!("插件已安装，依赖安装失败：{e}")
                                    }
                                })?;
                        return Ok(format!("插件及 Python 依赖安装完成：{summary}"));
                    }
                }
                Ok(if is_clone {
                    "插件下载成功".into()
                } else {
                    "插件更新成功".into()
                })
            });
            let _ = tx.send(ResultEvent::Operation(result));
        });
    }
}

#[cfg(test)]
fn run_git_process(
    args: &[String],
    cancel: &AtomicBool,
    tx: &mpsc::Sender<ResultEvent>,
) -> Result<(), String> {
    run_git_process_with_proxy(args, cancel, tx, None)
}

fn run_git_process_with_proxy(
    args: &[String],
    cancel: &AtomicBool,
    tx: &mpsc::Sender<ResultEvent>,
    proxy: Option<&str>,
) -> Result<(), String> {
    use std::io::Read;
    let mut command = std::process::Command::new("git");
    command
        .args(args)
        .stdout(std::process::Stdio::null())
        .stderr(std::process::Stdio::piped());
    if let Some(proxy) = proxy.map(str::trim).filter(|proxy| !proxy.is_empty()) {
        command
            .env("GIT_CONFIG_COUNT", "1")
            .env("GIT_CONFIG_KEY_0", "http.proxy")
            .env("GIT_CONFIG_VALUE_0", proxy);
    }
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        command.creation_flags(0x08000000);
    }
    let mut child = command.spawn().map_err(|e| format!("无法运行 Git：{e}"))?;
    let mut stderr = child.stderr.take().ok_or("无法读取 Git 进度")?;
    let progress = tx.clone();
    let reader = std::thread::spawn(move || {
        let mut line = Vec::new();
        let mut last = String::new();
        let mut byte = [0u8; 1];
        while stderr.read(&mut byte).unwrap_or(0) != 0 {
            if byte[0] == b'\r' || byte[0] == b'\n' {
                if !line.is_empty() {
                    last = String::from_utf8_lossy(&line).chars().take(180).collect();
                    let _ = progress.send(ResultEvent::Progress(last.clone()));
                    if !last.contains('%') {
                        let _ = progress.send(ResultEvent::Output(last.clone()));
                    }
                    line.clear();
                }
            } else if line.len() < 4096 {
                line.push(byte[0]);
            }
        }
        last
    });
    let status = loop {
        if cancel.load(Ordering::Relaxed) {
            #[cfg(windows)]
            {
                use std::os::windows::process::CommandExt;
                let _ = std::process::Command::new("taskkill")
                    .args(["/PID", &child.id().to_string(), "/T", "/F"])
                    .creation_flags(0x08000000)
                    .output();
            }
            let _ = child.kill();
            let _ = child.wait();
            let _ = reader.join();
            return Err("已取消".into());
        }
        if let Some(status) = child.try_wait().map_err(|e| e.to_string())? {
            break status;
        }
        std::thread::sleep(std::time::Duration::from_millis(100));
    };
    let last = reader.join().unwrap_or_default();
    if status.success() {
        Ok(())
    } else {
        Err(git_failure(&last))
    }
}

fn git_failure(output: &str) -> String {
    let lower = output.to_ascii_lowercase();
    let reason = if lower.contains("could not resolve host")
        || lower.contains("failed to connect")
        || lower.contains("connection timed out")
        || lower.contains("operation timed out")
        || lower.contains("connection reset")
        || lower.contains("network is unreachable")
        || lower.contains("unable to access")
    {
        "无法连接仓库服务器，请检查网络"
    } else if lower.contains("repository not found")
        || lower.contains("does not appear to be a git repository")
        || lower.contains("returned error: 404")
    {
        "仓库不存在或无权访问"
    } else if lower.contains("authentication failed")
        || lower.contains("could not read username")
        || lower.contains("terminal prompts disabled")
        || lower.contains("permission denied")
    {
        "仓库认证失败，请检查访问权限"
    } else if lower.contains("couldn't find remote ref")
        || lower.contains("not possible to fast-forward")
        || lower.contains("diverging branches")
    {
        "远程分支与本地不一致，无法快进更新"
    } else if lower.contains("no space left on device") || lower.contains("disk full") {
        "磁盘空间不足"
    } else if lower.contains("proxy") || lower.contains("ssl") || lower.contains("certificate") {
        "代理或证书校验失败，请检查 Git 代理设置"
    } else {
        "请检查网络、代理和仓库地址"
    };
    let detail: String = output.trim().chars().take(160).collect();
    if detail.is_empty() {
        reason.into()
    } else {
        format!("{reason}（{detail}）")
    }
}

fn install_requirements(
    python: &Path,
    directory: &Path,
    requirements: &Path,
    cancel: &AtomicBool,
    tx: &mpsc::Sender<ResultEvent>,
) -> Result<String, String> {
    if cancel.load(Ordering::Relaxed) {
        return Err("已取消".into());
    }
    let requirements = requirements.canonicalize().map_err(|e| e.to_string())?;
    let mut command = std::process::Command::new(python);
    command
        .args([
            "-m",
            "pip",
            "--disable-pip-version-check",
            "--no-input",
            "install",
            "-r",
        ])
        .arg(requirements)
        .current_dir(directory);
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        command.creation_flags(0x08000000);
    }
    command
        .stdout(std::process::Stdio::piped())
        .stderr(std::process::Stdio::piped());
    let mut child = command.spawn().map_err(|e| e.to_string())?;
    let stdout = child.stdout.take().ok_or("无法读取 pip 输出")?;
    let stderr = child.stderr.take().ok_or("无法读取 pip 输出")?;
    let stdout_tx = tx.clone();
    let stderr_tx = tx.clone();
    let read_stdout = std::thread::spawn(move || read_output(stdout, &stdout_tx));
    let read_stderr = std::thread::spawn(move || read_output(stderr, &stderr_tx));
    let mut cancelled = false;
    let status = loop {
        if cancel.load(Ordering::Relaxed) {
            cancelled = true;
            #[cfg(windows)]
            {
                use std::os::windows::process::CommandExt;
                let _ = std::process::Command::new("taskkill")
                    .args(["/PID", &child.id().to_string(), "/T", "/F"])
                    .creation_flags(0x08000000)
                    .output();
            }
            let _ = child.kill();
            break child.wait().map_err(|e| e.to_string())?;
        }
        if let Some(status) = child.try_wait().map_err(|e| e.to_string())? {
            break status;
        }
        std::thread::sleep(std::time::Duration::from_millis(100));
    };
    let stdout = read_stdout.join().unwrap_or_default();
    let stderr = read_stderr.join().unwrap_or_default();
    if cancelled {
        return Err("已取消".into());
    }
    let stdout = String::from_utf8_lossy(&stdout);
    let stderr = String::from_utf8_lossy(&stderr);
    if status.success() {
        Ok(pip_summary(&stdout))
    } else {
        Err(pip_failure(&format!("{stdout}\n{stderr}")))
    }
}

fn read_output(reader: impl std::io::Read, tx: &mpsc::Sender<ResultEvent>) -> Vec<u8> {
    use std::io::Read;
    let mut reader = std::io::BufReader::new(reader);
    let mut retained = Vec::new();
    let mut line = Vec::new();
    let mut byte = [0u8; 1];
    while reader.read(&mut byte).unwrap_or(0) > 0 {
        if retained.len() >= 64 * 1024 {
            retained.drain(..32 * 1024);
        }
        retained.push(byte[0]);
        if byte[0] == b'\n' || byte[0] == b'\r' {
            if !line.is_empty() {
                let _ = tx.send(ResultEvent::Output(
                    String::from_utf8_lossy(&line).into_owned(),
                ));
                line.clear();
            }
        } else if line.len() < 4096 {
            line.push(byte[0]);
        }
    }
    if !line.is_empty() {
        let _ = tx.send(ResultEvent::Output(
            String::from_utf8_lossy(&line).into_owned(),
        ));
    }
    retained
}

fn pip_summary(output: &str) -> String {
    let mut packages = Vec::new();
    for line in output.lines().map(str::trim) {
        if let Some(rest) = line.strip_prefix("Requirement already satisfied: ") {
            if let Some(name) = rest.split_whitespace().next() {
                packages.push(name.to_owned());
            }
        } else if let Some(rest) = line.strip_prefix("Successfully installed ") {
            packages.extend(rest.split_whitespace().map(str::to_owned));
        }
    }
    packages.sort();
    packages.dedup();
    if packages.is_empty() {
        return "所需依赖已满足".into();
    }
    let extra = packages.len().saturating_sub(14);
    packages.truncate(14);
    let mut summary = packages.join("、");
    if extra > 0 {
        summary.push_str(&format!("，另有 {extra} 项"));
    }
    summary
}

fn pip_failure(output: &str) -> String {
    let lower = output.to_ascii_lowercase();
    let reason = if lower.contains("no module named pip") {
        "当前 Python 环境缺少 pip"
    } else if lower.contains("no matching distribution")
        || lower.contains("requires-python")
        || lower.contains("could not find a version")
    {
        "依赖版本与 Python 或包源不匹配"
    } else if lower.contains("permissionerror")
        || lower.contains("access is denied")
        || lower.contains("winerror 5")
    {
        "依赖安装权限不足"
    } else if lower.contains("connectionerror")
        || lower.contains("timed out")
        || lower.contains("proxyerror")
        || lower.contains("sslerror")
    {
        "依赖下载连接失败"
    } else if lower.contains("failed building wheel")
        || lower.contains("subprocess-exited-with-error")
    {
        "依赖本地构建失败"
    } else {
        "请检查 Python 环境和 pip 输出"
    };
    let mut lines: Vec<_> = output
        .lines()
        .filter(|line| {
            let line = line.to_ascii_lowercase();
            line.contains("error") || line.contains("failed")
        })
        .rev()
        .take(5)
        .map(|line| line.trim().chars().take(180).collect::<String>())
        .collect();
    lines.reverse();
    if lines.is_empty() {
        reason.into()
    } else {
        format!("{reason}：{}", lines.join("；"))
    }
}

fn plugin_directory(root: &Path, path: &Path) -> Result<PathBuf, String> {
    let nodes = comfy_directory(root)
        .ok_or("未找到 ComfyUI 的 main.py")?
        .join("custom_nodes")
        .canonicalize()
        .map_err(|e| e.to_string())?;
    let metadata = std::fs::symlink_metadata(path).map_err(|e| e.to_string())?;
    if !metadata.is_dir() || metadata.file_type().is_symlink() {
        return Err("请选择普通插件目录".into());
    }
    let target = path.canonicalize().map_err(|e| e.to_string())?;
    if target.parent() != Some(nodes.as_path()) {
        return Err("插件目录不在 custom_nodes 下".into());
    }
    Ok(target)
}

async fn search_repositories(query: &str) -> (Vec<Repository>, Vec<String>) {
    let client = match reqwest::Client::builder()
        .timeout(std::time::Duration::from_secs(25))
        .user_agent("AICraft")
        .build()
    {
        Ok(client) => client,
        Err(e) => return (vec![], vec![e.to_string()]),
    };
    let full_query = format!("{query} ComfyUI");
    let (github, gitlab) = tokio::join!(
        github_search(&client, &full_query),
        gitlab_search(&client, &full_query)
    );
    let mut results = Vec::new();
    let mut errors = Vec::new();
    let mut github_ok = false;
    match github {
        Ok(items) => {
            github_ok = true;
            results.extend(items);
        }
        Err(error) => errors.push(format!("GitHub 搜索失败：{error}")),
    }
    match gitlab {
        Ok(items) => results.extend(items),
        Err(error) => errors.push(format!("GitLab 搜索失败：{error}")),
    }
    if results.is_empty() && github_ok {
        for fallback in fallback_search_queries(query) {
            match github_search(&client, &fallback).await {
                Ok(items) if !items.is_empty() => {
                    results.extend(items);
                    break;
                }
                _ => {}
            }
        }
    }
    if results.is_empty() {
        results.extend(discover_repositories_by_bing(&client, query).await);
    }
    (results, errors)
}

async fn discover_repositories_by_bing(client: &reqwest::Client, query: &str) -> Vec<Repository> {
    let query = query.trim();
    if query.is_empty() {
        return Vec::new();
    }
    let search = format!("\"{query}\" site:github.com");
    let response = client
        .get("https://www.bing.com/search")
        .query(&[("format", "rss"), ("q", search.as_str())])
        .timeout(std::time::Duration::from_secs(8))
        .send()
        .await;
    let Ok(response) = response else {
        return Vec::new();
    };
    let Ok(response) = response.error_for_status() else {
        return Vec::new();
    };
    let Ok(text) = response.text().await else {
        return Vec::new();
    };
    parse_bing_github_repositories(&text)
}

fn parse_bing_github_repositories(xml: &str) -> Vec<Repository> {
    let mut repos = Vec::new();
    let mut rest = xml;
    while let Some(start) = rest.find("<item>") {
        let after = &rest[start + "<item>".len()..];
        let Some(end) = after.find("</item>") else {
            break;
        };
        let item = &after[..end];
        rest = &after[end + "</item>".len()..];
        let Some(link) = xml_tag(item, "link") else {
            continue;
        };
        let Some((name, url)) = github_repo_from_link(&link) else {
            continue;
        };
        if repos.iter().any(|repo: &Repository| repo.url == url) {
            continue;
        }
        let description = xml_tag(item, "description")
            .or_else(|| xml_tag(item, "title"))
            .unwrap_or_default();
        repos.push(Repository {
            name,
            url,
            description,
        });
        if repos.len() >= 8 {
            break;
        }
    }
    repos
}

fn xml_tag(item: &str, tag: &str) -> Option<String> {
    let open = format!("<{tag}>");
    let close = format!("</{tag}>");
    let start = item.find(&open)? + open.len();
    let end = item[start..].find(&close)? + start;
    let value = item[start..end].trim();
    let value = value
        .strip_prefix("<![CDATA[")
        .and_then(|value| value.strip_suffix("]]>"))
        .unwrap_or(value);
    Some(decode_xml_entities(value))
}

fn decode_xml_entities(text: &str) -> String {
    text.replace("&amp;", "&")
        .replace("&lt;", "<")
        .replace("&gt;", ">")
        .replace("&quot;", "\"")
        .replace("&#39;", "'")
        .replace("&apos;", "'")
}

fn github_repo_from_link(link: &str) -> Option<(String, String)> {
    let url = reqwest::Url::parse(link.trim()).ok()?;
    let host = url.host_str()?.to_ascii_lowercase();
    if host != "github.com" && host != "www.github.com" {
        return None;
    }
    let segments: Vec<&str> = url
        .path_segments()?
        .filter(|segment| !segment.is_empty())
        .collect();
    if segments.len() < 2 {
        return None;
    }
    const RESERVED: &[&str] = &[
        "about",
        "apps",
        "codespaces",
        "collections",
        "customer-stories",
        "enterprise",
        "explore",
        "features",
        "join",
        "login",
        "marketplace",
        "new",
        "notifications",
        "organizations",
        "pricing",
        "readme",
        "search",
        "security",
        "settings",
        "site",
        "sponsors",
        "topics",
        "trending",
    ];
    let owner = segments[0];
    let repo = segments[1].trim_end_matches(".git");
    if owner.is_empty()
        || repo.is_empty()
        || RESERVED.contains(&owner.to_ascii_lowercase().as_str())
    {
        return None;
    }
    Some((
        format!("{owner}/{repo}"),
        format!("https://github.com/{owner}/{repo}"),
    ))
}

async fn github_search(client: &reqwest::Client, query: &str) -> Result<Vec<Repository>, String> {
    let body = client
        .get("https://api.github.com/search/repositories")
        .header("Accept", "application/vnd.github+json")
        .query(&[("q", query), ("per_page", "20")])
        .send()
        .await
        .map_err(|e| e.without_url().to_string())?
        .error_for_status()
        .map_err(|e| e.without_url().to_string())?
        .json::<serde_json::Value>()
        .await
        .map_err(|e| e.to_string())?;
    Ok(repositories_from(&body["items"], "full_name", "html_url"))
}

async fn gitlab_search(client: &reqwest::Client, query: &str) -> Result<Vec<Repository>, String> {
    let body = client
        .get("https://gitlab.com/api/v4/projects")
        .query(&[("search", query), ("simple", "true"), ("per_page", "20")])
        .send()
        .await
        .map_err(|e| e.without_url().to_string())?
        .error_for_status()
        .map_err(|e| e.without_url().to_string())?
        .json::<serde_json::Value>()
        .await
        .map_err(|e| e.to_string())?;
    Ok(repositories_from(&body, "path_with_namespace", "web_url"))
}

fn repositories_from(items: &serde_json::Value, name_key: &str, url_key: &str) -> Vec<Repository> {
    let mut results = Vec::new();
    for item in items.as_array().into_iter().flatten() {
        if let (Some(name), Some(url)) = (item[name_key].as_str(), item[url_key].as_str()) {
            results.push(Repository {
                name: name.into(),
                url: url.into(),
                description: item["description"].as_str().unwrap_or("").into(),
            });
        }
    }
    results
}

/// 插件搜索无结果时回退到 README 全文检索；中文节点名再尝试去掉后缀取前两个汉字。
fn fallback_search_queries(query: &str) -> Vec<String> {
    let query = query.trim();
    let mut queries = Vec::new();
    if query.is_empty() {
        return queries;
    }
    queries.push(format!("{query} ComfyUI in:readme"));
    if let Some(prefix) = cjk_prefix(query, 2) {
        if prefix != query {
            let candidate = format!("{prefix} ComfyUI in:readme");
            if !queries.iter().any(|existing| existing == &candidate) {
                queries.push(candidate);
            }
        }
    }
    queries
}

fn cjk_prefix(query: &str, count: usize) -> Option<String> {
    let prefix: String = query.chars().filter(|c| is_cjk(*c)).take(count).collect();
    (prefix.chars().count() == count).then_some(prefix)
}

fn is_cjk(c: char) -> bool {
    matches!(
        c as u32,
        0x3400..=0x4DBF | 0x4E00..=0x9FFF | 0xF900..=0xFAFF
    )
}

#[derive(Clone, Debug)]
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
        let name = entry.file_name().to_string_lossy().into_owned();
        if !is_plugin_directory(&name, &path) {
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
            name,
            modified: entry.metadata().ok().and_then(|m| m.modified().ok()),
            git: path.join(".git").exists(),
            path,
            requirements,
        });
    }
    plugins.sort_by_key(|p| p.name.to_lowercase());
    Ok(plugins)
}

fn is_plugin_directory(name: &str, path: &Path) -> bool {
    if name.starts_with('.') || name.eq_ignore_ascii_case("__pycache__") {
        return false;
    }
    std::fs::read_dir(path)
        .map(|entries| {
            entries.filter_map(Result::ok).any(|entry| {
                let path = entry.path();
                path.is_file()
                    && path
                        .extension()
                        .and_then(|ext| ext.to_str())
                        .is_some_and(|ext| ext.eq_ignore_ascii_case("py"))
            })
        })
        .unwrap_or(false)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn operation_outcomes_are_classified_for_logs_and_popups() {
        let mut manager = Manager::default();
        let ctx = eframe::egui::Context::default();
        manager
            .tx
            .send(ResultEvent::Operation(Ok("插件下载成功".into())))
            .unwrap();
        assert!(manager.poll(&ctx));
        let outcome = manager.outcome.clone().unwrap();
        assert_eq!(outcome.kind, OutcomeKind::Success);
        assert_eq!(outcome.message, "插件下载成功");
        assert_eq!(manager.message.as_deref(), Some("插件下载成功"));
        assert!(!manager.busy);
        assert!(manager.progress.is_none());

        manager
            .tx
            .send(ResultEvent::Operation(Err(
                "无法连接仓库服务器，请检查网络".into(),
            )))
            .unwrap();
        assert!(manager.poll(&ctx));
        let outcome = manager.outcome.clone().unwrap();
        assert_eq!(outcome.kind, OutcomeKind::Failed);
        assert_eq!(outcome.message, "无法连接仓库服务器，请检查网络");
        assert_eq!(
            manager.message.as_deref(),
            Some("操作失败：无法连接仓库服务器，请检查网络")
        );

        manager
            .tx
            .send(ResultEvent::Operation(Err(
                "插件已安装，依赖安装已取消".into()
            )))
            .unwrap();
        assert!(manager.poll(&ctx));
        assert_eq!(
            manager.outcome.as_ref().unwrap().kind,
            OutcomeKind::Cancelled
        );
        assert_eq!(manager.message.as_deref(), Some("已取消"));
    }

    #[test]
    fn git_failures_explain_common_causes() {
        assert!(git_failure(
            "fatal: unable to access 'https://github.com/x/y/': Failed to connect to github.com port 443"
        )
        .contains("无法连接仓库服务器"));
        assert!(git_failure("remote: Repository not found.").contains("仓库不存在或无权访问"));
        assert!(
            git_failure("fatal: Authentication failed for 'https://github.com/x/y/'")
                .contains("认证失败")
        );
        assert!(
            git_failure("fatal: Not possible to fast-forward, aborting.").contains("无法快进更新")
        );
        assert!(git_failure(
            "fatal: SSL certificate problem: unable to get local issuer certificate"
        )
        .contains("证书校验失败"));
        assert!(git_failure("").contains("请检查网络"));
        let with_detail = git_failure("fatal: something odd");
        assert!(with_detail.contains("请检查网络、代理和仓库地址"));
        assert!(with_detail.contains("fatal: something odd"));
    }

    #[test]
    fn searching_state_is_hidden_until_results_arrive() {
        let mut manager = Manager::default();
        let ctx = eframe::egui::Context::default();
        manager.busy = true;
        manager.searching = true;
        manager.message = Some("正在搜索插件…".into());
        manager
            .tx
            .send(ResultEvent::Search(vec![], vec![]))
            .unwrap();
        manager.poll(&ctx);
        assert!(!manager.busy);
        assert!(!manager.searching);
        assert_eq!(manager.message.as_deref(), Some("找到 0 个仓库"));

        manager.query = "comfyui".into();
        manager.search();
        assert!(manager.busy, "keyword search should start in background");
        assert!(manager.searching, "keyword search is not a plugin task");
        assert_eq!(manager.message.as_deref(), Some("正在搜索插件…"));

        manager.query = "https://github.com/demo/plugin".into();
        manager.busy = false;
        manager.searching = false;
        manager.search();
        assert!(
            !manager.busy,
            "direct repository URL completes synchronously"
        );
        assert!(!manager.searching);
        assert_eq!(manager.results.len(), 1);
    }

    #[test]
    fn process_output_is_streamed_by_line() {
        let (tx, rx) = mpsc::channel();
        let bytes = read_output(std::io::Cursor::new(b"first\rsecond\n"), &tx);
        assert_eq!(bytes, b"first\rsecond\n");
        assert!(matches!(rx.try_recv(), Ok(ResultEvent::Output(line)) if line == "first"));
        assert!(matches!(rx.try_recv(), Ok(ResultEvent::Output(line)) if line == "second"));
    }

    #[test]
    fn extracts_git_progress_percentage() {
        assert_eq!(
            progress_percent("Receiving objects: 42% (42/100)"),
            Some(42)
        );
        assert_eq!(progress_percent("done"), None);
        assert_eq!(progress_percent("999%"), None);
    }

    #[test]
    fn git_process_honors_cancellation() {
        let (tx, _) = mpsc::channel();
        let cancel = AtomicBool::new(true);
        assert!(run_git_process(&["--version".into()], &cancel, &tx).is_err());
    }

    #[test]
    fn cancelled_pip_does_not_start() {
        let cancel = AtomicBool::new(true);
        assert_eq!(
            install_requirements(
                Path::new("missing-python"),
                Path::new("."),
                Path::new("missing-requirements"),
                &cancel,
                &mpsc::channel().0
            )
            .unwrap_err(),
            "已取消"
        );
    }

    #[test]
    fn summarizes_pip_output() {
        assert_eq!(
            pip_summary("Successfully installed numpy-2.0 torch-2.1"),
            "numpy-2.0、torch-2.1"
        );
        assert_eq!(pip_summary(""), "所需依赖已满足");
        assert!(pip_failure("ERROR: No module named pip").contains("缺少 pip"));
        assert!(pip_failure("ERROR: No matching distribution found").contains("不匹配"));
    }

    #[test]
    fn automatic_dependencies_require_python_before_install() {
        let mut manager = Manager::default();
        manager.install(
            Path::new(""),
            "https://github.com/example/node",
            Some(Path::new("")),
        );
        assert!(!manager.busy);
        assert_eq!(
            manager.message.as_deref(),
            Some("请先配置有效的 ComfyUI Python 路径")
        );
    }

    #[test]
    fn uninstall_only_accepts_direct_plugin_directories() {
        let root =
            std::env::temp_dir().join(format!("aicraft-uninstall-test-{}", std::process::id()));
        let nodes = root.join("custom_nodes");
        let plugin = nodes.join("example");
        let nested = plugin.join("nested");
        std::fs::create_dir_all(&nested).unwrap();
        std::fs::write(root.join("main.py"), "").unwrap();
        assert_eq!(
            plugin_directory(&root, &plugin).unwrap(),
            plugin.canonicalize().unwrap()
        );
        assert!(plugin_directory(&root, &nested).is_err());
        assert!(plugin_directory(&root, &root).is_err());
        assert!(plugin_directory(&root, &nodes).is_err());
        std::fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn accepts_repository_addresses() {
        let (url, name) =
            repository_url("git clone https://github.com/example/ComfyUI-demo.git").unwrap();
        assert_eq!(name, "ComfyUI-demo");
        assert!(url.starts_with("https://github.com/"));
        assert!(repository_url("https://example.com/repo").is_err());
    }

    #[test]
    fn scans_nested_comfy_directory() {
        let root = std::env::temp_dir().join(format!("aicraft-comfy-test-{}", std::process::id()));
        let comfy = root.join("ComfyUI");
        let node = comfy.join("custom_nodes").join("example");
        std::fs::create_dir_all(node.join(".git")).unwrap();
        std::fs::write(comfy.join("main.py"), "").unwrap();
        std::fs::write(node.join("requirements.txt"), "").unwrap();
        std::fs::write(node.join("__init__.py"), "").unwrap();
        let plugins = installed(&root).unwrap();
        assert_eq!(plugins.len(), 1);
        assert!(plugins[0].git);
        assert_eq!(plugins[0].requirements.len(), 1);
        std::fs::remove_file(node.join("requirements.txt")).unwrap();
        std::fs::remove_file(node.join("__init__.py")).unwrap();
        std::fs::remove_dir(node.join(".git")).unwrap();
        std::fs::remove_dir(node).unwrap();
        std::fs::remove_dir(comfy.join("custom_nodes")).unwrap();
        std::fs::remove_file(comfy.join("main.py")).unwrap();
        std::fs::remove_dir(comfy).unwrap();
        std::fs::remove_dir(root).unwrap();
    }

    #[test]
    fn fallback_queries_cover_chinese_node_names_via_readme_search() {
        assert_eq!(
            fallback_search_queries("孤海注释"),
            vec![
                "孤海注释 ComfyUI in:readme".to_owned(),
                "孤海 ComfyUI in:readme".to_owned(),
            ]
        );
        assert_eq!(
            fallback_search_queries("impact pack"),
            vec!["impact pack ComfyUI in:readme".to_owned()]
        );
        assert!(fallback_search_queries("  ").is_empty());
    }

    #[test]
    fn parses_bing_rss_github_repositories() {
        let xml = r#"<rss><channel><item><title>TE_MAN/TE_Text_Display.pyd at main · tl2012tl/TE_MAN · GitHub</title><link>https://github.com/tl2012tl/TE_MAN/blob/main/TE_Text_Display.pyd</link><description>Contribute to tl2012tl/TE_MAN development</description></item><item><title>Goohaitools</title><link>https://github.com/goohai/Goohaitools-comfyui</link><description>孤海工具 &amp; 节点</description></item><item><title>Search</title><link>https://github.com/search?q=TE_text_display</link><description>search</description></item><item><title>Other</title><link>https://example.com/owner/repo</link><description>not github</description></item></channel></rss>"#;
        let repos = parse_bing_github_repositories(xml);
        assert_eq!(repos.len(), 2);
        assert_eq!(repos[0].name, "tl2012tl/TE_MAN");
        assert_eq!(repos[0].url, "https://github.com/tl2012tl/TE_MAN");
        assert_eq!(repos[1].name, "goohai/Goohaitools-comfyui");
        assert_eq!(repos[1].description, "孤海工具 & 节点");
    }

    #[tokio::test]
    #[ignore = "requires access to public plugin services"]
    async fn live_plugin_search_finds_pyd_node_name() {
        let (repos, errors) = search_repositories("TE_text_display").await;
        println!("{} repos, errors: {:?}", repos.len(), errors);
        assert!(repos
            .iter()
            .any(|repo| repo.url.contains("tl2012tl/TE_MAN")));
    }

    #[tokio::test]
    #[ignore = "requires access to public plugin services"]
    async fn live_plugin_search_finds_chinese_node_name() {
        let (repos, errors) = search_repositories("孤海注释").await;
        println!("{} repos, errors: {:?}", repos.len(), errors);
        assert!(repos
            .iter()
            .any(|repo| repo.url.contains("Goohaitools-comfyui")));
    }

    #[test]
    fn installed_skips_cache_hidden_and_non_python_directories() {
        let root =
            std::env::temp_dir().join(format!("aicraft-plugin-filter-test-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&root);
        let comfy = root.join("ComfyUI");
        let nodes = comfy.join("custom_nodes");
        std::fs::create_dir_all(nodes.join("example")).unwrap();
        std::fs::create_dir_all(nodes.join("__pycache__")).unwrap();
        std::fs::create_dir_all(nodes.join(".hidden")).unwrap();
        std::fs::create_dir_all(nodes.join("data-only")).unwrap();
        std::fs::write(comfy.join("main.py"), "").unwrap();
        std::fs::write(nodes.join("example").join("__init__.py"), "").unwrap();
        std::fs::write(nodes.join("__pycache__").join("__init__.py"), "").unwrap();
        std::fs::write(nodes.join(".hidden").join("__init__.py"), "").unwrap();
        std::fs::write(nodes.join("data-only").join("notes.txt"), "").unwrap();

        let plugins = installed(&root).unwrap();
        assert_eq!(
            plugins
                .iter()
                .map(|plugin| plugin.name.as_str())
                .collect::<Vec<_>>(),
            vec!["example"]
        );
        let _ = std::fs::remove_dir_all(&root);
    }
}
