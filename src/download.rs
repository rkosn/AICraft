use crate::search::ModelFile;
use serde::{Deserialize, Serialize};
use std::collections::{HashMap, HashSet};
use std::fs::{self, OpenOptions};
use std::io::Write;
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicU64, AtomicU8, Ordering};
use std::sync::{mpsc, Arc};
use std::time::Instant;

pub(crate) const MAX_SEGMENT_THREADS: usize = 32;

#[derive(Clone, Copy, Debug, Serialize, Deserialize, PartialEq, Eq)]
pub enum State {
    Queued,
    Downloading,
    Retrying(u8),
    Paused,
    Interrupted,
    Complete,
    Failed,
    Cancelled,
}

impl State {
    pub fn label(self) -> &'static str {
        match self {
            Self::Queued => "等待中",
            Self::Downloading => "下载中",
            Self::Retrying(_) => "等待自动重试",
            Self::Paused => "已暂停",
            Self::Interrupted => "已中断",
            Self::Complete => "已完成",
            Self::Failed => "失败",
            Self::Cancelled => "已取消",
        }
    }
}

#[derive(Clone, Debug, Serialize, Deserialize)]
pub struct Task {
    #[serde(default)]
    pub id: u64,
    pub name: String,
    pub url: String,
    pub target: PathBuf,
    pub state: State,
    pub received: u64,
    pub total: Option<u64>,
    #[serde(default)]
    pub sha256: Option<String>,
    #[serde(default)]
    pub overwrite: bool,
    #[serde(default = "default_chunk_threads")]
    pub chunk_threads: usize,
    pub error: Option<String>,
    #[serde(skip)]
    pub speed: f64,
}

fn default_chunk_threads() -> usize {
    4
}

static NEXT_TASK_ID: AtomicU64 = AtomicU64::new(1);

fn next_task_id() -> u64 {
    NEXT_TASK_ID.fetch_add(1, Ordering::Relaxed)
}

enum Event {
    Progress(u64, u64, Option<u64>, f64),
    Retrying(u64, u8),
    Started(u64),
    Finished(u64, State, Option<String>),
    Deleted(u64, Result<(), String>),
    DeletedBatch(Vec<(u64, String, Result<(), String>)>),
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum ConflictKind {
    ExistingFile,
    ActiveTask,
    SameModel,
}

struct Conflict {
    task: Task,
    kind: ConflictKind,
    existing: String,
}

struct Marquee {
    origin: eframe::egui::Pos2,
    current: eframe::egui::Pos2,
    base: HashSet<usize>,
}

pub struct Downloads {
    pub tasks: Vec<Task>,
    pub directory: String,
    pub concurrency: usize,
    pub chunk_threads: usize,
    pub hf_mirror: bool,
    pub credentials: crate::search::Credentials,
    pub columns: crate::settings::TaskColumns,
    history: PathBuf,
    controls: HashMap<u64, Arc<AtomicU8>>,
    tx: mpsc::Sender<Event>,
    rx: mpsc::Receiver<Event>,
    pub message: Option<String>,
    confirm_cancel_all: bool,
    pending_delete: Option<usize>,
    delete_local: bool,
    deleting: bool,
    conflicts: Vec<Conflict>,
    conflict_name: String,
    view: TaskView,
    confirm_selected_delete: bool,
    marquee: Option<Marquee>,
    last_history_save: Instant,
}

#[derive(Default)]
struct TaskView {
    filter: usize,
    query: String,
    sort: usize,
    descending: bool,
    selected: HashSet<usize>,
}

const TASK_SORT_LABELS: [&str; 6] = ["文件名", "已下载大小", "总大小", "状态", "进度", "速度"];

fn state_color(state: State, dark: bool) -> eframe::egui::Color32 {
    match state {
        State::Downloading => crate::theme::accent_for(dark),
        State::Complete => crate::theme::success(dark),
        State::Failed | State::Interrupted => crate::theme::danger(dark),
        State::Retrying(_) | State::Paused => crate::theme::warning(dark),
        State::Queued => crate::theme::text2(dark),
        State::Cancelled => crate::theme::text3(dark),
    }
}

fn state_background(state: State, dark: bool) -> eframe::egui::Color32 {
    match state {
        State::Downloading => crate::theme::accent_soft(dark),
        State::Complete => crate::theme::success_soft(dark),
        State::Failed | State::Interrupted => crate::theme::danger_soft(dark),
        State::Retrying(_) | State::Paused => crate::theme::warning_soft(dark),
        _ => crate::theme::surface3(dark),
    }
}

fn show_state(ui: &mut eframe::egui::Ui, state: State) {
    use eframe::egui::{Margin, RichText};
    let dark = ui.visuals().dark_mode;
    let color = state_color(state, dark);
    let background = state_background(state, dark);
    let label = match state {
        State::Retrying(n) => format!("等待自动重试（{n}/3）"),
        _ => state.label().to_owned(),
    };
    eframe::egui::Frame::new()
        .fill(background)
        .corner_radius(9.0)
        .inner_margin(Margin::symmetric(8, 3))
        .show(ui, |ui| {
            ui.spacing_mut().item_spacing.x = 5.0;
            ui.horizontal(|ui| {
                let (rect, _) = ui.allocate_exact_size(
                    eframe::egui::vec2(8.0, 14.0),
                    eframe::egui::Sense::hover(),
                );
                ui.painter().circle_filled(rect.center(), 3.0, color);
                ui.label(RichText::new(label).size(11.5).color(color));
            });
        });
}

fn show_resizable_header(ui: &mut eframe::egui::Ui, title: &str, width: &mut u16, id: &str) {
    use eframe::egui::{Align2, Sense, Stroke};
    let dark = ui.visuals().dark_mode;
    let size = eframe::egui::vec2(*width as f32, 42.0);
    let (rect, _) = ui.allocate_exact_size(size, Sense::hover());
    ui.painter()
        .rect_filled(rect, 0.0, crate::theme::table_header(dark));
    ui.painter().text(
        rect.center(),
        Align2::CENTER_CENTER,
        title,
        eframe::egui::FontId::proportional(13.5),
        crate::theme::table_header_text(dark),
    );
    ui.painter().line_segment(
        [rect.right_bottom(), rect.right_top()],
        Stroke::new(1.0_f32, crate::theme::row_divider(dark)),
    );
    let grip = eframe::egui::Rect::from_min_max(
        eframe::egui::pos2(rect.right() - 5.0, rect.top()),
        rect.right_bottom(),
    );
    let response = ui.interact(grip, ui.id().with(("column_resize", id)), Sense::drag());
    if response.hovered() || response.dragged() {
        ui.ctx()
            .set_cursor_icon(eframe::egui::CursorIcon::ResizeColumn);
    }
    if response.dragged() {
        let delta = ui.input(|input| input.pointer.delta().x);
        *width = ((*width as f32 + delta).round() as u16).clamp(48, 900);
    }
}

fn show_progress(ui: &mut eframe::egui::Ui, task: &Task) {
    ui.add(
        eframe::egui::ProgressBar::new(task_fraction(task) as f32)
            .fill(state_color(task.state, ui.visuals().dark_mode))
            .show_percentage(),
    );
}

fn show_table_progress(ui: &mut eframe::egui::Ui, task: &Task) {
    use eframe::egui::{Align2, Color32, FontId};
    let bounds = ui.max_rect();
    let width = (bounds.width() - 24.0).clamp(32.0, 360.0);
    let bar = eframe::egui::Rect::from_min_size(
        eframe::egui::pos2(bounds.center().x - width / 2.0, bounds.center().y - 10.0),
        eframe::egui::vec2(width, 20.0),
    );
    let dark = ui.visuals().dark_mode;
    let background = crate::theme::surface3(dark);
    ui.painter().rect_filled(bar, 10.0, background);
    let fraction = task_fraction(task) as f32;
    if fraction > 0.0 {
        ui.painter().rect_filled(
            eframe::egui::Rect::from_min_size(
                bar.min,
                eframe::egui::vec2(bar.width() * fraction, bar.height()),
            ),
            10.0,
            state_color(task.state, dark),
        );
    }
    let percent_color = if dark {
        Color32::WHITE
    } else {
        crate::theme::text(false)
    };
    ui.painter().text(
        bar.center(),
        Align2::CENTER_CENTER,
        format!("{:.0}%", fraction * 100.0),
        FontId::proportional(13.0),
        percent_color,
    );
}

fn download_stat_cards(ui: &mut eframe::egui::Ui, tasks: &[Task]) {
    use eframe::egui::{Margin, RichText, Stroke};
    let dark = ui.visuals().dark_mode;
    let cards = [
        (
            "下载中",
            tasks
                .iter()
                .filter(|task| task.state == State::Downloading)
                .count(),
            crate::theme::accent_for(dark),
            crate::theme::accent_soft(dark),
        ),
        (
            "等待中",
            tasks
                .iter()
                .filter(|task| matches!(task.state, State::Queued | State::Retrying(_)))
                .count(),
            crate::theme::text2(dark),
            crate::theme::surface3(dark),
        ),
        (
            "已完成",
            tasks
                .iter()
                .filter(|task| task.state == State::Complete)
                .count(),
            crate::theme::success(dark),
            crate::theme::success_soft(dark),
        ),
        (
            "失败 / 已中断",
            tasks
                .iter()
                .filter(|task| matches!(task.state, State::Failed | State::Interrupted))
                .count(),
            crate::theme::danger(dark),
            crate::theme::danger_soft(dark),
        ),
    ];
    let gap = 10.0;
    let outer_width = ((ui.available_width() - gap * 3.0) / 4.0 - 2.0).max(120.0);
    ui.horizontal(|ui| {
        ui.spacing_mut().item_spacing.x = gap;
        for (label, value, fg, bg) in cards {
            eframe::egui::Frame::new()
                .fill(crate::theme::surface(dark))
                .stroke(Stroke::new(1.0_f32, crate::theme::border(dark)))
                .corner_radius(10.0)
                .inner_margin(Margin::symmetric(12, 10))
                .show(ui, |ui| {
                    ui.set_width((outer_width - 26.0).max(40.0));
                    ui.horizontal(|ui| {
                        let (icon, _) = ui.allocate_exact_size(
                            eframe::egui::vec2(32.0, 32.0),
                            eframe::egui::Sense::hover(),
                        );
                        ui.painter().rect_filled(icon, 8.0, bg);
                        ui.painter().circle_filled(icon.center(), 4.0, fg);
                        ui.vertical(|ui| {
                            ui.spacing_mut().item_spacing.y = 1.0;
                            ui.label(
                                RichText::new(value.to_string())
                                    .size(17.0)
                                    .strong()
                                    .color(crate::theme::text(dark)),
                            );
                            ui.label(
                                RichText::new(label)
                                    .size(11.5)
                                    .color(crate::theme::text3(dark)),
                            );
                        });
                    });
                });
        }
    });
}

fn centered_cell_label(
    ui: &mut eframe::egui::Ui,
    text: &str,
    size: eframe::egui::Vec2,
) -> eframe::egui::Response {
    ui.add_sized(
        size,
        eframe::egui::Label::new(text)
            .truncate()
            .halign(eframe::egui::Align::Center),
    )
}

fn format_size(bytes: u64) -> String {
    const UNITS: [&str; 4] = ["B", "KiB", "MiB", "GiB"];
    let mut value = bytes as f64;
    let mut unit = 0;
    while value >= 1024.0 && unit < UNITS.len() - 1 {
        value /= 1024.0;
        unit += 1;
    }
    if unit == 0 {
        format!("{} {}", bytes, UNITS[unit])
    } else {
        format!("{value:.1} {}", UNITS[unit])
    }
}

fn format_remaining(total: u64, received: u64, speed: f64) -> Option<String> {
    if !speed.is_finite() || speed <= 0.0 {
        return None;
    }
    let seconds =
        ((total.saturating_sub(received) as f64 / speed).ceil()).clamp(0.0, u64::MAX as f64) as u64;
    Some(format!(
        "{:02}:{:02}:{:02}",
        seconds / 3_600,
        seconds / 60 % 60,
        seconds % 60
    ))
}

fn task_fraction(task: &Task) -> f64 {
    task.total
        .filter(|n| *n > 0)
        .map(|n| (task.received as f64 / n as f64).clamp(0.0, 1.0))
        .unwrap_or(0.0)
}

impl TaskView {
    #[cfg(test)]
    fn sort_by_column(&mut self, column: usize) {
        if self.sort == column {
            self.descending = !self.descending;
        } else {
            self.sort = column;
            self.descending = false;
        }
    }

    fn indices(&self, tasks: &[Task]) -> Vec<usize> {
        let query = self.query.trim().to_lowercase();
        let mut rows: Vec<_> = (0..tasks.len())
            .filter(|&i| {
                if !query.is_empty() && !tasks[i].name.to_lowercase().contains(&query) {
                    return false;
                }
                let state = tasks[i].state;
                match self.filter {
                    1 => state == State::Downloading,
                    2 => matches!(state, State::Queued | State::Retrying(_)),
                    3 => state == State::Paused,
                    4 => state == State::Complete,
                    5 => matches!(state, State::Failed | State::Interrupted),
                    6 => state == State::Cancelled,
                    _ => true,
                }
            })
            .collect();
        rows.sort_by(|&a, &b| {
            let order = match self.sort {
                1 => tasks[a].received.cmp(&tasks[b].received),
                2 => tasks[a].total.cmp(&tasks[b].total),
                3 => tasks[a].state.label().cmp(tasks[b].state.label()),
                4 => task_fraction(&tasks[a]).total_cmp(&task_fraction(&tasks[b])),
                5 => tasks[a].speed.total_cmp(&tasks[b].speed),
                _ => tasks[a]
                    .name
                    .to_lowercase()
                    .cmp(&tasks[b].name.to_lowercase()),
            };
            if self.descending {
                order.reverse()
            } else {
                order
            }
        });
        rows
    }
}

impl Downloads {
    pub fn restore_sort(&mut self) {
        self.view.sort = self.columns.sort.min(TASK_SORT_LABELS.len() - 1);
        self.view.descending = self.columns.descending;
    }

    pub fn sort_preferences(&self) -> (usize, bool) {
        (self.view.sort, self.view.descending)
    }

    pub fn column_width_preferences(&self) -> ([u16; 3], [u16; 3]) {
        (self.columns.main_widths, self.columns.widths)
    }
}

impl Default for Downloads {
    fn default() -> Self {
        let home = std::env::var_os("USERPROFILE")
            .map(PathBuf::from)
            .unwrap_or_else(std::env::temp_dir);
        let history = std::env::var_os("LOCALAPPDATA")
            .map(PathBuf::from)
            .unwrap_or_else(|| home.clone())
            .join("AICraft")
            .join("tasks.json");
        let mut tasks: Vec<Task> = fs::read(&history)
            .ok()
            .and_then(|bytes| serde_json::from_slice(&bytes).ok())
            .unwrap_or_default();
        let mut seen = HashSet::new();
        for task in &mut tasks {
            if task.id == 0 || !seen.insert(task.id) {
                task.id = next_task_id();
                seen.insert(task.id);
            }
            if matches!(
                task.state,
                State::Downloading | State::Queued | State::Retrying(_) | State::Paused
            ) {
                task.state = State::Interrupted;
            }
        }
        if let Some(max_id) = tasks.iter().map(|task| task.id).max() {
            NEXT_TASK_ID.fetch_max(max_id.saturating_add(1), Ordering::Relaxed);
        }
        let (tx, rx) = mpsc::channel();
        Self {
            tasks,
            directory: home.join("Downloads").display().to_string(),
            concurrency: 3,
            chunk_threads: 4,
            hf_mirror: false,
            credentials: crate::search::Credentials::default(),
            columns: crate::settings::TaskColumns::default(),
            history,
            controls: HashMap::new(),
            tx,
            rx,
            message: None,
            confirm_cancel_all: false,
            pending_delete: None,
            delete_local: false,
            deleting: false,
            conflicts: Vec::new(),
            conflict_name: String::new(),
            view: TaskView::default(),
            confirm_selected_delete: false,

            marquee: None,
            last_history_save: Instant::now(),
        }
    }
}

impl Downloads {
    pub fn set_concurrency(&mut self, count: usize) {
        self.concurrency = count.clamp(1, 8);
        self.schedule();
    }

    pub fn show(&mut self, ui: &mut eframe::egui::Ui) {
        let dark = ui.visuals().dark_mode;
        ui.label(
            eframe::egui::RichText::new(format!("默认保存目录：{}", self.directory))
                .size(12.0)
                .color(crate::theme::text3(dark)),
        );
        let conflict_view = self.conflicts.first().map(|conflict| {
            let (title, detail) = match conflict.kind {
                ConflictKind::ExistingFile => (
                    "目标文件已存在",
                    format!("目标位置已存在同名文件：{}", conflict.task.target.display()),
                ),
                ConflictKind::ActiveTask => (
                    "已有同名下载任务",
                    format!(
                        "已有一个同名任务：{}。继续下载会同时下载两份相同文件。",
                        conflict.existing
                    ),
                ),
                ConflictKind::SameModel => (
                    "已有相同模型的下载任务",
                    format!(
                        "已有一个相同模型（SHA-256 一致）的任务：{}。",
                        conflict.existing
                    ),
                ),
            };
            (
                title,
                detail,
                conflict.task.name.clone(),
                conflict.kind == ConflictKind::ExistingFile,
                self.conflicts.len(),
            )
        });
        if let Some((title, detail, name, can_overwrite, pending)) = conflict_view {
            eframe::egui::Modal::new(eframe::egui::Id::new("download_conflict_modal"))
                .frame(
                    eframe::egui::Frame::popup(ui.style())
                        .inner_margin(eframe::egui::Margin::same(20))
                        .corner_radius(12.0)
                        .stroke(eframe::egui::Stroke::new(
                            1.0_f32,
                            ui.visuals().widgets.noninteractive.bg_stroke.color,
                        )),
                )
                .show(ui.ctx(), |ui| {
                    ui.set_min_width(420.0);
                    ui.heading(title);
                    ui.add_space(6.0);
                    ui.label(eframe::egui::RichText::new(name).strong());
                    ui.label(detail);
                    if pending > 1 {
                        ui.label(
                            eframe::egui::RichText::new(format!(
                                "另有 {} 个文件等待确认",
                                pending - 1
                            ))
                            .weak(),
                        );
                    }
                    ui.add_space(10.0);
                    ui.label("仍然下载将使用新文件名（自动递增，避免覆盖）：");
                    ui.text_edit_singleline(&mut self.conflict_name);
                    ui.add_space(14.0);
                    ui.separator();
                    ui.add_space(10.0);
                    ui.with_layout(
                        eframe::egui::Layout::right_to_left(eframe::egui::Align::Center),
                        |ui| {
                            if ui.button("仍然下载").clicked() {
                                self.resolve_conflict(2);
                            }
                            if can_overwrite && ui.button("覆盖").clicked() {
                                self.resolve_conflict(1);
                            }
                            if ui.button("跳过").clicked() {
                                self.resolve_conflict(0);
                            }
                        },
                    );
                });
        }
        if self.tasks.is_empty() {
            if let Some(message) = &self.message {
                ui.colored_label(crate::theme::danger(ui.visuals().dark_mode), message);
            }
            ui.add_space(16.0);
            empty_downloads(ui);
            return;
        }
        download_stat_cards(ui, &self.tasks);
        ui.add_space(10.0);
        ui.horizontal(|ui| {
            if ui
                .add_enabled(!self.deleting, eframe::egui::Button::new("全部暂停"))
                .clicked()
            {
                self.pause_all();
            }
            if ui
                .add_enabled(!self.deleting, eframe::egui::Button::new("全部继续"))
                .clicked()
            {
                self.resume_all();
            }
            if ui
                .add_enabled(!self.deleting, eframe::egui::Button::new("取消全部"))
                .clicked()
            {
                self.confirm_cancel_all = true;
            }
            if ui
                .add_enabled(!self.deleting, eframe::egui::Button::new("清除已完成"))
                .clicked()
            {
                self.pending_delete = None;
                self.clear_completed();
            }
        });
        if self.confirm_cancel_all {
            ui.label("取消全部将清理未完成任务的临时文件。");
            ui.horizontal(|ui| {
                if ui.button("确认取消全部").clicked() {
                    self.cancel_all();
                    self.confirm_cancel_all = false;
                }
                if ui.button("返回").clicked() {
                    self.confirm_cancel_all = false;
                }
            });
        }
        if let Some(message) = &self.message {
            ui.colored_label(crate::theme::danger(ui.visuals().dark_mode), message);
        }
        ui.add_space(8.0);
        crate::hairline(ui);
        ui.add_space(10.0);
        ui.horizontal(|ui| {
            ui.allocate_ui_with_layout(
                eframe::egui::vec2(70.0, 36.0),
                eframe::egui::Layout::left_to_right(eframe::egui::Align::Center),
                |ui| {
                    ui.label(eframe::egui::RichText::new("查找文件").strong());
                },
            );
            eframe::egui::Frame::new()
                .fill(crate::theme::input_bg(dark))
                .stroke(eframe::egui::Stroke::new(
                    1.0_f32,
                    crate::theme::border_strong(dark),
                ))
                .corner_radius(8.0)
                .inner_margin(eframe::egui::Margin::symmetric(10, 0))
                .show(ui, |ui| {
                    ui.set_height(36.0);
                    ui.set_width(338.0);
                    ui.horizontal_centered(|ui| {
                        let (icon, _) = ui.allocate_exact_size(
                            eframe::egui::vec2(16.0, 16.0),
                            eframe::egui::Sense::hover(),
                        );
                        let icon_color = crate::theme::text3(dark);
                        ui.painter().circle_stroke(
                            icon.center() - eframe::egui::vec2(1.2, 1.2),
                            4.8,
                            eframe::egui::Stroke::new(1.5_f32, icon_color),
                        );
                        ui.painter().line_segment(
                            [
                                icon.center() + eframe::egui::vec2(2.2, 2.2),
                                icon.center() + eframe::egui::vec2(6.0, 6.0),
                            ],
                            eframe::egui::Stroke::new(1.5_f32, icon_color),
                        );
                        ui.add_sized(
                            [ui.available_width(), 36.0],
                            eframe::egui::TextEdit::singleline(&mut self.view.query)
                                .hint_text("按文件名筛选")
                                .vertical_align(eframe::egui::Align::Center)
                                .frame(false)
                                .text_color(crate::theme::text(dark)),
                        )
                        .on_hover_text("按文件名搜索，忽略大小写");
                    });
                });
            if ui
                .add_sized([64.0, 36.0], eframe::egui::Button::new("清空"))
                .clicked()
            {
                self.view.query.clear();
            }
        });
        ui.horizontal_wrapped(|ui| {
            eframe::egui::ComboBox::from_id_salt("task_filter")
                .selected_text(
                    [
                        "全部任务",
                        "下载中",
                        "排队中",
                        "已暂停",
                        "已完成",
                        "失败 / 中断",
                        "已取消",
                    ][self.view.filter],
                )
                .show_ui(ui, |ui| {
                    for (i, label) in [
                        "全部任务",
                        "下载中",
                        "排队中",
                        "已暂停",
                        "已完成",
                        "失败 / 中断",
                        "已取消",
                    ]
                    .iter()
                    .enumerate()
                    {
                        ui.selectable_value(&mut self.view.filter, i, *label);
                    }
                });
            if ui.button("全选可见").clicked() {
                self.view.selected.extend(self.view.indices(&self.tasks));
            }
            if ui.button("清除选择").clicked() {
                self.view.selected.clear();
            }
            ui.label(format!("已选 {} 项", self.view.selected.len()));
            if ui
                .add_enabled(!self.deleting, eframe::egui::Button::new("暂停所选"))
                .clicked()
            {
                for i in self.view.selected.clone() {
                    self.pause(i);
                }
            }
            if ui
                .add_enabled(!self.deleting, eframe::egui::Button::new("继续所选"))
                .clicked()
            {
                for i in self.view.selected.clone() {
                    if matches!(
                        self.tasks[i].state,
                        State::Paused | State::Interrupted | State::Failed
                    ) {
                        self.resume(i);
                    }
                }
            }
            if ui
                .add_enabled(
                    self.can_delete_selected(),
                    eframe::egui::Button::new("删除所选记录"),
                )
                .clicked()
            {
                self.confirm_selected_delete = true;
                self.delete_local = false;
            }
            ui.with_layout(
                eframe::egui::Layout::right_to_left(eframe::egui::Align::Center),
                |ui| {
                    if ui
                        .selectable_label(!self.columns.table_view, "卡片")
                        .clicked()
                    {
                        self.columns.table_view = false;
                    }
                    if ui
                        .selectable_label(self.columns.table_view, "表格")
                        .clicked()
                    {
                        self.columns.table_view = true;
                    }
                },
            );
        });
        if self
            .pending_delete
            .is_some_and(|index| index >= self.tasks.len())
        {
            self.pending_delete = None;
        }
        let deleting_one = self.pending_delete;
        let single_name = deleting_one
            .and_then(|index| self.tasks.get(index))
            .map(|task| task.name.clone());
        let single_is_complete = deleting_one
            .and_then(|index| self.tasks.get(index))
            .is_some_and(|task| task.state == State::Complete);
        if self.confirm_selected_delete || deleting_one.is_some() {
            eframe::egui::Modal::new(eframe::egui::Id::new("delete_records_modal"))
                .frame(
                    eframe::egui::Frame::popup(ui.style())
                        .inner_margin(eframe::egui::Margin::same(20))
                        .corner_radius(12.0)
                        .stroke(eframe::egui::Stroke::new(
                            1.0_f32,
                            ui.visuals().widgets.noninteractive.bg_stroke.color,
                        )),
                )
                .show(ui.ctx(), |ui| {
                    ui.set_min_width(380.0);
                    ui.horizontal(|ui| {
                        let (icon, _) = ui.allocate_exact_size(
                            eframe::egui::vec2(40.0, 40.0),
                            eframe::egui::Sense::hover(),
                        );
                        ui.painter().circle_filled(
                            icon.center(),
                            18.0,
                            eframe::egui::Color32::from_rgb(190, 66, 55),
                        );
                        ui.painter().text(
                            icon.center(),
                            eframe::egui::Align2::CENTER_CENTER,
                            "!",
                            eframe::egui::FontId::proportional(22.0),
                            eframe::egui::Color32::WHITE,
                        );
                        ui.add_space(8.0);
                        ui.vertical(|ui| {
                            ui.heading(if deleting_one.is_some() {
                                "删除下载记录？"
                            } else {
                                "删除所选记录？"
                            });
                            ui.add_space(3.0);
                            if let Some(name) = &single_name {
                                ui.label(eframe::egui::RichText::new(name).strong());
                                ui.add_space(4.0);
                                ui.label("删除该任务记录？");
                            } else {
                                ui.label("这些下载任务记录将被删除。");
                                ui.label(
                                    eframe::egui::RichText::new("已下载的本地文件会保留。").weak(),
                                );
                            }
                        });
                    });
                    ui.add_space(12.0);
                    ui.checkbox(
                        &mut self.delete_local,
                        if deleting_one.is_some() {
                            if single_is_complete {
                                "同时删除本地文件"
                            } else {
                                "同时清理下载临时文件"
                            }
                        } else {
                            "同时删除本地文件 / 清理临时文件"
                        },
                    );
                    ui.add_space(18.0);
                    ui.separator();
                    ui.add_space(10.0);
                    ui.with_layout(
                        eframe::egui::Layout::right_to_left(eframe::egui::Align::Center),
                        |ui| {
                            if ui
                                .add_enabled(
                                    if let Some(index) = deleting_one {
                                        self.can_delete_task(index)
                                    } else {
                                        self.can_delete_selected()
                                    },
                                    eframe::egui::Button::new(
                                        eframe::egui::RichText::new(if deleting_one.is_some() {
                                            "删除记录"
                                        } else {
                                            "删除所选"
                                        })
                                        .color(eframe::egui::Color32::WHITE),
                                    )
                                    .fill(eframe::egui::Color32::from_rgb(183, 57, 49)),
                                )
                                .clicked()
                            {
                                if let Some(index) = deleting_one {
                                    self.delete_task(index, self.delete_local);
                                    self.pending_delete = None;
                                    self.delete_local = false;
                                } else {
                                    self.delete_selected_records(self.delete_local);
                                    self.confirm_selected_delete = false;
                                    self.delete_local = false;
                                }
                            }
                            if ui.button("取消").clicked() {
                                self.confirm_selected_delete = false;
                                self.pending_delete = None;
                                self.delete_local = false;
                            }
                        },
                    );
                });
        }
        let mut action = None;
        let list_panel = ui.available_rect_before_wrap();
        let mut row_rects: Vec<(usize, eframe::egui::Rect)> = Vec::new();
        let mut header_rect: Option<eframe::egui::Rect> = None;
        if self.columns.table_view {
            eframe::egui::ScrollArea::both()
                .id_salt("download_table")
                .show(ui, |ui| {
                    ui.style_mut().interaction.selectable_labels = false;
                    let row_width: f32 = self
                        .columns
                        .main_widths
                        .iter()
                        .map(|width| *width as f32)
                        .sum::<f32>()
                        + self
                            .columns
                            .order
                            .iter()
                            .filter_map(|&column| {
                                [
                                    self.columns.size,
                                    self.columns.speed,
                                    self.columns.remaining,
                                ][column]
                                    .then_some(self.columns.widths[column] as f32)
                            })
                            .sum::<f32>();
                    eframe::egui::Grid::new("download_rows")
                        .spacing(eframe::egui::vec2(0.0, 2.0))
                        .show(ui, |ui| {
                            let header_start = ui.cursor().min;
                            for (index, title) in ["文件名", "状态", "进度"].into_iter().enumerate()
                            {
                                show_resizable_header(
                                    ui,
                                    title,
                                    &mut self.columns.main_widths[index],
                                    ["name", "state", "progress"][index],
                                );
                            }
                            for column in self.columns.order {
                                let visible = [
                                    self.columns.size,
                                    self.columns.speed,
                                    self.columns.remaining,
                                ][column];
                                if visible {
                                    show_resizable_header(
                                        ui,
                                        ["大小", "下载速度", "剩余时间"][column],
                                        &mut self.columns.widths[column],
                                        ["location", "speed", "remaining"][column],
                                    );
                                }
                            }
                            ui.end_row();
                            header_rect = Some(eframe::egui::Rect::from_min_max(
                                header_start,
                                eframe::egui::pos2(ui.min_rect().right(), ui.cursor().min.y),
                            ));
                            for index in self.view.indices(&self.tasks) {
                                let task = &self.tasks[index];
                                let row_start = ui.cursor().min;
                                let row_rect = eframe::egui::Rect::from_min_size(
                                    row_start,
                                    eframe::egui::vec2(row_width, 54.0),
                                );
                                row_rects.push((index, row_rect));
                                let row_response = ui.interact(
                                    row_rect,
                                    ui.id().with(("download_row", index)),
                                    eframe::egui::Sense::click(),
                                );
                                let selected = self.view.selected.contains(&index);
                                let fill = if selected {
                                    crate::theme::table_selected(ui.visuals().dark_mode)
                                } else if row_response.hovered() {
                                    crate::theme::table_hover(ui.visuals().dark_mode)
                                } else {
                                    eframe::egui::Color32::TRANSPARENT
                                };
                                ui.painter().rect_filled(row_rect, 0.0, fill);
                                ui.painter().line_segment(
                                    [row_rect.left_bottom(), row_rect.right_bottom()],
                                    eframe::egui::Stroke::new(
                                        1.5_f32,
                                        crate::theme::row_divider(ui.visuals().dark_mode),
                                    ),
                                );
                                if row_response.clicked() && !self.view.selected.remove(&index) {
                                    self.view.selected.insert(index);
                                }
                                ui.allocate_ui_with_layout(
                                    eframe::egui::vec2(self.columns.main_widths[0] as f32, 54.0),
                                    eframe::egui::Layout::centered_and_justified(
                                        eframe::egui::Direction::LeftToRight,
                                    ),
                                    |ui| {
                                        ui.add(
                                            eframe::egui::Label::new(
                                                eframe::egui::RichText::new(&task.name).strong(),
                                            )
                                            .truncate()
                                            .halign(eframe::egui::Align::Center)
                                            .selectable(false),
                                        )
                                        .on_hover_text(&task.name);
                                    },
                                );
                                ui.allocate_ui_with_layout(
                                    eframe::egui::vec2(self.columns.main_widths[1] as f32, 54.0),
                                    eframe::egui::Layout::centered_and_justified(
                                        eframe::egui::Direction::LeftToRight,
                                    ),
                                    |ui| show_state(ui, task.state),
                                );
                                ui.allocate_ui_with_layout(
                                    eframe::egui::vec2(self.columns.main_widths[2] as f32, 54.0),
                                    eframe::egui::Layout::left_to_right(
                                        eframe::egui::Align::Center,
                                    ),
                                    |ui| show_table_progress(ui, task),
                                );
                                for column in self.columns.order {
                                    let text = match column {
                                        0 if self.columns.size => {
                                            Some(format_size(task.total.unwrap_or(task.received)))
                                        }
                                        1 if self.columns.speed => {
                                            Some(format!("{:.2} MB/s", task.speed / 1_048_576.0))
                                        }
                                        2 if self.columns.remaining => Some(
                                            task.total
                                                .and_then(|total| {
                                                    format_remaining(
                                                        total,
                                                        task.received,
                                                        task.speed,
                                                    )
                                                })
                                                .unwrap_or_else(|| "—".into()),
                                        ),
                                        _ => None,
                                    };
                                    if let Some(text) = text {
                                        ui.allocate_ui_with_layout(
                                            eframe::egui::vec2(
                                                self.columns.widths[column] as f32,
                                                54.0,
                                            ),
                                            eframe::egui::Layout::left_to_right(
                                                eframe::egui::Align::Center,
                                            ),
                                            |ui| {
                                                centered_cell_label(
                                                    ui,
                                                    &text,
                                                    eframe::egui::vec2(
                                                        self.columns.widths[column] as f32,
                                                        54.0,
                                                    ),
                                                )
                                                .on_hover_text(text);
                                            },
                                        );
                                    }
                                }
                                row_response.context_menu(|ui| {
                                    if matches!(
                                        task.state,
                                        State::Queued | State::Downloading | State::Retrying(_)
                                    ) && ui.button("暂停").clicked()
                                    {
                                        action = Some((index, 0));
                                        ui.close_menu();
                                    }
                                    if matches!(
                                        task.state,
                                        State::Paused | State::Interrupted | State::Failed
                                    ) && ui.button("继续").clicked()
                                    {
                                        action = Some((index, 1));
                                        ui.close_menu();
                                    }
                                    if ui.button("打开文件所在目录").clicked() {
                                        action = Some((index, 4));
                                        ui.close_menu();
                                    }
                                    if ui
                                        .add_enabled(
                                            self.can_delete_task(index),
                                            eframe::egui::Button::new("删除记录"),
                                        )
                                        .clicked()
                                    {
                                        action = Some((index, 3));
                                        ui.close_menu();
                                    }
                                });
                                ui.end_row();
                            }
                        });
                });
        } else {
            eframe::egui::ScrollArea::vertical().show(ui, |ui| {
                for index in self.view.indices(&self.tasks) {
                    let task = &self.tasks[index];
                    let selected = self.view.selected.contains(&index);
                    let block_top = ui.cursor().min.y;
                    let background_index = ui.painter().add(eframe::egui::Shape::Noop);
                    let name_response = ui.add_sized(
                        eframe::egui::vec2(ui.available_width(), 28.0),
                        eframe::egui::Label::new(eframe::egui::RichText::new(&task.name).strong())
                            .truncate()
                            .selectable(false)
                            .sense(eframe::egui::Sense::click()),
                    );
                    let fill = if selected {
                        crate::theme::table_selected(ui.visuals().dark_mode)
                    } else if name_response.hovered() {
                        crate::theme::table_hover(ui.visuals().dark_mode)
                    } else {
                        eframe::egui::Color32::TRANSPARENT
                    };
                    ui.painter().set(
                        background_index,
                        eframe::egui::Shape::rect_filled(name_response.rect, 4.0, fill),
                    );
                    if name_response.clicked() && !self.view.selected.remove(&index) {
                        self.view.selected.insert(index);
                    }
                    let can_delete = self.can_delete_task(index);
                    name_response.on_hover_text(&task.name).context_menu(|ui| {
                        if ui.button("打开文件所在目录").clicked() {
                            if let Some(parent) = task.target.parent() {
                                if let Err(error) = std::process::Command::new("explorer.exe")
                                    .arg(parent)
                                    .spawn()
                                {
                                    self.message = Some(format!("打开目录失败：{error}"));
                                }
                            }
                            ui.close_menu();
                        }
                        if matches!(
                            task.state,
                            State::Queued | State::Downloading | State::Retrying(_)
                        ) && ui.button("暂停此任务").clicked()
                        {
                            action = Some((index, 0));
                            ui.close_menu();
                        }
                        if matches!(
                            task.state,
                            State::Paused | State::Interrupted | State::Failed
                        ) && ui.button("继续此任务").clicked()
                        {
                            action = Some((index, 1));
                            ui.close_menu();
                        }
                        if ui
                            .add_enabled(can_delete, eframe::egui::Button::new("删除记录"))
                            .clicked()
                        {
                            action = Some((index, 3));
                            ui.close_menu();
                        }
                    });
                    let remaining = task
                        .total
                        .and_then(|total| format_remaining(total, task.received, task.speed))
                        .unwrap_or_else(|| "—".into());
                    show_progress(ui, task);
                    ui.horizontal_wrapped(|ui| {
                        for column in self.columns.order {
                            let width = self.columns.widths[column] as f32;
                            match column {
                                0 if self.columns.size => {
                                    let size = format_size(task.total.unwrap_or(task.received));
                                    centered_cell_label(ui, &size, eframe::egui::vec2(width, 20.0))
                                        .on_hover_text(size);
                                }
                                1 if self.columns.speed => {
                                    centered_cell_label(
                                        ui,
                                        &format!("{:.2} MB/s", task.speed / 1_048_576.0),
                                        eframe::egui::vec2(width, 20.0),
                                    );
                                }
                                2 if self.columns.remaining => {
                                    centered_cell_label(
                                        ui,
                                        &format!("剩余 {remaining}"),
                                        eframe::egui::vec2(width, 20.0),
                                    );
                                }
                                _ => {}
                            }
                        }
                    });
                    ui.horizontal(|ui| {
                        show_state(ui, task.state);
                        if matches!(
                            task.state,
                            State::Queued | State::Downloading | State::Retrying(_)
                        ) && ui
                            .add_enabled(!self.deleting, eframe::egui::Button::new("暂停"))
                            .clicked()
                        {
                            action = Some((index, 0));
                        }
                        if matches!(
                            task.state,
                            State::Paused | State::Interrupted | State::Failed
                        ) && ui
                            .add_enabled(!self.deleting, eframe::egui::Button::new("继续 / 重试"))
                            .clicked()
                        {
                            action = Some((index, 1));
                        }
                        if !matches!(task.state, State::Complete | State::Cancelled)
                            && ui
                                .add_enabled(!self.deleting, eframe::egui::Button::new("取消"))
                                .clicked()
                        {
                            action = Some((index, 2));
                        }
                        if ui
                            .add_enabled(
                                self.can_delete_task(index),
                                eframe::egui::Button::new("删除记录"),
                            )
                            .clicked()
                        {
                            action = Some((index, 3));
                        }
                    });
                    if let Some(error) = &task.error {
                        ui.colored_label(crate::theme::danger(ui.visuals().dark_mode), error);
                    }
                    let (divider, _) = ui.allocate_exact_size(
                        eframe::egui::vec2(ui.available_width(), 1.5),
                        eframe::egui::Sense::hover(),
                    );
                    ui.painter().rect_filled(
                        divider,
                        0.0,
                        crate::theme::row_divider(ui.visuals().dark_mode),
                    );
                    ui.add_space(4.0);
                    let clip = ui.clip_rect();
                    row_rects.push((
                        index,
                        eframe::egui::Rect::from_min_max(
                            eframe::egui::pos2(clip.left(), block_top),
                            eframe::egui::pos2(clip.right(), ui.cursor().min.y),
                        ),
                    ));
                }
            });
        }
        self.handle_marquee(ui, list_panel, header_rect, &row_rects);
        if let Some((index, operation)) = action {
            match operation {
                0 => self.pause(index),
                1 => self.resume(index),
                2 => self.cancel(index),
                4 => {
                    if let Some(parent) = self.tasks[index].target.parent() {
                        if let Err(error) = std::process::Command::new("explorer.exe")
                            .arg(parent)
                            .spawn()
                        {
                            self.message = Some(format!("打开目录失败：{error}"));
                        }
                    }
                }
                _ => {
                    self.pending_delete = Some(index);
                    self.delete_local = false;
                }
            }
        }
    }

    fn index_of(&self, id: u64) -> Option<usize> {
        self.tasks.iter().position(|task| task.id == id)
    }

    fn can_delete_task(&self, index: usize) -> bool {
        !self.deleting
            && self
                .tasks
                .get(index)
                .is_some_and(|task| !self.controls.contains_key(&task.id))
    }

    fn can_delete_selected(&self) -> bool {
        !self.deleting
            && !self.view.selected.is_empty()
            && self.view.selected.iter().all(|index| {
                self.tasks
                    .get(*index)
                    .is_some_and(|task| !self.controls.contains_key(&task.id))
            })
    }

    fn handle_marquee(
        &mut self,
        ui: &eframe::egui::Ui,
        panel: eframe::egui::Rect,
        header: Option<eframe::egui::Rect>,
        rows: &[(usize, eframe::egui::Rect)],
    ) {
        use eframe::egui::{Rect, Stroke, StrokeKind};
        let blocked = !self.conflicts.is_empty()
            || self.confirm_selected_delete
            || self.pending_delete.is_some();
        let (pressed, down, released, origin, latest, additive) = ui.input(|input| {
            (
                input.pointer.primary_pressed(),
                input.pointer.primary_down(),
                input.pointer.primary_released(),
                input.pointer.press_origin(),
                input.pointer.interact_pos().or(input.pointer.latest_pos()),
                input.modifiers.shift || input.modifiers.command || input.modifiers.ctrl,
            )
        });
        if pressed && !blocked && !ui.ctx().is_using_pointer() {
            if let Some(origin) = origin.or(latest) {
                let on_row = rows.iter().any(|(_, rect)| rect.contains(origin));
                let on_header = header.is_some_and(|rect| rect.contains(origin));
                if panel.contains(origin) && !on_row && !on_header {
                    let base = if additive {
                        self.view.selected.clone()
                    } else {
                        HashSet::new()
                    };
                    self.view.selected = base.clone();
                    self.marquee = Some(Marquee {
                        origin,
                        current: origin,
                        base,
                    });
                }
            }
        }
        if let Some(mut marquee) = self.marquee.take() {
            if let Some(pos) = latest {
                marquee.current = pos;
            }
            self.view.selected =
                marquee_selection(marquee.origin, marquee.current, &marquee.base, rows);
            let rect = Rect::from_two_pos(marquee.origin, marquee.current);
            ui.painter()
                .rect_filled(rect, 0.0, crate::theme::marquee_fill());
            ui.painter().rect_stroke(
                rect,
                0.0,
                Stroke::new(1.0_f32, crate::theme::marquee_stroke()),
                StrokeKind::Inside,
            );
            if down && !released {
                self.marquee = Some(marquee);
                ui.ctx().request_repaint();
            }
        }
    }

    fn save(&mut self) {
        let result = (|| -> std::io::Result<()> {
            fs::create_dir_all(self.history.parent().unwrap())?;
            let tmp = self.history.with_extension("tmp");
            fs::write(&tmp, serde_json::to_vec_pretty(&self.tasks)?)?;
            fs::rename(tmp, &self.history)
        })();
        if let Err(error) = result {
            self.message = Some(format!("保存任务历史失败：{error}"));
        }
        self.last_history_save = Instant::now();
    }

    pub fn shutdown(&mut self) {
        for control in self.controls.values() {
            control.store(1, Ordering::Relaxed);
        }
        let deadline = Instant::now() + std::time::Duration::from_secs(3);
        while !self.controls.is_empty() && Instant::now() < deadline {
            match self.rx.recv_timeout(std::time::Duration::from_millis(100)) {
                Ok(Event::Progress(id, received, total, _)) => {
                    if let Some(i) = self.index_of(id) {
                        self.tasks[i].received = received;
                        self.tasks[i].total = total;
                    }
                }
                Ok(Event::Finished(id, state, error)) => {
                    self.controls.remove(&id);
                    if let Some(i) = self.index_of(id) {
                        self.tasks[i].state = state;
                        self.tasks[i].error = error;
                    }
                }
                Ok(_) | Err(mpsc::RecvTimeoutError::Timeout) => {}
                Err(mpsc::RecvTimeoutError::Disconnected) => break,
            }
        }
        for task in &mut self.tasks {
            if matches!(
                task.state,
                State::Queued | State::Downloading | State::Retrying(_) | State::Paused
            ) {
                task.state = State::Interrupted;
                task.speed = 0.0;
            }
        }
        self.save();
    }

    pub fn enqueue(&mut self, files: Vec<ModelFile>) {
        if self.directory.trim().is_empty() {
            self.message = Some("请填写保存目录".into());
            return;
        }
        let root = PathBuf::from(self.directory.trim());
        if !root.is_absolute() {
            self.message = Some("保存目录必须是绝对路径".into());
            return;
        }
        for file in files {
            let Some(name) = safe_name(&file.path) else {
                self.message = Some("文件名无效".into());
                continue;
            };
            let target = root.join(&name);
            let url = if file.source == crate::search::Source::HuggingFace && self.hf_mirror {
                hf_mirror_url(&file.url)
            } else {
                file.url
            };
            let task = Task {
                id: next_task_id(),
                name,
                url,
                target,
                state: State::Queued,
                received: 0,
                total: file.size,
                sha256: file.sha256,
                overwrite: false,
                chunk_threads: self.chunk_threads.clamp(1, MAX_SEGMENT_THREADS),
                error: None,
                speed: 0.0,
            };
            if let Some((kind, existing)) = self.classify_conflict(&task) {
                if self.conflicts.is_empty() {
                    self.conflict_name = self.next_available_name(&task.target, &task.name);
                }
                self.conflicts.push(Conflict {
                    task,
                    kind,
                    existing,
                });
                continue;
            }
            self.tasks.push(task);
        }
        self.save();
        self.schedule();
    }

    fn classify_conflict(&self, task: &Task) -> Option<(ConflictKind, String)> {
        let unfinished =
            |t: &Task| !matches!(t.state, State::Cancelled | State::Complete | State::Failed);
        let mut active = self
            .tasks
            .iter()
            .chain(self.conflicts.iter().map(|c| &c.task));
        if let Some(existing) = active
            .clone()
            .find(|t| unfinished(t) && same_target(&t.target, &task.target))
        {
            return Some((
                ConflictKind::ActiveTask,
                format!("{}（{}）", existing.name, existing.state.label()),
            ));
        }
        if let Some(hash) = task
            .sha256
            .as_deref()
            .map(str::trim)
            .filter(|hash| !hash.is_empty())
        {
            if let Some(existing) = active.find(|t| {
                unfinished(t)
                    && t.sha256
                        .as_deref()
                        .is_some_and(|other| other.trim().eq_ignore_ascii_case(hash))
            }) {
                return Some((
                    ConflictKind::SameModel,
                    format!("{}（{}）", existing.name, existing.state.label()),
                ));
            }
        }
        task.target
            .exists()
            .then(|| (ConflictKind::ExistingFile, String::new()))
    }

    fn target_taken(&self, target: &Path, check_disk: bool) -> bool {
        (check_disk && target.exists())
            || self
                .tasks
                .iter()
                .chain(self.conflicts.iter().map(|c| &c.task))
                .any(|t| same_target(&t.target, target))
    }

    fn next_available_name(&self, target: &Path, name: &str) -> String {
        let (stem, extension) = split_extension(name);
        let (base, start) = trailing_number(stem);
        let mut index = start;
        loop {
            let candidate = format!("{base}({index}){extension}");
            if !self.target_taken(&target.with_file_name(&candidate), true) {
                return candidate;
            }
            index = index.saturating_add(1);
        }
    }

    fn resolve_conflict(&mut self, choice: u8) {
        let Some(kind) = self.conflicts.first().map(|conflict| conflict.kind) else {
            return;
        };
        match choice {
            2 => {
                let Some(name) = safe_name(&self.conflict_name) else {
                    self.message = Some("请输入有效文件名".into());
                    return;
                };
                let original = self.conflicts[0].task.target.clone();
                let target = original.with_file_name(&name);
                let taken = target.exists()
                    || self
                        .tasks
                        .iter()
                        .chain(self.conflicts.iter().skip(1).map(|c| &c.task))
                        .any(|t| same_target(&t.target, &target));
                if taken {
                    self.message = Some("另存目标已存在或已加入队列，请更换文件名".into());
                    return;
                }
                let mut conflict = self.conflicts.remove(0);
                conflict.task.name = target.file_name().unwrap().to_string_lossy().into_owned();
                conflict.task.target = target;
                self.tasks.push(conflict.task);
            }
            1 => {
                if kind != ConflictKind::ExistingFile {
                    self.message = Some("已有同名任务，请换一个文件名或跳过".into());
                    return;
                }
                let mut conflict = self.conflicts.remove(0);
                conflict.task.overwrite = true;
                self.tasks.push(conflict.task);
            }
            _ => {
                self.conflicts.remove(0);
            }
        }
        self.message = None;
        self.conflict_name = self
            .conflicts
            .first()
            .map(|conflict| self.next_available_name(&conflict.task.target, &conflict.task.name))
            .unwrap_or_default();
        self.schedule();
    }

    fn schedule(&mut self) {
        if self.deleting {
            return;
        }
        for index in 0..self.tasks.len() {
            if self.controls.len() >= self.concurrency.clamp(1, 8) {
                break;
            }
            if self.tasks[index].state != State::Queued {
                continue;
            }
            let control = Arc::new(AtomicU8::new(0));
            let task_id = self.tasks[index].id;
            self.controls.insert(task_id, control.clone());
            self.tasks[index].state = State::Downloading;
            let task = self.tasks[index].clone();
            let credentials = self.credentials.clone();
            let tx = self.tx.clone();
            std::thread::spawn(move || {
                let result = tokio::runtime::Builder::new_current_thread()
                    .enable_all()
                    .build()
                    .map_err(|e| e.to_string())
                    .and_then(|rt| {
                        rt.block_on(transfer_with_credentials(
                            task_id,
                            &task,
                            &control,
                            &tx,
                            &credentials,
                        ))
                    });
                let (state, error) = match result {
                    Ok(state) => (state, None),
                    Err(error) => (State::Failed, Some(error)),
                };
                let _ = tx.send(Event::Finished(task_id, state, error));
            });
        }
        self.save();
    }

    pub fn poll(&mut self, ctx: &eframe::egui::Context) {
        let mut finished = false;
        let mut progressed = false;
        for event in self.rx.try_iter() {
            match event {
                Event::Progress(id, received, total, speed) => {
                    if let Some(i) = self.index_of(id) {
                        progressed = true;
                        self.tasks[i].received = received;
                        self.tasks[i].total = total;
                        self.tasks[i].speed = speed;
                        self.tasks[i].state = State::Downloading;
                    }
                }
                Event::Retrying(id, attempt) => {
                    if let Some(i) = self.index_of(id) {
                        self.tasks[i].state = State::Retrying(attempt);
                        self.tasks[i].speed = 0.0;
                    }
                }
                Event::Started(id) => {
                    if let Some(i) = self.index_of(id) {
                        self.tasks[i].state = State::Downloading;
                    }
                }
                Event::Finished(id, state, error) => {
                    self.controls.remove(&id);
                    if let Some(i) = self.index_of(id) {
                        crate::settings::log(&format!(
                            "下载任务 {}：{}",
                            self.tasks[i].name,
                            state.label()
                        ));
                        self.tasks[i].state = state;
                        self.tasks[i].error = error;
                        self.tasks[i].speed = 0.0;
                        finished = true;
                    }
                }
                Event::Deleted(id, result) => {
                    self.deleting = false;
                    match result {
                        Ok(()) => {
                            if let Some(index) = self.index_of(id) {
                                self.tasks.remove(index);
                            }
                            self.view.selected.clear();
                            self.message = Some("下载记录已删除".into());
                        }
                        Err(error) => {
                            self.message = Some(format!("删除本地文件失败：{error}"));
                        }
                    }
                    finished = true;
                }
                Event::DeletedBatch(results) => {
                    self.deleting = false;
                    let mut removed = HashSet::new();
                    let mut errors = Vec::new();
                    for (id, name, result) in results {
                        match result {
                            Ok(()) => {
                                removed.insert(id);
                            }
                            Err(error) => errors.push(format!("{name}：{error}")),
                        }
                    }
                    self.tasks.retain(|task| !removed.contains(&task.id));
                    self.view.selected.clear();
                    self.message = if errors.is_empty() {
                        Some("所选任务和本地文件已删除".into())
                    } else {
                        Some(format!("部分本地文件删除失败：{}", errors.join("；")))
                    };
                    finished = true;
                }
            }
        }
        if finished {
            self.schedule();
        } else if progressed && self.last_history_save.elapsed().as_secs() >= 5 {
            self.save();
        }
        if !self.controls.is_empty() || self.deleting {
            ctx.request_repaint_after(std::time::Duration::from_millis(200));
        }
    }

    pub fn pause(&mut self, index: usize) {
        let id = self.tasks[index].id;
        if let Some(control) = self.controls.get(&id) {
            control.store(1, Ordering::Relaxed);
        } else if self.tasks[index].state == State::Queued {
            self.tasks[index].state = State::Paused;
            self.save();
        }
    }

    pub fn cancel(&mut self, index: usize) {
        let id = self.tasks[index].id;
        if let Some(control) = self.controls.get(&id) {
            control.store(2, Ordering::Relaxed);
        } else {
            cleanup(&self.tasks[index].target);
            self.tasks[index].state = State::Cancelled;
            self.save();
        }
    }

    pub fn resume(&mut self, index: usize) {
        if self.controls.contains_key(&self.tasks[index].id) {
            return;
        }
        self.tasks[index].state = State::Queued;
        self.tasks[index].error = None;
        self.schedule();
    }

    fn pause_all(&mut self) {
        for task in self.tasks.iter_mut() {
            if let Some(control) = self.controls.get(&task.id) {
                control.store(1, Ordering::Relaxed);
            } else if task.state == State::Queued {
                task.state = State::Paused;
            }
        }
        self.save();
    }

    fn resume_all(&mut self) {
        for task in self.tasks.iter_mut() {
            if !self.controls.contains_key(&task.id)
                && matches!(task.state, State::Paused | State::Interrupted)
            {
                task.state = State::Queued;
                task.error = None;
            }
        }
        self.schedule();
    }

    fn cancel_all(&mut self) {
        for task in self.tasks.iter_mut() {
            if let Some(control) = self.controls.get(&task.id) {
                control.store(2, Ordering::Relaxed);
            } else if !matches!(task.state, State::Complete | State::Cancelled) {
                cleanup(&task.target);
                task.state = State::Cancelled;
                task.speed = 0.0;
            }
        }
        self.save();
    }

    fn clear_completed(&mut self) {
        if self.deleting {
            return;
        }
        self.tasks.retain(|task| task.state != State::Complete);
        self.view.selected.clear();
        self.confirm_selected_delete = false;
        self.save();
    }

    fn delete_selected_records(&mut self, delete_local: bool) {
        if !self.can_delete_selected() {
            return;
        }
        let selected = std::mem::take(&mut self.view.selected);
        if delete_local {
            let tasks: Vec<_> = selected
                .iter()
                .filter_map(|index| self.tasks.get(*index).cloned())
                .collect();
            if tasks.is_empty() {
                return;
            }
            let tx = self.tx.clone();
            self.deleting = true;
            std::thread::spawn(move || {
                let results = tasks
                    .into_iter()
                    .map(|task| {
                        let result = if task.state == State::Complete {
                            match fs::remove_file(&task.target) {
                                Ok(()) => Ok(()),
                                Err(error) if error.kind() == std::io::ErrorKind::NotFound => {
                                    Ok(())
                                }
                                Err(error) => Err(error.to_string()),
                            }
                        } else {
                            cleanup(&task.target);
                            Ok(())
                        };
                        (task.id, task.name, result)
                    })
                    .collect();
                let _ = tx.send(Event::DeletedBatch(results));
            });
            return;
        }
        self.tasks = self
            .tasks
            .drain(..)
            .enumerate()
            .filter_map(|(i, task)| (!selected.contains(&i)).then_some(task))
            .collect();
        self.pending_delete = None;
        self.save();
    }

    fn delete_task(&mut self, index: usize, delete_local: bool) {
        if !self.can_delete_task(index) {
            return;
        }
        if !delete_local {
            self.tasks.remove(index);
            self.view.selected.clear();
            self.save();
            return;
        }
        let task = self.tasks[index].clone();
        let tx = self.tx.clone();
        self.deleting = true;
        std::thread::spawn(move || {
            let result = if task.state == State::Complete {
                match fs::remove_file(&task.target) {
                    Ok(()) => Ok(()),
                    Err(error) if error.kind() == std::io::ErrorKind::NotFound => Ok(()),
                    Err(error) => Err(error.to_string()),
                }
            } else {
                cleanup(&task.target);
                Ok(())
            };
            let _ = tx.send(Event::Deleted(task.id, result));
        });
    }
}

fn empty_downloads(ui: &mut eframe::egui::Ui) {
    use eframe::egui::{self, Margin, RichText, Stroke};
    let dark = ui.visuals().dark_mode;
    egui::Frame::new()
        .fill(crate::theme::surface(dark))
        .stroke(Stroke::new(1.0_f32, crate::theme::border(dark)))
        .corner_radius(12.0)
        .inner_margin(Margin::symmetric(16, 0))
        .show(ui, |ui| {
            ui.set_width(ui.available_width());
            ui.add_space(30.0);
            ui.vertical_centered(|ui| {
                let (rect, _) =
                    ui.allocate_exact_size(egui::vec2(22.0, 22.0), egui::Sense::hover());
                crate::navigation_icon(
                    ui.painter(),
                    rect,
                    crate::Page::Downloads,
                    crate::theme::accent_for(dark),
                );
                ui.add_space(8.0);
                ui.label(
                    RichText::new("暂无下载任务")
                        .size(15.0)
                        .strong()
                        .color(crate::theme::text(dark)),
                );
                ui.add_space(2.0);
                ui.label(
                    RichText::new("在模型搜索中选择文件并加入下载队列")
                        .size(12.0)
                        .color(crate::theme::text3(dark)),
                );
            });
            ui.add_space(30.0);
        });
}

fn hf_mirror_url(original: &str) -> String {
    let Ok(mut url) = reqwest::Url::parse(original) else {
        return original.into();
    };
    if url.scheme() == "https" && url.host_str() == Some("huggingface.co") {
        let _ = url.set_host(Some("hf-mirror.com"));
    }
    url.into()
}

fn marquee_selection(
    origin: eframe::egui::Pos2,
    current: eframe::egui::Pos2,
    base: &HashSet<usize>,
    rows: &[(usize, eframe::egui::Rect)],
) -> HashSet<usize> {
    let rect = eframe::egui::Rect::from_two_pos(origin, current);
    let mut selected = base.clone();
    for (index, row) in rows {
        if rect.intersects(*row) {
            selected.insert(*index);
        }
    }
    selected
}

fn same_target(left: &Path, right: &Path) -> bool {
    if cfg!(windows) {
        left.as_os_str()
            .to_string_lossy()
            .eq_ignore_ascii_case(&right.as_os_str().to_string_lossy())
    } else {
        left == right
    }
}

fn split_extension(name: &str) -> (&str, &str) {
    match name.rsplit_once('.') {
        Some((stem, extension))
            if !stem.is_empty() && !extension.is_empty() && !name.ends_with('.') =>
        {
            (stem, &name[stem.len()..])
        }
        _ => (name, ""),
    }
}

fn trailing_number(stem: &str) -> (&str, usize) {
    if stem.ends_with(')') {
        if let Some(open) = stem.rfind('(') {
            let digits = &stem[open + 1..stem.len() - 1];
            if !digits.is_empty() && digits.bytes().all(|byte| byte.is_ascii_digit()) {
                if let Ok(number) = digits.parse::<usize>() {
                    return (&stem[..open], number.saturating_add(1));
                }
            }
        }
    }
    (stem, 1)
}

fn safe_name(path: &str) -> Option<String> {
    let name = path.rsplit(['/', '\\']).next()?;
    if name.is_empty()
        || name == "."
        || name == ".."
        || name.ends_with([' ', '.'])
        || name
            .chars()
            .any(|c| c.is_control() || "<>:\"|?*".contains(c))
    {
        return None;
    }
    let stem = name.split('.').next()?.to_ascii_uppercase();
    if matches!(stem.as_str(), "CON" | "PRN" | "AUX" | "NUL")
        || (stem.len() == 4
            && (stem.starts_with("COM") || stem.starts_with("LPT"))
            && matches!(stem.as_bytes()[3], b'1'..=b'9'))
    {
        return None;
    }
    Some(name.into())
}

fn partial(target: &Path) -> PathBuf {
    PathBuf::from(format!("{}.part", target.display()))
}
fn tag_file(target: &Path) -> PathBuf {
    PathBuf::from(format!("{}.part.etag", target.display()))
}

fn download_url(original: &str) -> String {
    let Ok(mut url) = reqwest::Url::parse(original) else {
        return original.into();
    };
    if matches!(url.host_str(), Some("civitai.com" | "www.civitai.com")) {
        let host = if url.host_str() == Some("www.civitai.com") {
            "www.civitai.red"
        } else {
            "civitai.red"
        };
        if url.set_host(Some(host)).is_ok() {
            return url.into();
        }
        return original.into();
    }
    if !matches!(url.host_str(), Some("modelscope.cn" | "www.modelscope.cn")) {
        return original.into();
    }
    let segments: Vec<_> = url.path_segments().into_iter().flatten().collect();
    if segments.len() < 6 || segments[0] != "models" || segments[3] != "resolve" {
        return original.into();
    }
    let decode = |s: &str| {
        percent_encoding::percent_decode_str(s)
            .decode_utf8()
            .map(|v| v.into_owned())
    };
    let (Ok(owner), Ok(repo), Ok(revision), Ok(path)) = (
        decode(segments[1]),
        decode(segments[2]),
        decode(segments[4]),
        decode(&segments[5..].join("/")),
    ) else {
        return original.into();
    };
    let mut result = reqwest::Url::parse("https://modelscope.cn/api/v1/models/").unwrap();
    if let Ok(mut parts) = result.path_segments_mut() {
        parts
            .pop_if_empty()
            .extend([owner.as_str(), repo.as_str(), "repo"]);
    }
    result
        .query_pairs_mut()
        .append_pair("Revision", &revision)
        .append_pair("FilePath", &path);
    result.into()
}

fn task_source(original: &str) -> crate::search::Source {
    match reqwest::Url::parse(original)
        .ok()
        .and_then(|url| url.host_str().map(str::to_owned))
        .as_deref()
    {
        Some("huggingface.co" | "hf-mirror.com" | "hf.co") => crate::search::Source::HuggingFace,
        Some("modelscope.cn" | "www.modelscope.cn") => crate::search::Source::ModelScope,
        Some("civitai.com" | "www.civitai.com" | "civitai.red" | "www.civitai.red") => {
            crate::search::Source::Civitai
        }
        _ => crate::search::Source::Direct,
    }
}

fn add_civitai_token(original: &str, token: &str) -> Result<String, String> {
    let mut url = reqwest::Url::parse(original).map_err(|_| "Civitai 下载地址无效")?;
    url.query_pairs_mut().append_pair("token", token);
    Ok(url.into())
}
fn cleanup(target: &Path) {
    let _ = fs::remove_file(partial(target));
    let _ = fs::remove_file(tag_file(target));
    cleanup_segments(target);
}

fn required_space(total: u64, reusable: u64) -> u64 {
    total.saturating_sub(reusable)
}

fn check_space(directory: &Path, required: u64) -> Result<(), String> {
    let Some(available) = available_space(directory)? else {
        return Ok(());
    };
    ensure_space(available, required)
}

fn ensure_space(available: u64, required: u64) -> Result<(), String> {
    if available < required {
        return Err(format!(
            "磁盘空间不足，还需 {:.2} GB（可用 {:.2} GB）",
            (required - available) as f64 / 1_073_741_824.0,
            available as f64 / 1_073_741_824.0
        ));
    }
    Ok(())
}

#[cfg(windows)]
fn available_space(directory: &Path) -> Result<Option<u64>, String> {
    use std::os::windows::ffi::OsStrExt;
    #[link(name = "kernel32")]
    extern "system" {
        fn GetDiskFreeSpaceExW(
            directory: *const u16,
            available: *mut u64,
            total: *mut u64,
            free: *mut u64,
        ) -> i32;
    }
    let path: Vec<u16> = directory.as_os_str().encode_wide().chain(Some(0)).collect();
    let mut available = 0;
    // The path is NUL terminated and the output pointer remains valid for the call.
    let success = unsafe {
        GetDiskFreeSpaceExW(
            path.as_ptr(),
            &mut available,
            std::ptr::null_mut(),
            std::ptr::null_mut(),
        )
    };
    if success == 0 {
        Err(format!(
            "无法检查磁盘空间：{}",
            std::io::Error::last_os_error()
        ))
    } else {
        Ok(Some(available))
    }
}

#[cfg(not(windows))]
fn available_space(_: &Path) -> Result<Option<u64>, String> {
    Ok(None)
}

#[derive(Debug)]
struct TransferError {
    message: String,
    retryable: bool,
}

impl From<String> for TransferError {
    fn from(message: String) -> Self {
        Self {
            message,
            retryable: false,
        }
    }
}

impl From<&str> for TransferError {
    fn from(message: &str) -> Self {
        message.to_owned().into()
    }
}

impl TransferError {
    fn temporary(message: impl Into<String>) -> Self {
        Self {
            message: message.into(),
            retryable: true,
        }
    }

    fn network(error: reqwest::Error) -> Self {
        let retryable = !error.is_builder();
        Self {
            message: error.without_url().to_string(),
            retryable,
        }
    }
}

#[cfg(test)]
async fn transfer_with_retries(
    index: u64,
    task: &Task,
    control: &AtomicU8,
    tx: &mpsc::Sender<Event>,
) -> Result<State, String> {
    transfer_with_credentials(
        index,
        task,
        control,
        tx,
        &crate::search::Credentials::default(),
    )
    .await
}

async fn transfer_with_credentials(
    index: u64,
    task: &Task,
    control: &AtomicU8,
    tx: &mpsc::Sender<Event>,
    credentials: &crate::search::Credentials,
) -> Result<State, String> {
    for attempt in 0..=3 {
        match control.load(Ordering::Relaxed) {
            1 => return Ok(State::Paused),
            2 => {
                cleanup(&task.target);
                return Ok(State::Cancelled);
            }
            _ => {}
        }
        if attempt > 0 {
            let _ = tx.send(Event::Started(index));
        }
        match transfer_authenticated(index, task, control, tx, credentials).await {
            Ok(state) => return Ok(state),
            Err(error) if error.retryable && attempt < 3 => {
                let retry = attempt + 1;
                let _ = tx.send(Event::Retrying(index, retry));
                let delay = std::time::Duration::from_millis(500 * u64::from(retry));
                let until = tokio::time::Instant::now() + delay;
                while tokio::time::Instant::now() < until {
                    match control.load(Ordering::Relaxed) {
                        1 => return Ok(State::Paused),
                        2 => {
                            cleanup(&task.target);
                            return Ok(State::Cancelled);
                        }
                        _ => {}
                    }
                    tokio::time::sleep(std::time::Duration::from_millis(100)).await;
                }
            }
            Err(error) => return Err(error.message),
        }
    }
    unreachable!()
}

#[cfg(test)]
async fn transfer(
    index: u64,
    task: &Task,
    control: &AtomicU8,
    tx: &mpsc::Sender<Event>,
) -> Result<State, TransferError> {
    transfer_authenticated(
        index,
        task,
        control,
        tx,
        &crate::search::Credentials::default(),
    )
    .await
}

async fn transfer_authenticated(
    index: u64,
    task: &Task,
    control: &AtomicU8,
    tx: &mpsc::Sender<Event>,
    credentials: &crate::search::Credentials,
) -> Result<State, TransferError> {
    let run = || async {
        let directory = task.target.parent().ok_or("保存目录无效")?;
        fs::create_dir_all(directory).map_err(|e| e.to_string())?;
        let part = partial(&task.target);
        let tag = fs::read_to_string(tag_file(&task.target)).ok();
        let offset = if tag.as_ref().is_some_and(|tag| !tag.trim().is_empty()) {
            fs::metadata(&part).map(|m| m.len()).unwrap_or(0)
        } else {
            0
        };
        if offset > 0 && task.total == Some(offset) {
            return finish_download(task, control).map_err(Into::into);
        }
        if let Some(total) = task.total {
            check_space(directory, required_space(total, offset))?;
        }
        let source = task_source(&task.url);
        let client = reqwest::Client::builder()
            .user_agent(crate::USER_AGENT)
            .build()
            .map_err(|e| e.to_string())?;
        let mut url = download_url(&task.url);
        if source == crate::search::Source::Civitai {
            if let Some(token) = credentials.token(source) {
                url = add_civitai_token(&url, token)?;
            }
        }
        if offset == 0 {
            match segmented(&client, &url, task, control, index, tx, source, credentials).await {
                SegmentResult::Complete => {
                    return finish_download(task, control).map_err(Into::into)
                }
                SegmentResult::Stopped(state) => return Ok(state),
                SegmentResult::Fallback => cleanup_segments(&task.target),
            }
        }
        let mut request = client.get(url);
        if source != crate::search::Source::Civitai {
            if let Some(token) = credentials.token(source) {
                request = request.bearer_auth(token);
            }
        }
        if offset > 0 {
            request = request
                .header("Range", format!("bytes={offset}-"))
                .header("If-Range", tag.as_deref().unwrap_or_default());
        }
        let mut response = tokio::time::timeout(std::time::Duration::from_secs(30), request.send())
            .await
            .map_err(|_| TransferError::temporary("连接超时"))?
            .map_err(TransferError::network)?;
        let status = response.status();
        if !status.is_success() {
            if matches!(status.as_u16(), 408 | 429 | 500..=599) {
                return Err(TransferError::temporary(format!(
                    "下载失败（HTTP {status}）"
                )));
            }
            return Err(status_error(status, source, response.url()));
        }
        if response
            .headers()
            .get("content-type")
            .and_then(|value| value.to_str().ok())
            .is_some_and(is_error_content_type)
        {
            return Err("服务器返回网页或 JSON，无法作为模型下载".into());
        }
        let resumed = offset > 0 && response.status() == reqwest::StatusCode::PARTIAL_CONTENT;
        if resumed {
            let range = response
                .headers()
                .get("content-range")
                .and_then(|v| v.to_str().ok())
                .unwrap_or("");
            if !range.starts_with(&format!("bytes {offset}-")) {
                return Err("续传位置不匹配".into());
            }
        }
        let start = if resumed { offset } else { 0 };
        let total = response
            .headers()
            .get("content-range")
            .and_then(|v| v.to_str().ok())
            .and_then(|s| s.rsplit('/').next()?.parse::<u64>().ok())
            .or_else(|| response.content_length().map(|n| n + start));
        let etag = response
            .headers()
            .get("etag")
            .and_then(|v| v.to_str().ok())
            .filter(|s| !s.starts_with("W/"))
            .map(str::to_owned);
        if resumed
            && etag
                .as_deref()
                .is_some_and(|value| Some(value) != tag.as_deref())
        {
            return Err("文件版本已变化，请取消后重新下载".into());
        }
        let mut file = OpenOptions::new()
            .create(true)
            .write(true)
            .append(resumed)
            .truncate(!resumed)
            .open(&part)
            .map_err(|e| e.to_string())?;
        if let Some(etag) = etag {
            fs::write(tag_file(&task.target), etag).map_err(|e| e.to_string())?;
        } else if !resumed {
            let _ = fs::remove_file(tag_file(&task.target));
        }
        let mut received = start;
        let mut last = Instant::now();
        let mut sample = received;
        loop {
            match control.load(Ordering::Relaxed) {
                1 => return Ok(State::Paused),
                2 => {
                    drop(file);
                    cleanup(&task.target);
                    return Ok(State::Cancelled);
                }
                _ => {}
            }
            let read = tokio::time::timeout(std::time::Duration::from_secs(60), response.chunk());
            tokio::pin!(read);
            let chunk = loop {
                tokio::select! {
                    result = &mut read => break result.map_err(|_| TransferError::temporary("传输超时"))?.map_err(TransferError::network)?,
                    _ = tokio::time::sleep(std::time::Duration::from_millis(200)) => {
                        if control.load(Ordering::Relaxed) != 0 { break None; }
                    }
                }
            };
            if control.load(Ordering::Relaxed) != 0 {
                continue;
            }
            let Some(chunk) = chunk else { break };
            file.write_all(&chunk).map_err(|e| e.to_string())?;
            received += chunk.len() as u64;
            if last.elapsed().as_millis() >= 200 {
                let speed = (received - sample) as f64 / last.elapsed().as_secs_f64();
                let _ = tx.send(Event::Progress(index, received, total, speed));
                last = Instant::now();
                sample = received;
            }
        }
        file.flush().map_err(|e| e.to_string())?;
        drop(file);
        if total.is_some_and(|n| n != received) {
            return Err("文件大小校验失败".into());
        }
        let state = finish_download(task, control)?;
        if state == State::Complete {
            let _ = tx.send(Event::Progress(index, received, Some(received), 0.0));
        }
        Ok(state)
    };
    run().await
}

enum SegmentResult {
    Complete,
    Stopped(State),
    Fallback,
}

const DATA_DIR_NAME: &str = ".aicraft";

fn data_dir(target: &Path) -> PathBuf {
    target
        .parent()
        .filter(|parent| !parent.as_os_str().is_empty())
        .unwrap_or_else(|| Path::new("."))
        .join(DATA_DIR_NAME)
}

fn segment_name(target: &Path) -> String {
    target
        .file_name()
        .map(|name| name.to_string_lossy().into_owned())
        .unwrap_or_else(|| "download".into())
}

fn segment_path(target: &Path, index: usize) -> PathBuf {
    data_dir(target).join(format!("{}.part.segment-{index}", segment_name(target)))
}

fn segment_manifest(target: &Path) -> PathBuf {
    data_dir(target).join(format!("{}.part.segments.json", segment_name(target)))
}

fn ensure_data_dir(target: &Path) -> std::io::Result<()> {
    let dir = data_dir(target);
    if !dir.exists() {
        fs::create_dir_all(&dir)?;
    }
    hide_path(&dir);
    Ok(())
}

fn remove_data_dir_if_empty(target: &Path) {
    // remove_dir only succeeds when no other task's segment files remain.
    let _ = fs::remove_dir(data_dir(target));
}

#[cfg(windows)]
mod hidden_path {
    use std::os::windows::ffi::OsStrExt;
    use std::path::Path;

    #[link(name = "kernel32")]
    extern "system" {
        fn GetFileAttributesW(lp_file_name: *const u16) -> u32;
        fn SetFileAttributesW(lp_file_name: *const u16, dw_file_attributes: u32) -> i32;
    }

    const INVALID_FILE_ATTRIBUTES: u32 = u32::MAX;
    const FILE_ATTRIBUTE_HIDDEN: u32 = 0x2;

    fn wide(path: &Path) -> Vec<u16> {
        path.as_os_str()
            .encode_wide()
            .chain(std::iter::once(0))
            .collect()
    }

    pub fn hide(path: &Path) {
        let wide = wide(path);
        // SAFETY: `wide` is a NUL-terminated UTF-16 path buffer valid for the call.
        unsafe {
            let attributes = GetFileAttributesW(wide.as_ptr());
            if attributes != INVALID_FILE_ATTRIBUTES {
                SetFileAttributesW(wide.as_ptr(), attributes | FILE_ATTRIBUTE_HIDDEN);
            }
        }
    }

    #[cfg(test)]
    pub fn is_hidden(path: &Path) -> bool {
        let wide = wide(path);
        // SAFETY: `wide` is a NUL-terminated UTF-16 path buffer valid for the call.
        let attributes = unsafe { GetFileAttributesW(wide.as_ptr()) };
        attributes != INVALID_FILE_ATTRIBUTES && attributes & FILE_ATTRIBUTE_HIDDEN != 0
    }
}

fn hide_path(path: &Path) {
    #[cfg(windows)]
    hidden_path::hide(path);
    #[cfg(not(windows))]
    let _ = path;
}

#[derive(Serialize, Deserialize, PartialEq, Eq)]
struct SegmentManifest {
    url: String,
    total: u64,
    etag: String,
    #[serde(default = "default_chunk_threads")]
    threads: usize,
}

fn cleanup_segments(target: &Path) {
    for i in 0..MAX_SEGMENT_THREADS {
        let _ = fs::remove_file(segment_path(target, i));
        // Remove segment files left in the destination root by older versions.
        let _ = fs::remove_file(PathBuf::from(format!(
            "{}.part.segment-{i}",
            target.display()
        )));
    }
    let _ = fs::remove_file(segment_manifest(target));
    let _ = fs::remove_file(PathBuf::from(format!(
        "{}.part.segments.json",
        target.display()
    )));
    remove_data_dir_if_empty(target);
}

fn merge_segments(target: &Path, total: u64, threads: usize) -> std::io::Result<()> {
    use std::io::Read;
    use std::sync::atomic::AtomicUsize;
    const BUFFER: usize = 2 * 1024 * 1024;
    let output = fs::File::create(partial(target))?;
    output.set_len(total)?;
    let ranges: Vec<(usize, u64, u64)> = (0..threads)
        .map(|i| {
            (
                i,
                total * i as u64 / threads as u64,
                total * (i as u64 + 1) / threads as u64,
            )
        })
        .collect();
    let next = AtomicUsize::new(0);
    let copy_threads = threads.clamp(1, 8).min(ranges.len().max(1));
    std::thread::scope(|scope| -> std::io::Result<()> {
        let mut handles = Vec::new();
        for _ in 0..copy_threads {
            let output = &output;
            let ranges = &ranges;
            let next = &next;
            handles.push(scope.spawn(move || -> std::io::Result<()> {
                let mut buffer = vec![0u8; BUFFER];
                loop {
                    let index = next.fetch_add(1, Ordering::Relaxed);
                    let Some(&(segment, start, end)) = ranges.get(index) else {
                        break;
                    };
                    let mut input = fs::File::open(segment_path(target, segment))?;
                    let mut offset = start;
                    while offset < end {
                        let want = (end - offset).min(BUFFER as u64) as usize;
                        let mut filled = 0;
                        while filled < want {
                            let read = input.read(&mut buffer[filled..want])?;
                            if read == 0 {
                                return Err(std::io::Error::new(
                                    std::io::ErrorKind::UnexpectedEof,
                                    "segment file is shorter than expected",
                                ));
                            }
                            filled += read;
                        }
                        write_all_at(output, &buffer[..want], offset)?;
                        offset += want as u64;
                    }
                }
                Ok(())
            }));
        }
        for handle in handles {
            match handle.join() {
                Ok(result) => result?,
                Err(_) => {
                    return Err(std::io::Error::other("segment merge thread panicked"));
                }
            }
        }
        Ok(())
    })
}

fn write_all_at(file: &fs::File, mut bytes: &[u8], mut offset: u64) -> std::io::Result<()> {
    while !bytes.is_empty() {
        let written = positional_write(file, bytes, offset)?;
        if written == 0 {
            return Err(std::io::Error::new(
                std::io::ErrorKind::WriteZero,
                "failed to write file contents at offset",
            ));
        }
        bytes = &bytes[written..];
        offset += written as u64;
    }
    Ok(())
}

#[cfg(windows)]
fn positional_write(file: &fs::File, bytes: &[u8], offset: u64) -> std::io::Result<usize> {
    use std::os::windows::fs::FileExt;
    file.seek_write(bytes, offset)
}

#[cfg(unix)]
fn positional_write(file: &fs::File, bytes: &[u8], offset: u64) -> std::io::Result<usize> {
    use std::os::unix::fs::FileExt;
    file.write_at(bytes, offset)
}

#[cfg(not(any(windows, unix)))]
fn positional_write(file: &fs::File, bytes: &[u8], offset: u64) -> std::io::Result<usize> {
    use std::io::{Seek, SeekFrom, Write};
    let mut file = file.try_clone()?;
    file.seek(SeekFrom::Start(offset))?;
    file.write(bytes)
}

#[allow(clippy::too_many_arguments)]
async fn segmented(
    client: &reqwest::Client,
    url: &str,
    task: &Task,
    control: &AtomicU8,
    index: u64,
    tx: &mpsc::Sender<Event>,
    source: crate::search::Source,
    credentials: &crate::search::Credentials,
) -> SegmentResult {
    use std::sync::atomic::AtomicU64;
    use std::time::Duration;
    let threads = task.chunk_threads.clamp(1, MAX_SEGMENT_THREADS);
    if threads == 1 {
        return SegmentResult::Fallback;
    }
    let Some(total) = task.total.filter(|n| *n >= 16 * 1024 * 1024) else {
        return SegmentResult::Fallback;
    };
    let mut probe_request = client
        .get(url)
        .header("Range", "bytes=0-0")
        .timeout(Duration::from_secs(20));
    if source != crate::search::Source::Civitai {
        if let Some(token) = credentials.token(source) {
            probe_request = probe_request.bearer_auth(token);
        }
    }
    let probe = match probe_request.send().await {
        Ok(response) => response,
        Err(_) => return SegmentResult::Fallback,
    };
    let tag = probe
        .headers()
        .get("etag")
        .and_then(|v| v.to_str().ok())
        .filter(|v| !v.starts_with("W/"))
        .map(str::to_owned);
    let range = probe
        .headers()
        .get("content-range")
        .and_then(|v| v.to_str().ok());
    if probe.status() != reqwest::StatusCode::PARTIAL_CONTENT
        || range != Some(format!("bytes 0-0/{total}").as_str())
        || tag.is_none()
    {
        return SegmentResult::Fallback;
    }
    drop(probe);
    let tag = tag.unwrap();
    let manifest = SegmentManifest {
        url: url.into(),
        total,
        etag: tag.clone(),
        threads,
    };
    let previous = fs::read(segment_manifest(&task.target))
        .ok()
        .and_then(|bytes| serde_json::from_slice::<SegmentManifest>(&bytes).ok());
    if previous.as_ref() != Some(&manifest) {
        cleanup_segments(&task.target);
    }
    if ensure_data_dir(&task.target).is_err() {
        return SegmentResult::Fallback;
    }
    // Segment files coexist with the assembled .part file during the merge.
    let reusable: u64 = (0..threads)
        .map(|i| {
            let length =
                total * (i as u64 + 1) / threads as u64 - total * i as u64 / threads as u64;
            fs::metadata(segment_path(&task.target, i))
                .map(|m| m.len().min(length))
                .unwrap_or(0)
        })
        .sum();
    let merge_space = total.saturating_add(required_space(total, reusable));
    if task
        .target
        .parent()
        .is_none_or(|directory| check_space(directory, merge_space).is_err())
    {
        return SegmentResult::Fallback;
    }
    if fs::write(
        segment_manifest(&task.target),
        serde_json::to_vec(&manifest).unwrap(),
    )
    .is_err()
    {
        remove_data_dir_if_empty(&task.target);
        return SegmentResult::Fallback;
    }
    let received = Arc::new(AtomicU64::new(0));
    let mut workers = tokio::task::JoinSet::new();
    for segment in 0..threads {
        let start = total * segment as u64 / threads as u64;
        let end = total * (segment as u64 + 1) / threads as u64 - 1;
        let path = segment_path(&task.target, segment);
        let length = end - start + 1;
        let mut existing = fs::metadata(&path).map(|m| m.len()).unwrap_or(0);
        if existing > length {
            let _ = fs::remove_file(&path);
            existing = 0;
        }
        received.fetch_add(existing, Ordering::Relaxed);
        let client = client.clone();
        let url = url.to_owned();
        let tag = tag.clone();
        let token = if source != crate::search::Source::Civitai {
            credentials.token(source).map(str::to_owned)
        } else {
            None
        };
        let received = received.clone();
        workers.spawn(async move {
            if existing == length {
                return Ok(());
            }
            let start = start + existing;
            let mut request = client
                .get(url)
                .header("Range", format!("bytes={start}-{end}"))
                .header("If-Range", &tag);
            if let Some(token) = token {
                request = request.bearer_auth(token);
            }
            let mut response = request.send().await.map_err(|_| ())?;
            let expected = format!("bytes {start}-{end}/{total}");
            if response.status() != reqwest::StatusCode::PARTIAL_CONTENT
                || response
                    .headers()
                    .get("content-type")
                    .and_then(|v| v.to_str().ok())
                    .is_some_and(is_error_content_type)
                || response
                    .headers()
                    .get("content-range")
                    .and_then(|v| v.to_str().ok())
                    != Some(&expected)
                || response.headers().get("etag").and_then(|v| v.to_str().ok()) != Some(&tag)
            {
                return Err(());
            }
            let file = OpenOptions::new()
                .create(true)
                .append(true)
                .open(path)
                .map_err(|_| ())?;
            let mut file = std::io::BufWriter::with_capacity(512 * 1024, file);
            let mut count = 0u64;
            while let Some(chunk) = response.chunk().await.map_err(|_| ())? {
                count += chunk.len() as u64;
                if count > end - start + 1 {
                    return Err(());
                }
                file.write_all(&chunk).map_err(|_| ())?;
                received.fetch_add(chunk.len() as u64, Ordering::Relaxed);
            }
            if count != end - start + 1 {
                return Err(());
            }
            file.flush().map_err(|_| ())?;
            Ok(())
        });
    }
    let mut last = Instant::now();
    let mut sample = received.load(Ordering::Relaxed);
    let mut result = SegmentResult::Complete;
    while !workers.is_empty() {
        tokio::select! {
            outcome = workers.join_next() => {
                if !matches!(outcome, Some(Ok(Ok(())))) {
                    result = SegmentResult::Fallback;
                    break;
                }
            }
            _ = tokio::time::sleep(Duration::from_millis(200)) => {
                match control.load(Ordering::Relaxed) {
                    1 => { result = SegmentResult::Stopped(State::Paused); break; }
                    2 => { result = SegmentResult::Stopped(State::Cancelled); break; }
                    _ => {}
                }
                let count = received.load(Ordering::Relaxed);
                let _ = tx.send(Event::Progress(index, count, Some(total),
                    (count - sample) as f64 / last.elapsed().as_secs_f64()));
                sample = count;
                last = Instant::now();
            }
        }
    }
    workers.shutdown().await;
    if matches!(result, SegmentResult::Complete) {
        let merge = merge_segments(&task.target, total, threads);
        if merge.is_err() {
            result = SegmentResult::Fallback;
        } else {
            let _ = fs::write(tag_file(&task.target), tag);
            let _ = tx.send(Event::Progress(index, total, Some(total), 0.0));
        }
    }
    if !matches!(result, SegmentResult::Stopped(State::Paused)) {
        cleanup_segments(&task.target);
    }
    if matches!(
        result,
        SegmentResult::Fallback | SegmentResult::Stopped(State::Cancelled)
    ) {
        cleanup(&task.target);
    }
    result
}

fn finish_download(task: &Task, control: &AtomicU8) -> Result<State, String> {
    let part = partial(&task.target);
    let length = fs::metadata(&part).map_err(|e| e.to_string())?.len();
    if task.total.is_some_and(|total| total != length) {
        cleanup(&task.target);
        return Err("文件大小校验失败".into());
    }
    if is_html_file(&part)? || is_json_response(&part, length)? {
        cleanup(&task.target);
        return Err("下载内容是网页或 JSON，无法作为模型保存".into());
    }
    if let Some(expected) = &task.sha256 {
        if !verify_sha256(&part, expected, control)? {
            if control.load(Ordering::Relaxed) == 1 {
                return Ok(State::Paused);
            }
            if control.load(Ordering::Relaxed) == 2 {
                cleanup(&task.target);
                return Ok(State::Cancelled);
            }
            cleanup(&task.target);
            return Err("SHA-256 校验失败，请重新下载".into());
        }
    }
    place_download(&part, &task.target, task.overwrite)?;
    let _ = fs::remove_file(tag_file(&task.target));
    Ok(State::Complete)
}

fn status_error(
    status: reqwest::StatusCode,
    source: crate::search::Source,
    final_url: &reqwest::Url,
) -> TransferError {
    if matches!(status.as_u16(), 401 | 403)
        && (source == crate::search::Source::Civitai || final_url.path().starts_with("/login"))
    {
        return format!(
            "Civitai 下载需要登录或有效的 API 令牌：请在「设置 → 访问凭据」填写 Civitai 令牌后重试（HTTP {}）",
            status.as_u16()
        )
        .into();
    }
    match status.as_u16() {
        401 => "平台要求登录或有效的访问凭据（HTTP 401）".into(),
        403 => "平台拒绝下载，请检查模型访问权限或重新搜索后重试（HTTP 403）".into(),
        _ => format!("下载失败（HTTP {status}）").into(),
    }
}

fn is_error_content_type(content_type: &str) -> bool {
    let mime = content_type
        .split(';')
        .next()
        .unwrap_or("")
        .trim()
        .to_ascii_lowercase();
    matches!(
        mime.as_str(),
        "text/html" | "application/xhtml+xml" | "application/json"
    ) || mime.ends_with("+json")
}

fn is_html_file(path: &Path) -> Result<bool, String> {
    use std::io::Read;
    let mut bytes = Vec::new();
    fs::File::open(path)
        .map_err(|e| e.to_string())?
        .take(512)
        .read_to_end(&mut bytes)
        .map_err(|e| e.to_string())?;
    let text = String::from_utf8_lossy(&bytes);
    let prefix = text
        .trim_start_matches('\u{feff}')
        .trim_start()
        .to_ascii_lowercase();
    Ok(["<!doctype html", "<html", "<head", "<body"]
        .iter()
        .any(|marker| prefix.starts_with(marker)))
}

fn is_json_response(path: &Path, length: u64) -> Result<bool, String> {
    if length > 1024 * 1024 {
        return Ok(false);
    }
    let bytes = fs::read(path).map_err(|e| e.to_string())?;
    let first = bytes.iter().find(|b| !b.is_ascii_whitespace());
    if !matches!(first, Some(b'{') | Some(b'[')) {
        return Ok(false);
    }
    Ok(serde_json::from_slice::<serde_json::Value>(&bytes).is_ok())
}

fn place_download(part: &Path, target: &Path, overwrite: bool) -> Result<(), String> {
    if !target.exists() {
        return fs::rename(part, target).map_err(|e| e.to_string());
    }
    if !overwrite || !target.is_file() {
        return Err("目标文件已存在".into());
    }
    let stamp = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map_err(|e| e.to_string())?
        .as_nanos();
    let backup = PathBuf::from(format!("{}.aicraft-backup-{stamp}", target.display()));
    if backup.exists() {
        return Err("备份文件已存在".into());
    }
    fs::rename(target, &backup).map_err(|e| e.to_string())?;
    if let Err(error) = fs::rename(part, target) {
        if let Err(restore) = fs::rename(&backup, target) {
            return Err(format!(
                "落盘失败：{error}；原文件保存在 {}，恢复失败：{restore}",
                backup.display()
            ));
        }
        return Err(format!("落盘失败，原文件已恢复：{error}"));
    }
    let _ = fs::remove_file(backup);
    Ok(())
}

fn verify_sha256(path: &Path, expected: &str, control: &AtomicU8) -> Result<bool, String> {
    use sha2::{Digest, Sha256};
    use std::io::Read;
    let mut file = fs::File::open(path).map_err(|e| e.to_string())?;
    let mut hasher = Sha256::new();
    let mut buffer = vec![0u8; 1024 * 1024];
    loop {
        if control.load(Ordering::Relaxed) != 0 {
            return Ok(false);
        }
        let count = file.read(&mut buffer).map_err(|e| e.to_string())?;
        if count == 0 {
            break;
        }
        hasher.update(&buffer[..count]);
    }
    Ok(format!("{:x}", hasher.finalize()).eq_ignore_ascii_case(expected))
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::Read;
    use std::net::TcpListener;

    #[test]
    fn centered_task_metadata_uses_the_full_column_width() {
        let ctx = eframe::egui::Context::default();
        let output = ctx.run(eframe::egui::RawInput::default(), |ctx| {
            eframe::egui::CentralPanel::default().show(ctx, |ui| {
                let response = centered_cell_label(ui, "3.6 GiB", eframe::egui::vec2(180.0, 40.0));
                assert!((response.rect.width() - 180.0).abs() < 0.1);
            });
        });
        assert!(!output.shapes.is_empty());
    }

    #[test]
    fn empty_downloads_renders() {
        let ctx = eframe::egui::Context::default();
        let output = ctx.run(eframe::egui::RawInput::default(), |ctx| {
            eframe::egui::CentralPanel::default().show(ctx, empty_downloads);
        });
        assert!(!output.shapes.is_empty());
    }

    #[test]
    fn empty_task_list_renders_without_task_controls() {
        let mut downloads = Downloads::default();
        downloads.tasks.clear();
        let ctx = eframe::egui::Context::default();
        let output = ctx.run(eframe::egui::RawInput::default(), |ctx| {
            eframe::egui::CentralPanel::default().show(ctx, |ui| downloads.show(ui));
        });
        assert!(!output.shapes.is_empty());
    }

    #[test]
    fn state_colors_distinguish_outcomes() {
        for dark in [false, true] {
            assert_ne!(
                state_color(State::Complete, dark),
                state_color(State::Failed, dark)
            );
            assert_ne!(
                state_color(State::Downloading, dark),
                state_color(State::Paused, dark)
            );
            assert_eq!(
                state_color(State::Failed, dark),
                state_color(State::Interrupted, dark)
            );
            assert_ne!(
                state_background(State::Complete, dark),
                state_background(State::Failed, dark)
            );
        }
    }

    #[test]
    fn selected_delete_confirmation_renders_as_modal() {
        let mut downloads = Downloads {
            confirm_selected_delete: true,
            ..Default::default()
        };
        let ctx = eframe::egui::Context::default();
        let output = ctx.run(eframe::egui::RawInput::default(), |ctx| {
            eframe::egui::CentralPanel::default().show(ctx, |ui| downloads.show(ui));
        });
        assert!(!output.shapes.is_empty());
    }

    #[test]
    fn single_delete_confirmation_renders_as_modal() {
        let mut downloads = Downloads::default();
        downloads.tasks.push(Task {
            id: 0,
            name: "model.safetensors".into(),
            url: String::new(),
            target: PathBuf::from("model.safetensors"),
            state: State::Complete,
            received: 1,
            total: Some(1),
            sha256: None,
            overwrite: false,
            chunk_threads: 1,
            error: None,
            speed: 0.0,
        });
        downloads.pending_delete = Some(0);
        let ctx = eframe::egui::Context::default();
        let output = ctx.run(eframe::egui::RawInput::default(), |ctx| {
            eframe::egui::CentralPanel::default().show(ctx, |ui| downloads.show(ui));
        });
        assert!(!output.shapes.is_empty());
    }

    #[test]
    fn table_sort_headers_toggle_and_order_tasks() {
        let task = Task {
            id: 0,
            name: "a".into(),
            url: String::new(),
            target: PathBuf::new(),
            state: State::Paused,
            received: 25,
            total: Some(100),
            sha256: None,
            overwrite: false,
            chunk_threads: 1,
            error: None,
            speed: 10.0,
        };
        let mut second = task.clone();
        second.name = "b".into();
        second.state = State::Complete;
        second.received = 100;
        second.speed = 2.0;
        let tasks = vec![task, second];
        let mut view = TaskView {
            query: " B ".into(),
            ..Default::default()
        };
        assert_eq!(view.indices(&tasks), vec![1]);
        view.filter = 3;
        assert!(view.indices(&tasks).is_empty());
        view.filter = 0;
        view.query.clear();
        view.sort_by_column(4);
        assert_eq!(view.indices(&tasks), vec![0, 1]);
        view.sort_by_column(4);
        assert_eq!(view.indices(&tasks), vec![1, 0]);
        view.sort_by_column(5);
        assert!(!view.descending);
        assert_eq!(view.indices(&tasks), vec![1, 0]);
        view.sort_by_column(3);
        assert_eq!(view.indices(&tasks), vec![1, 0]);
    }

    #[test]
    fn restores_saved_sort_preferences() {
        let mut downloads = Downloads::default();
        downloads.columns.sort = 5;
        downloads.columns.descending = true;
        downloads.restore_sort();
        assert_eq!(downloads.sort_preferences(), (5, true));
        downloads.columns.sort = usize::MAX;
        downloads.restore_sort();
        assert_eq!(downloads.sort_preferences(), (5, true));
    }

    #[test]
    fn detects_web_responses_before_placement() {
        assert!(is_error_content_type("Application/JSON; charset=utf-8"));
        assert!(is_error_content_type("text/html"));
        assert!(!is_error_content_type("application/octet-stream"));
        let path = std::env::temp_dir().join(format!("aicraft-html-test-{}", std::process::id()));
        fs::write(&path, "\u{feff}  <!DOCTYPE HTML><html>").unwrap();
        assert!(is_html_file(&path).unwrap());
        fs::write(&path, b"model weights").unwrap();
        assert!(!is_html_file(&path).unwrap());
        fs::write(&path, br#"{"error":"not found"}"#).unwrap();
        assert!(is_json_response(&path, 21).unwrap());
        fs::write(&path, b"[binary").unwrap();
        assert!(!is_json_response(&path, 7).unwrap());
        fs::remove_file(path).unwrap();
    }

    #[test]
    fn mirror_changes_only_hugging_face_host() {
        assert_eq!(
            hf_mirror_url("https://huggingface.co/org/repo/resolve/main/a%20b.bin"),
            "https://hf-mirror.com/org/repo/resolve/main/a%20b.bin"
        );
        assert_eq!(
            hf_mirror_url("https://example.com/a"),
            "https://example.com/a"
        );
    }

    #[test]
    fn overwrite_restores_original_when_placement_fails() {
        let root =
            std::env::temp_dir().join(format!("aicraft-placement-test-{}", std::process::id()));
        fs::create_dir_all(&root).unwrap();
        let target = root.join("model.bin");
        let part = root.join("model.part");
        fs::write(&target, b"original").unwrap();
        assert!(place_download(&part, &target, false).is_err());
        assert!(place_download(&part, &target, true).is_err());
        assert_eq!(fs::read(&target).unwrap(), b"original");
        fs::write(&part, b"replacement").unwrap();
        place_download(&part, &target, true).unwrap();
        assert_eq!(fs::read(target).unwrap(), b"replacement");
        fs::remove_dir_all(root).unwrap();
    }

    #[tokio::test]
    async fn retries_temporary_status_and_resumes_partial_file() {
        let listener = TcpListener::bind("127.0.0.1:0").unwrap();
        let address = listener.local_addr().unwrap();
        let server = std::thread::spawn(move || {
            for attempt in 0..2 {
                let (mut stream, _) = listener.accept().unwrap();
                let mut buffer = [0; 4096];
                let count = stream.read(&mut buffer).unwrap();
                let request = String::from_utf8_lossy(&buffer[..count]).to_lowercase();
                assert!(request.contains("range: bytes=3-"));
                if attempt == 0 {
                    stream.write_all(b"HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n").unwrap();
                } else {
                    stream.write_all(b"HTTP/1.1 206 Partial Content\r\nContent-Length: 3\r\nContent-Range: bytes 3-5/6\r\nETag: \"v1\"\r\nConnection: close\r\n\r\ndef").unwrap();
                }
            }
        });
        let directory =
            std::env::temp_dir().join(format!("aicraft-retry-test-{}", std::process::id()));
        fs::create_dir_all(&directory).unwrap();
        let target = directory.join("model.bin");
        fs::write(partial(&target), b"abc").unwrap();
        fs::write(tag_file(&target), "\"v1\"").unwrap();
        let task = Task {
            id: 0,
            name: "model.bin".into(),
            url: format!("http://{address}/model"),
            target: target.clone(),
            state: State::Queued,
            received: 3,
            total: Some(6),
            sha256: None,
            overwrite: false,
            chunk_threads: 4,
            error: None,
            speed: 0.0,
        };
        let (tx, rx) = mpsc::channel();
        assert_eq!(
            transfer_with_retries(0, &task, &AtomicU8::new(0), &tx)
                .await
                .unwrap(),
            State::Complete
        );
        assert!(matches!(rx.try_recv(), Ok(Event::Retrying(0, 1))));
        assert_eq!(fs::read(target).unwrap(), b"abcdef");
        server.join().unwrap();
        fs::remove_dir_all(directory).unwrap();
    }

    #[tokio::test]
    async fn permanent_http_errors_are_not_retried() {
        let listener = TcpListener::bind("127.0.0.1:0").unwrap();
        let address = listener.local_addr().unwrap();
        let server = std::thread::spawn(move || {
            let (mut stream, _) = listener.accept().unwrap();
            let mut buffer = [0; 4096];
            let received = stream.read(&mut buffer).unwrap();
            assert!(received > 0, "expected an HTTP request from the client");
            stream
                .write_all(
                    b"HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n",
                )
                .unwrap();
        });
        let task = Task {
            id: 0,
            name: "model.bin".into(),
            url: format!("http://{address}/model"),
            target: std::env::temp_dir().join(format!(
                "aicraft-unused-retry-test-{}.bin",
                std::process::id()
            )),
            state: State::Queued,
            received: 0,
            total: None,
            sha256: None,
            overwrite: false,
            chunk_threads: 4,
            error: None,
            speed: 0.0,
        };
        let (tx, rx) = mpsc::channel();
        assert!(transfer_with_retries(0, &task, &AtomicU8::new(0), &tx)
            .await
            .unwrap_err()
            .contains("403"));
        assert!(matches!(
            rx.try_recv(),
            Err(mpsc::TryRecvError::Empty) | Err(mpsc::TryRecvError::Disconnected)
        ));
        server.join().unwrap();
    }

    #[test]
    fn disk_space_accounts_for_resumed_bytes() {
        assert_eq!(required_space(100, 40), 60);
        assert_eq!(required_space(100, 120), 0);
        assert!(ensure_space(60, 60).is_ok());
        assert!(ensure_space(59, 60).is_err());
        assert!(check_space(&std::env::temp_dir(), 0).is_ok());
    }

    #[test]
    fn deleting_records_can_preserve_or_remove_local_files() {
        let root = std::env::temp_dir().join(format!("aicraft-delete-test-{}", std::process::id()));
        fs::create_dir_all(&root).unwrap();
        let target = root.join("model.bin");
        fs::write(&target, b"model").unwrap();
        let task = Task {
            id: 0,
            name: "model.bin".into(),
            url: String::new(),
            target: target.clone(),
            state: State::Complete,
            received: 5,
            total: Some(5),
            sha256: None,
            overwrite: false,
            chunk_threads: 4,
            error: None,
            speed: 0.0,
        };
        let (tx, rx) = mpsc::channel();
        let mut downloads = Downloads {
            tasks: vec![task.clone(), task],
            directory: root.display().to_string(),
            concurrency: 1,
            chunk_threads: 4,
            hf_mirror: false,
            credentials: crate::search::Credentials::default(),
            columns: crate::settings::TaskColumns::default(),
            history: root.join("tasks.json"),
            controls: HashMap::new(),
            tx,
            rx,
            message: None,
            confirm_cancel_all: false,
            pending_delete: None,
            delete_local: false,
            deleting: false,
            conflicts: Vec::new(),
            conflict_name: String::new(),
            view: TaskView::default(),
            confirm_selected_delete: false,

            marquee: None,
            last_history_save: Instant::now(),
        };
        downloads.delete_task(0, false);
        assert!(target.is_file());
        assert_eq!(downloads.tasks.len(), 1);
        downloads.delete_task(0, true);
        let event = downloads
            .rx
            .recv_timeout(std::time::Duration::from_secs(5))
            .unwrap();
        downloads.tx.send(event).unwrap();
        downloads.poll(&eframe::egui::Context::default());
        assert!(!target.exists());
        assert!(downloads.tasks.is_empty());
        fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn deleting_selected_records_can_remove_local_files() {
        let root = std::env::temp_dir().join(format!(
            "aicraft-delete-selected-test-{}",
            std::process::id()
        ));
        fs::create_dir_all(&root).unwrap();
        let mut tasks = Vec::new();
        for name in ["first.bin", "second.bin"] {
            let target = root.join(name);
            fs::write(&target, b"model").unwrap();
            tasks.push(Task {
                id: 0,
                name: name.into(),
                url: String::new(),
                target,
                state: State::Complete,
                received: 5,
                total: Some(5),
                sha256: None,
                overwrite: false,
                chunk_threads: 4,
                error: None,
                speed: 0.0,
            });
        }
        let (tx, rx) = mpsc::channel();
        let mut downloads = Downloads {
            tasks,
            directory: root.display().to_string(),
            concurrency: 1,
            chunk_threads: 4,
            hf_mirror: false,
            credentials: crate::search::Credentials::default(),
            columns: crate::settings::TaskColumns::default(),
            history: root.join("tasks.json"),
            controls: HashMap::new(),
            tx,
            rx,
            message: None,
            confirm_cancel_all: false,
            pending_delete: None,
            delete_local: false,
            deleting: false,
            conflicts: Vec::new(),
            conflict_name: String::new(),
            view: TaskView::default(),
            confirm_selected_delete: false,

            marquee: None,
            last_history_save: Instant::now(),
        };
        downloads.view.selected.extend([0, 1]);
        let targets: Vec<_> = downloads
            .tasks
            .iter()
            .map(|task| task.target.clone())
            .collect();
        downloads.delete_selected_records(true);
        let event = downloads
            .rx
            .recv_timeout(std::time::Duration::from_secs(5))
            .unwrap();
        downloads.tx.send(event).unwrap();
        downloads.poll(&eframe::egui::Context::default());
        assert!(downloads.tasks.is_empty());
        assert!(targets.iter().all(|target| !target.exists()));
        fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn global_actions_preserve_completed_and_active_indices() {
        let root = std::env::temp_dir().join(format!("aicraft-global-test-{}", std::process::id()));
        let (tx, rx) = mpsc::channel();
        let tasks = [
            State::Complete,
            State::Downloading,
            State::Queued,
            State::Failed,
        ]
        .into_iter()
        .enumerate()
        .map(|(i, state)| Task {
            id: i as u64 + 1,
            name: i.to_string(),
            url: String::new(),
            target: root.join(i.to_string()),
            state,
            received: 0,
            total: None,
            sha256: None,
            overwrite: false,
            chunk_threads: 4,
            error: None,
            speed: 0.0,
        })
        .collect();
        let control = Arc::new(AtomicU8::new(0));
        let mut downloads = Downloads {
            tasks,
            directory: root.display().to_string(),
            concurrency: 1,
            chunk_threads: 4,
            hf_mirror: false,
            credentials: crate::search::Credentials::default(),
            columns: crate::settings::TaskColumns::default(),
            history: root.join("tasks.json"),
            controls: HashMap::from([(2, control.clone())]),
            tx,
            rx,
            message: None,
            confirm_cancel_all: false,
            pending_delete: None,
            delete_local: false,
            deleting: false,
            conflicts: Vec::new(),
            conflict_name: String::new(),
            view: TaskView::default(),
            confirm_selected_delete: false,

            marquee: None,
            last_history_save: Instant::now(),
        };
        downloads.view.filter = 5;
        assert_eq!(downloads.view.indices(&downloads.tasks), vec![3]);
        downloads.view.filter = 0;
        downloads.view.sort = 1;
        assert_eq!(downloads.view.indices(&downloads.tasks).len(), 4);
        downloads.pause_all();
        assert_eq!(control.load(Ordering::Relaxed), 1);
        assert_eq!(downloads.tasks[2].state, State::Paused);
        downloads.clear_completed();
        assert_eq!(
            downloads.tasks.len(),
            3,
            "completed tasks can be cleared while another task downloads"
        );
        assert_eq!(downloads.tasks[0].id, 2, "active task keeps its identity");
        downloads.cancel_all();
        assert_eq!(control.load(Ordering::Relaxed), 2);
        assert_eq!(downloads.tasks[0].state, State::Downloading);
        assert_eq!(downloads.tasks[1].state, State::Cancelled);
        assert_eq!(downloads.tasks[2].state, State::Cancelled);
        downloads.controls.clear();
        downloads.clear_completed();
        assert_eq!(downloads.tasks.len(), 3);
        downloads.tasks[0].state = State::Downloading;
        let active_id = downloads.tasks[0].id;
        assert_eq!(active_id, 2);
        let stop = Arc::new(AtomicU8::new(0));
        downloads.controls.insert(active_id, stop.clone());
        let tx = downloads.tx.clone();
        let worker = std::thread::spawn(move || {
            while stop.load(Ordering::Relaxed) == 0 {
                std::thread::sleep(std::time::Duration::from_millis(10));
            }
            tx.send(Event::Progress(active_id, 42, Some(100), 0.0))
                .unwrap();
            tx.send(Event::Finished(active_id, State::Paused, None))
                .unwrap();
        });
        downloads.shutdown();
        worker.join().unwrap();
        assert_eq!(downloads.tasks[0].state, State::Interrupted);
        assert_eq!(downloads.tasks[0].received, 42);
        let saved: Vec<Task> =
            serde_json::from_slice(&fs::read(&downloads.history).unwrap()).unwrap();
        assert_eq!(saved[0].state, State::Interrupted);
        fs::remove_dir_all(root).unwrap();
    }

    #[test]
    fn deleting_a_record_while_another_task_downloads_keeps_worker_bound_to_its_task() {
        let root = temp_root("delete-while-active");
        let mut downloads = test_downloads(&root);
        downloads.deleting = false;
        downloads.tasks.push(test_task(
            "first.safetensors",
            root.join("first.safetensors"),
            State::Paused,
            None,
        ));
        downloads.tasks.push(test_task(
            "second.safetensors",
            root.join("second.safetensors"),
            State::Downloading,
            None,
        ));
        downloads.tasks.push(test_task(
            "third.safetensors",
            root.join("third.safetensors"),
            State::Complete,
            None,
        ));
        let active_id = downloads.tasks[1].id;
        let control = Arc::new(AtomicU8::new(0));
        downloads.controls.insert(active_id, control);
        assert!(
            downloads.can_delete_task(0),
            "idle records can be deleted while another task downloads"
        );
        assert!(!downloads.can_delete_task(1), "active task is protected");
        assert!(downloads.can_delete_task(2));
        downloads.view.selected.insert(1);
        assert!(
            !downloads.can_delete_selected(),
            "selection containing the active task cannot be deleted"
        );
        downloads.view.selected.clear();
        downloads.delete_task(1, false);
        assert_eq!(downloads.tasks.len(), 3, "active task cannot be deleted");
        downloads.delete_task(0, false);
        assert_eq!(downloads.tasks.len(), 2);
        assert_eq!(downloads.tasks[0].id, active_id);
        downloads
            .tx
            .send(Event::Progress(active_id, 64, Some(128), 0.0))
            .unwrap();
        downloads
            .tx
            .send(Event::Finished(active_id, State::Complete, None))
            .unwrap();
        downloads.poll(&eframe::egui::Context::default());
        assert_eq!(downloads.tasks[0].received, 64);
        assert_eq!(downloads.tasks[0].state, State::Complete);
        assert!(downloads.controls.is_empty());
        fs::remove_dir_all(root).unwrap();
    }

    #[tokio::test]
    #[ignore = "requires AICRAFT_TEST_DOWNLOAD_URL and network"]
    async fn public_download_starts() {
        let original = std::env::var("AICRAFT_TEST_DOWNLOAD_URL").unwrap();
        let response = reqwest::Client::new()
            .get(download_url(&original))
            .send()
            .await
            .unwrap();
        let status = response.status();
        assert!(status.is_success(), "HTTP {status}");
        let mut response = response;
        let chunk = response.chunk().await.unwrap().expect("empty response");
        assert!(!chunk.is_empty());
        println!("HTTP {status}, received {} bytes", chunk.len());
    }

    #[test]
    fn marquee_selection_selects_rows_intersected_by_drag_rectangle() {
        use eframe::egui::{pos2, vec2, Rect};
        let rows = vec![
            (0, Rect::from_min_size(pos2(0.0, 100.0), vec2(100.0, 50.0))),
            (1, Rect::from_min_size(pos2(0.0, 152.0), vec2(100.0, 50.0))),
            (2, Rect::from_min_size(pos2(0.0, 204.0), vec2(100.0, 50.0))),
        ];
        let empty = HashSet::new();
        assert_eq!(
            marquee_selection(pos2(50.0, 300.0), pos2(50.0, 160.0), &empty, &rows),
            HashSet::from([1, 2]),
            "rectangle crossing two rows selects exactly those rows"
        );
        assert_eq!(
            marquee_selection(pos2(200.0, 300.0), pos2(200.0, 100.0), &empty, &rows),
            HashSet::new(),
            "rectangle outside rows selects nothing"
        );
        assert_eq!(
            marquee_selection(
                pos2(50.0, 230.0),
                pos2(50.0, 206.0),
                &HashSet::from([0]),
                &rows
            ),
            HashSet::from([0, 2]),
            "additive drag preserves existing selection"
        );
        assert_eq!(
            marquee_selection(pos2(50.0, 320.0), pos2(50.0, 320.0), &empty, &rows),
            HashSet::new(),
            "zero-size rectangle on blank space selects nothing"
        );
    }

    #[test]
    fn marquee_drag_from_blank_area_selects_rows_it_crosses() {
        let root = temp_root("marquee-ui");
        let ctx = eframe::egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut downloads = test_downloads(&root);
        downloads.deleting = false;
        downloads.columns.table_view = true;
        downloads.tasks.push(test_task(
            "task-a.safetensors",
            root.join("task-a.safetensors"),
            State::Paused,
            None,
        ));
        downloads.tasks.push(test_task(
            "task-b.safetensors",
            root.join("task-b.safetensors"),
            State::Paused,
            None,
        ));
        let screen = eframe::egui::Rect::from_min_size(
            eframe::egui::Pos2::ZERO,
            eframe::egui::vec2(1200.0, 900.0),
        );
        let run = |downloads: &mut Downloads, events: Vec<eframe::egui::Event>| {
            ctx.run(
                eframe::egui::RawInput {
                    screen_rect: Some(screen),
                    events,
                    ..Default::default()
                },
                |ctx| {
                    eframe::egui::CentralPanel::default().show(ctx, |ui| downloads.show(ui));
                },
            )
        };
        let output = run(&mut downloads, vec![]);
        let first =
            find_download_text_center(&output, "task-a.safetensors").expect("first row rendered");
        let second =
            find_download_text_center(&output, "task-b.safetensors").expect("second row rendered");
        let start = eframe::egui::pos2(first.x, second.y + 250.0);
        let button = |pos, pressed| eframe::egui::Event::PointerButton {
            pos,
            button: eframe::egui::PointerButton::Primary,
            pressed,
            modifiers: eframe::egui::Modifiers::default(),
        };
        run(
            &mut downloads,
            vec![eframe::egui::Event::PointerMoved(start)],
        );
        run(&mut downloads, vec![button(start, true)]);
        let drag_output = run(
            &mut downloads,
            vec![eframe::egui::Event::PointerMoved(first)],
        );
        assert_eq!(
            downloads.view.selected,
            HashSet::from([0, 1]),
            "selection should follow the rectangle while dragging"
        );
        assert!(
            drag_output.shapes.iter().any(|clipped| {
                matches!(&clipped.shape, eframe::egui::epaint::Shape::Rect(rect) if rect.fill.a() == 48)
            }),
            "marquee overlay is drawn while dragging"
        );
        run(&mut downloads, vec![button(first, false)]);
        assert!(downloads.marquee.is_none(), "drag ends on release");
        assert_eq!(downloads.view.selected, HashSet::from([0, 1]));
        fs::remove_dir_all(&root).unwrap();
    }

    #[test]
    fn filenames_are_normalized() {
        assert_eq!(
            safe_name("weights/model.gguf").as_deref(),
            Some("model.gguf")
        );
        assert!(safe_name("CON.bin").is_none());
        assert!(safe_name("bad:name").is_none());
    }

    fn test_model_file(path: &str, sha256: Option<&str>) -> ModelFile {
        ModelFile {
            source: crate::search::Source::Civitai,
            model: "anima".into(),
            repository: "anima".into(),
            path: path.into(),
            size: Some(32),
            sha256: sha256.map(str::to_owned),
            downloads: 0,
            url: format!("https://example.com/{path}"),
            relevance: 100,
        }
    }

    fn test_downloads(root: &Path) -> Downloads {
        let (tx, rx) = mpsc::channel();
        Downloads {
            tasks: Vec::new(),
            directory: root.display().to_string(),
            concurrency: 1,
            chunk_threads: 4,
            hf_mirror: false,
            credentials: crate::search::Credentials::default(),
            columns: crate::settings::TaskColumns::default(),
            history: root.join("tasks.json"),
            controls: HashMap::new(),
            tx,
            rx,
            message: None,
            confirm_cancel_all: false,
            pending_delete: None,
            delete_local: false,
            deleting: true,
            conflicts: Vec::new(),
            conflict_name: String::new(),
            view: TaskView::default(),
            confirm_selected_delete: false,

            marquee: None,
            last_history_save: Instant::now(),
        }
    }

    fn temp_root(label: &str) -> PathBuf {
        let root = std::env::temp_dir().join(format!(
            "aicraft-{label}-{}-{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        fs::create_dir_all(&root).unwrap();
        root
    }

    fn test_task(name: &str, target: PathBuf, state: State, sha256: Option<&str>) -> Task {
        Task {
            id: next_task_id(),
            name: name.into(),
            url: String::new(),
            target,
            state,
            received: 0,
            total: Some(32),
            sha256: sha256.map(str::to_owned),
            overwrite: false,
            chunk_threads: 4,
            error: None,
            speed: 0.0,
        }
    }

    #[test]
    fn duplicate_paused_task_prompts_and_suffixes_iteratively() {
        let root = temp_root("conflict-active");
        let mut downloads = test_downloads(&root);
        downloads.tasks.push(test_task(
            "anima.safetensors",
            root.join("anima.safetensors"),
            State::Paused,
            Some("abc"),
        ));
        downloads.enqueue(vec![test_model_file("anima.safetensors", Some("abc"))]);
        assert_eq!(
            downloads.tasks.len(),
            1,
            "duplicate must wait for user confirmation instead of starting"
        );
        assert_eq!(downloads.conflicts.len(), 1);
        assert_eq!(downloads.conflicts[0].kind, ConflictKind::ActiveTask);
        assert_eq!(downloads.conflict_name, "anima(1).safetensors");
        downloads.resolve_conflict(2);
        assert_eq!(downloads.tasks.len(), 2);
        assert_eq!(downloads.tasks[1].name, "anima(1).safetensors");
        assert_eq!(downloads.tasks[1].target, root.join("anima(1).safetensors"));
        assert!(downloads.conflicts.is_empty());
        downloads.enqueue(vec![test_model_file("anima.safetensors", Some("abc"))]);
        assert_eq!(downloads.conflicts.len(), 1);
        assert_eq!(downloads.conflict_name, "anima(2).safetensors");
        downloads.resolve_conflict(0);
        assert_eq!(downloads.tasks.len(), 2);
        assert!(downloads.conflicts.is_empty());
        fs::remove_dir_all(&root).unwrap();
    }

    #[test]
    fn existing_files_get_next_numbered_name_and_allow_overwrite() {
        let root = temp_root("conflict-files");
        let mut downloads = test_downloads(&root);
        fs::write(root.join("model.safetensors"), b"old").unwrap();
        fs::write(root.join("model(1).safetensors"), b"older").unwrap();
        downloads.enqueue(vec![test_model_file("model.safetensors", None)]);
        assert_eq!(downloads.conflicts.len(), 1);
        assert_eq!(downloads.conflicts[0].kind, ConflictKind::ExistingFile);
        assert_eq!(downloads.conflict_name, "model(2).safetensors");
        downloads.resolve_conflict(0);
        assert!(downloads.tasks.is_empty());
        downloads.enqueue(vec![test_model_file("model.safetensors", None)]);
        assert_eq!(downloads.conflict_name, "model(2).safetensors");
        downloads.resolve_conflict(1);
        assert_eq!(downloads.tasks.len(), 1);
        assert_eq!(downloads.tasks[0].target, root.join("model.safetensors"));
        assert!(downloads.tasks[0].overwrite);
        fs::remove_dir_all(&root).unwrap();
    }

    #[test]
    fn same_model_hash_from_another_source_prompts_for_rename() {
        let root = temp_root("conflict-hash");
        let mut downloads = test_downloads(&root);
        downloads.tasks.push(test_task(
            "anima-base-v1.0.safetensors",
            root.join("anima-base-v1.0.safetensors"),
            State::Paused,
            Some("BD43B7CFFE1ED1153D9C41E7BEB2F18CB1273EAFBAA3AF3EDD6A173DC90A006E"),
        ));
        downloads.enqueue(vec![test_model_file(
            "anima-civitai.safetensors",
            Some("bd43b7cffe1ed1153d9c41e7beb2f18cb1273eafbaa3af3edd6a173dc90a006e"),
        )]);
        assert_eq!(downloads.tasks.len(), 1);
        assert_eq!(downloads.conflicts.len(), 1);
        assert_eq!(downloads.conflicts[0].kind, ConflictKind::SameModel);
        assert_eq!(downloads.conflict_name, "anima-civitai(1).safetensors");
        downloads.resolve_conflict(1);
        assert_eq!(
            downloads.conflicts.len(),
            1,
            "overwrite is not offered for duplicate tasks"
        );
        downloads.resolve_conflict(2);
        assert_eq!(downloads.tasks.len(), 2);
        assert_eq!(
            downloads.tasks[1].target,
            root.join("anima-civitai(1).safetensors")
        );
        fs::remove_dir_all(&root).unwrap();
    }

    #[test]
    fn numbered_names_increment_existing_suffix_and_keep_extensions() {
        assert_eq!(
            split_extension("model.safetensors"),
            ("model", ".safetensors")
        );
        assert_eq!(split_extension("archive.tar.gz"), ("archive.tar", ".gz"));
        assert_eq!(split_extension("noext"), ("noext", ""));
        assert_eq!(trailing_number("model"), ("model", 1));
        assert_eq!(trailing_number("model(1)"), ("model", 2));
        assert_eq!(trailing_number("model(x)"), ("model(x)", 1));
        let root = temp_root("conflict-number");
        let mut downloads = test_downloads(&root);
        fs::write(root.join("model(1).safetensors"), b"x").unwrap();
        fs::write(root.join("model(2).safetensors"), b"x").unwrap();
        downloads.enqueue(vec![test_model_file("model(1).safetensors", None)]);
        assert_eq!(downloads.conflict_name, "model(3).safetensors");
        fs::remove_dir_all(&root).unwrap();
    }

    #[test]
    fn conflict_prompt_renders_as_modal_with_rename_suggestion() {
        let root = temp_root("conflict-modal");
        let mut downloads = test_downloads(&root);
        fs::write(root.join("model.safetensors"), b"old").unwrap();
        downloads.enqueue(vec![test_model_file("model.safetensors", None)]);
        assert_eq!(downloads.conflicts.len(), 1);
        let ctx = eframe::egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let input = || eframe::egui::RawInput {
            screen_rect: Some(eframe::egui::Rect::from_min_size(
                eframe::egui::Pos2::ZERO,
                eframe::egui::vec2(1000.0, 700.0),
            )),
            ..Default::default()
        };
        // Modal areas settle their layout on the first frame; inspect the second.
        let _ = ctx.run(input(), |ctx| {
            eframe::egui::CentralPanel::default().show(ctx, |ui| downloads.show(ui));
        });
        let output = ctx.run(input(), |ctx| {
            eframe::egui::CentralPanel::default().show(ctx, |ui| downloads.show(ui));
        });
        fn collect(shape: &eframe::egui::epaint::Shape, out: &mut Vec<String>) {
            match shape {
                eframe::egui::epaint::Shape::Text(shape) => {
                    out.push(shape.galley.text().to_owned())
                }
                eframe::egui::epaint::Shape::Vec(shapes) => {
                    for shape in shapes {
                        collect(shape, out);
                    }
                }
                _ => {}
            }
        }
        let mut texts = Vec::new();
        for clipped in &output.shapes {
            collect(&clipped.shape, &mut texts);
        }
        assert!(
            texts.iter().any(|text| text == "目标文件已存在"),
            "modal heading missing from rendered text: {texts:?}"
        );
        assert!(
            texts.iter().any(|text| text == "仍然下载"),
            "rename button missing from rendered text: {texts:?}"
        );
        assert!(
            texts.iter().any(|text| text == "model(1).safetensors"),
            "suggested name missing from rendered text: {texts:?}"
        );
        fs::remove_dir_all(&root).unwrap();
    }

    #[test]
    fn checks_file_hash() {
        let path = std::env::temp_dir().join(format!("aicraft-hash-test-{}", std::process::id()));
        fs::write(&path, b"abc").unwrap();
        let control = AtomicU8::new(0);
        assert!(verify_sha256(
            &path,
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
            &control
        )
        .unwrap());
        assert!(!verify_sha256(&path, &"0".repeat(64), &control).unwrap());
        fs::remove_file(path).unwrap();
    }

    #[test]
    fn finish_download_removes_etag_after_sha256_verification() {
        let directory = std::env::temp_dir().join(format!(
            "aicraft-etag-test-{}-{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        fs::create_dir_all(&directory).unwrap();
        let target = directory.join("model.bin");
        fs::write(partial(&target), b"abc").unwrap();
        fs::write(tag_file(&target), "\"v1\"").unwrap();
        let task = Task {
            id: 0,
            name: "model.bin".into(),
            url: "https://example.com/model".into(),
            target: target.clone(),
            state: State::Downloading,
            received: 3,
            total: Some(3),
            sha256: Some("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad".into()),
            overwrite: false,
            chunk_threads: 1,
            error: None,
            speed: 0.0,
        };
        assert_eq!(
            finish_download(&task, &AtomicU8::new(0)).unwrap(),
            State::Complete
        );
        assert_eq!(fs::read(&target).unwrap(), b"abc");
        assert!(!tag_file(&target).exists(), "etag file should be removed");
        assert!(!partial(&target).exists());
        fs::remove_file(&target).unwrap();
        fs::remove_dir(&directory).unwrap();
    }

    #[tokio::test]
    async fn resumes_ranges_in_parallel() {
        let listener = TcpListener::bind("127.0.0.1:0").unwrap();
        let address = listener.local_addr().unwrap();
        let total = 16 * 1024 * 1024u64;
        let server = std::thread::spawn(move || {
            let mut connections = Vec::new();
            for _ in 0..4 {
                let (mut stream, _) = listener.accept().unwrap();
                connections.push(std::thread::spawn(move || {
                    let mut buffer = [0; 4096];
                    let n = stream.read(&mut buffer).unwrap();
                    let request = String::from_utf8_lossy(&buffer[..n]).to_lowercase();
                    let range = request.lines().find_map(|line| line.strip_prefix("range: bytes=")).unwrap();
                    let (start, end) = range.split_once('-').unwrap();
                    let start: u64 = start.parse().unwrap();
                    let end: u64 = end.parse().unwrap();
                    let length = end - start + 1;
                    write!(stream, "HTTP/1.1 206 Partial Content\r\nContent-Length: {length}\r\nContent-Range: bytes {start}-{end}/{total}\r\nETag: \"v1\"\r\nConnection: close\r\n\r\n").unwrap();
                    let chunk = [b'x'; 8192];
                    let mut left = length;
                    while left > 0 {
                        let size = left.min(chunk.len() as u64) as usize;
                        if stream.write_all(&chunk[..size]).is_err() { break; }
                        left -= size as u64;
                    }
                }));
            }
            for connection in connections {
                connection.join().unwrap();
            }
        });
        let directory =
            std::env::temp_dir().join(format!("aicraft-segments-test-{}", std::process::id()));
        fs::create_dir_all(&directory).unwrap();
        let task = Task {
            id: 0,
            name: "model.bin".into(),
            url: format!("http://{address}/model"),
            target: directory.join("model.bin"),
            state: State::Queued,
            received: 0,
            total: Some(total),
            sha256: None,
            overwrite: false,
            chunk_threads: 4,
            error: None,
            speed: 0.0,
        };
        ensure_data_dir(&task.target).unwrap();
        fs::write(
            segment_manifest(&task.target),
            serde_json::to_vec(&SegmentManifest {
                url: task.url.clone(),
                total,
                threads: 4,
                etag: "\"v1\"".into(),
            })
            .unwrap(),
        )
        .unwrap();
        fs::write(
            segment_path(&task.target, 0),
            vec![b'x'; (total / 4) as usize],
        )
        .unwrap();
        fs::write(segment_path(&task.target, 1), b"x").unwrap();
        let (tx, _rx) = mpsc::channel();
        let result = segmented(
            &reqwest::Client::new(),
            &task.url,
            &task,
            &AtomicU8::new(0),
            0,
            &tx,
            crate::search::Source::Direct,
            &crate::search::Credentials::default(),
        )
        .await;
        assert!(matches!(result, SegmentResult::Complete));
        assert_eq!(fs::metadata(partial(&task.target)).unwrap().len(), total);
        assert_eq!(
            finish_download(&task, &AtomicU8::new(0)).unwrap(),
            State::Complete
        );
        server.join().unwrap();
        fs::remove_file(task.target).unwrap();
        fs::remove_dir(directory).unwrap();
    }

    #[test]
    fn merge_segments_assembles_32_segments_in_parallel() {
        let threads = MAX_SEGMENT_THREADS;
        assert_eq!(threads, 32);
        // Uneven segment sizes slightly above the 2 MB copy buffer to exercise
        // multiple buffered reads per segment.
        let total = threads as u64 * 2_100_000 + 7;
        let directory = std::env::temp_dir().join(format!(
            "aicraft-merge-test-{}-{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        fs::create_dir_all(&directory).unwrap();
        let target = directory.join("model.bin");
        ensure_data_dir(&target).unwrap();
        for segment in 0..threads {
            let start = total * segment as u64 / threads as u64;
            let end = total * (segment as u64 + 1) / threads as u64;
            let bytes: Vec<u8> = (start..end).map(|offset| (offset % 251) as u8).collect();
            fs::write(segment_path(&target, segment), bytes).unwrap();
        }
        merge_segments(&target, total, threads).unwrap();
        let merged = fs::read(partial(&target)).unwrap();
        assert_eq!(merged.len() as u64, total);
        for (offset, byte) in merged.iter().enumerate() {
            assert_eq!(
                *byte,
                (offset as u64 % 251) as u8,
                "byte mismatch at offset {offset}"
            );
        }
        cleanup_segments(&target);
        fs::remove_file(partial(&target)).unwrap();
        fs::remove_dir(&directory).unwrap();
    }

    #[test]
    fn cleanup_segments_removes_high_index_segments_and_manifest() {
        let directory = std::env::temp_dir().join(format!(
            "aicraft-cleanup-test-{}-{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        fs::create_dir_all(&directory).unwrap();
        let target = directory.join("model.bin");
        ensure_data_dir(&target).unwrap();
        for segment in [0usize, 7, 8, 16, MAX_SEGMENT_THREADS - 1] {
            fs::write(segment_path(&target, segment), b"x").unwrap();
        }
        fs::write(segment_manifest(&target), b"{}").unwrap();
        cleanup_segments(&target);
        for segment in 0..MAX_SEGMENT_THREADS {
            assert!(
                !segment_path(&target, segment).exists(),
                "segment {segment} should be removed"
            );
        }
        assert!(!segment_manifest(&target).exists());
        assert!(
            !data_dir(&target).exists(),
            "empty hidden data directory should be removed"
        );
        fs::remove_dir(&directory).unwrap();
    }

    #[test]
    fn segment_data_directory_is_hidden_and_shared_safely() {
        let directory = std::env::temp_dir().join(format!(
            "aicraft-data-dir-test-{}-{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        ));
        fs::create_dir_all(&directory).unwrap();
        let first = directory.join("first.bin");
        let second = directory.join("second.bin");
        ensure_data_dir(&first).unwrap();
        let data = data_dir(&first);
        assert_eq!(data, directory.join(DATA_DIR_NAME));
        assert_eq!(data_dir(&second), data, "tasks share one data folder");
        #[cfg(windows)]
        assert!(
            hidden_path::is_hidden(&data),
            "data directory should carry the hidden attribute on Windows"
        );
        fs::write(segment_path(&first, 0), b"first").unwrap();
        fs::write(segment_manifest(&first), b"{}").unwrap();
        fs::write(segment_path(&second, 0), b"second").unwrap();
        cleanup_segments(&first);
        assert!(!segment_path(&first, 0).exists());
        assert!(!segment_manifest(&first).exists());
        assert!(
            data.exists(),
            "data directory stays while another task still has segments"
        );
        assert!(segment_path(&second, 0).exists());
        cleanup_segments(&second);
        assert!(
            !data.exists(),
            "data directory is removed after the last task cleans up"
        );
        fs::remove_dir(&directory).unwrap();
    }

    #[test]
    fn old_modelscope_tasks_use_sdk_links() {
        assert_eq!(
            download_url("https://modelscope.cn/models/owner/model/resolve/master/weights/model%20one.bin"),
            "https://modelscope.cn/api/v1/models/owner/model/repo?Revision=master&FilePath=weights%2Fmodel+one.bin"
        );
        let sdk = "https://www.modelscope.cn/api/v1/models/owner/model/repo?Revision=master&FilePath=weights%2Fmodel.bin";
        assert_eq!(download_url(sdk), sdk);
        assert_eq!(
            download_url("https://civitai.com/api/download/models/123"),
            "https://civitai.red/api/download/models/123"
        );
    }

    #[test]
    fn civitai_downloads_use_red_mirror_host() {
        assert_eq!(
            download_url(
                "https://civitai.com/api/download/models/123?type=Model&format=SafeTensor"
            ),
            "https://civitai.red/api/download/models/123?type=Model&format=SafeTensor"
        );
        assert_eq!(
            download_url("https://www.civitai.com/api/download/models/123"),
            "https://www.civitai.red/api/download/models/123"
        );
        let rewritten = download_url("https://civitai.com/api/download/models/123");
        assert_eq!(
            add_civitai_token(&rewritten, "secret").unwrap(),
            "https://civitai.red/api/download/models/123?token=secret"
        );
    }

    #[tokio::test]
    async fn civitai_login_redirect_reports_token_hint() {
        let listener = TcpListener::bind("127.0.0.1:0").unwrap();
        let address = listener.local_addr().unwrap();
        let server = std::thread::spawn(move || {
            for index in 0..2 {
                let (mut stream, _) = listener.accept().unwrap();
                let mut buffer = [0; 4096];
                let _ = stream.read(&mut buffer).unwrap();
                let response: &[u8] = if index == 0 {
                    b"HTTP/1.1 302 Found\r\nLocation: /login?reason=download-auth\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"
                } else {
                    b"HTTP/1.1 403 Forbidden\r\nContent-Type: text/html\r\nContent-Length: 5\r\nConnection: close\r\n\r\nlogin"
                };
                stream.write_all(response).unwrap();
            }
        });
        let directory =
            std::env::temp_dir().join(format!("aicraft-login-test-{}", std::process::id()));
        fs::create_dir_all(&directory).unwrap();
        let task = Task {
            id: 0,
            name: "model.safetensors".into(),
            url: format!("http://{address}/api/download/models/123"),
            target: directory.join("model.safetensors"),
            state: State::Queued,
            received: 0,
            total: Some(3),
            sha256: None,
            overwrite: false,
            chunk_threads: 1,
            error: None,
            speed: 0.0,
        };
        let (tx, _rx) = mpsc::channel();
        let error = transfer(0, &task, &AtomicU8::new(0), &tx)
            .await
            .unwrap_err()
            .message;
        server.join().unwrap();
        assert!(
            error.contains("Civitai") && error.contains("API 令牌"),
            "civitai login redirect should prompt for an API token, got: {error}"
        );
        fs::remove_dir_all(directory).unwrap();
    }

    #[tokio::test]
    async fn downloads_send_browser_user_agent() {
        let listener = TcpListener::bind("127.0.0.1:0").unwrap();
        let address = listener.local_addr().unwrap();
        let server = std::thread::spawn(move || {
            let (mut stream, _) = listener.accept().unwrap();
            let mut buffer = [0; 4096];
            let count = stream.read(&mut buffer).unwrap();
            let request = String::from_utf8_lossy(&buffer[..count]).to_lowercase();
            stream
                .write_all(b"HTTP/1.1 200 OK\r\nContent-Length: 3\r\nConnection: close\r\n\r\nabc")
                .unwrap();
            request
        });
        let directory =
            std::env::temp_dir().join(format!("aicraft-ua-test-{}", std::process::id()));
        fs::create_dir_all(&directory).unwrap();
        let target = directory.join("model.bin");
        let task = Task {
            id: 0,
            name: "model.bin".into(),
            url: format!("http://{address}/model"),
            target: target.clone(),
            state: State::Queued,
            received: 0,
            total: Some(3),
            sha256: None,
            overwrite: false,
            chunk_threads: 1,
            error: None,
            speed: 0.0,
        };
        let (tx, _rx) = mpsc::channel();
        let result = transfer(0, &task, &AtomicU8::new(0), &tx).await.unwrap();
        assert_eq!(result, State::Complete);
        let request = server.join().unwrap();
        assert!(
            request.contains("user-agent: mozilla/5.0"),
            "CDN may blacklist non-browser user agents, got request: {request}"
        );
        fs::remove_file(target).unwrap();
        fs::remove_dir(directory).unwrap();
    }

    #[tokio::test]
    async fn resumes_partial_file() {
        let listener = TcpListener::bind("127.0.0.1:0").unwrap();
        let address = listener.local_addr().unwrap();
        let server = std::thread::spawn(move || {
            let (mut stream, _) = listener.accept().unwrap();
            let mut buffer = [0; 4096];
            let count = stream.read(&mut buffer).unwrap();
            let request = String::from_utf8_lossy(&buffer[..count]).to_lowercase();
            assert!(request.contains("range: bytes=3-"));
            stream.write_all(b"HTTP/1.1 206 Partial Content\r\nContent-Length: 3\r\nContent-Range: bytes 3-5/6\r\nETag: \"v1\"\r\nConnection: close\r\n\r\ndef").unwrap();
        });
        let directory = std::env::temp_dir().join(format!("aicraft-test-{}", std::process::id()));
        fs::create_dir_all(&directory).unwrap();
        let target = directory.join("model.bin");
        fs::write(partial(&target), b"abc").unwrap();
        fs::write(tag_file(&target), "\"v1\"").unwrap();
        let task = Task {
            id: 0,
            name: "model.bin".into(),
            url: format!("http://{address}/model"),
            target: target.clone(),
            state: State::Queued,
            received: 3,
            total: Some(6),
            sha256: None,
            overwrite: false,
            chunk_threads: 4,
            error: None,
            speed: 0.0,
        };
        let (tx, _) = mpsc::channel();
        let result = transfer(0, &task, &AtomicU8::new(0), &tx).await.unwrap();
        assert_eq!(result, State::Complete);
        assert_eq!(fs::read(&target).unwrap(), b"abcdef");
        server.join().unwrap();
        fs::remove_file(target).unwrap();
        fs::remove_dir(directory).unwrap();
    }

    fn find_download_text_center(
        output: &eframe::egui::FullOutput,
        text: &str,
    ) -> Option<eframe::egui::Pos2> {
        output.shapes.iter().find_map(|clipped| {
            if let eframe::egui::epaint::Shape::Text(shape) = &clipped.shape {
                (shape.galley.text() == text).then(|| shape.pos + shape.galley.size() / 2.0)
            } else {
                None
            }
        })
    }

    fn has_download_filled_rect(
        output: &eframe::egui::FullOutput,
        color: eframe::egui::Color32,
    ) -> bool {
        output.shapes.iter().any(|clipped| {
            matches!(&clipped.shape, eframe::egui::epaint::Shape::Rect(rect) if rect.fill == color)
        })
    }

    #[test]
    fn task_rows_toggle_selection_on_row_click_without_selection_column() {
        let ctx = eframe::egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut downloads = Downloads::default();
        downloads.tasks.clear();
        downloads.tasks.push(Task {
            id: 0,
            name: "task-model.safetensors".into(),
            url: String::new(),
            target: PathBuf::from("task-model.safetensors"),
            state: State::Paused,
            received: 10,
            total: Some(100),
            sha256: None,
            overwrite: false,
            chunk_threads: 1,
            error: None,
            speed: 0.0,
        });
        let screen = eframe::egui::Rect::from_min_size(
            eframe::egui::Pos2::ZERO,
            eframe::egui::vec2(1200.0, 800.0),
        );
        let run = |downloads: &mut Downloads, events: Vec<eframe::egui::Event>| {
            ctx.run(
                eframe::egui::RawInput {
                    screen_rect: Some(screen),
                    events,
                    ..Default::default()
                },
                |ctx| {
                    eframe::egui::CentralPanel::default().show(ctx, |ui| downloads.show(ui));
                },
            )
        };
        let output = run(&mut downloads, vec![]);
        assert!(!output.shapes.is_empty());
        assert!(
            find_download_text_center(&output, "选择").is_none(),
            "task table must not render a selection column header"
        );
        assert!(!has_download_filled_rect(
            &output,
            crate::theme::table_selected(false)
        ));
        assert!(
            !has_download_filled_rect(&output, crate::theme::table_stripe(false)),
            "task rows should share one background instead of zebra stripes"
        );
        let point = find_download_text_center(&output, "task-model.safetensors")
            .expect("task name rendered");
        let click = |point: eframe::egui::Pos2| {
            vec![
                eframe::egui::Event::PointerButton {
                    pos: point,
                    button: eframe::egui::PointerButton::Primary,
                    pressed: true,
                    modifiers: eframe::egui::Modifiers::default(),
                },
                eframe::egui::Event::PointerButton {
                    pos: point,
                    button: eframe::egui::PointerButton::Primary,
                    pressed: false,
                    modifiers: eframe::egui::Modifiers::default(),
                },
            ]
        };
        run(
            &mut downloads,
            vec![eframe::egui::Event::PointerMoved(point)],
        );
        for _ in 0..3 {
            run(&mut downloads, click(point));
            if downloads.view.selected.contains(&0) {
                break;
            }
        }
        assert!(
            downloads.view.selected.contains(&0),
            "clicking the row should select the task"
        );
        let selected_output = run(&mut downloads, vec![]);
        assert!(
            has_download_filled_rect(&selected_output, crate::theme::table_selected(false)),
            "selected task row should paint whole-row highlight"
        );

        for _ in 0..3 {
            run(&mut downloads, click(point));
            if downloads.view.selected.is_empty() {
                let cleared_output = run(&mut downloads, vec![]);
                assert!(!has_download_filled_rect(
                    &cleared_output,
                    crate::theme::table_selected(false)
                ));
                return;
            }
        }
        panic!("clicking the selected task row again should clear selection");
    }

    #[test]
    fn task_list_rows_toggle_selection_by_clicking_name() {
        let ctx = eframe::egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut downloads = Downloads::default();
        downloads.tasks.clear();
        downloads.columns.table_view = false;
        downloads.tasks.push(Task {
            id: 0,
            name: "list-model.safetensors".into(),
            url: String::new(),
            target: PathBuf::from("list-model.safetensors"),
            state: State::Paused,
            received: 10,
            total: Some(100),
            sha256: None,
            overwrite: false,
            chunk_threads: 1,
            error: None,
            speed: 0.0,
        });
        let screen = eframe::egui::Rect::from_min_size(
            eframe::egui::Pos2::ZERO,
            eframe::egui::vec2(1200.0, 800.0),
        );
        let run = |downloads: &mut Downloads, events: Vec<eframe::egui::Event>| {
            ctx.run(
                eframe::egui::RawInput {
                    screen_rect: Some(screen),
                    events,
                    ..Default::default()
                },
                |ctx| {
                    eframe::egui::CentralPanel::default().show(ctx, |ui| downloads.show(ui));
                },
            )
        };
        let output = run(&mut downloads, vec![]);
        let point = find_download_text_center(&output, "list-model.safetensors")
            .expect("task name rendered in list view");
        let click = |point: eframe::egui::Pos2| {
            vec![
                eframe::egui::Event::PointerButton {
                    pos: point,
                    button: eframe::egui::PointerButton::Primary,
                    pressed: true,
                    modifiers: eframe::egui::Modifiers::default(),
                },
                eframe::egui::Event::PointerButton {
                    pos: point,
                    button: eframe::egui::PointerButton::Primary,
                    pressed: false,
                    modifiers: eframe::egui::Modifiers::default(),
                },
            ]
        };
        run(
            &mut downloads,
            vec![eframe::egui::Event::PointerMoved(point)],
        );
        for _ in 0..3 {
            run(&mut downloads, click(point));
            if downloads.view.selected.contains(&0) {
                break;
            }
        }
        assert!(downloads.view.selected.contains(&0));
        let selected_output = run(&mut downloads, vec![]);
        assert!(has_download_filled_rect(
            &selected_output,
            crate::theme::table_selected(false)
        ));

        for _ in 0..3 {
            run(&mut downloads, click(point));
            if downloads.view.selected.is_empty() {
                return;
            }
        }
        panic!("clicking the selected list row again should clear selection");
    }
}
