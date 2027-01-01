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

/// 下载队列导出文件中的单个任务条目。
#[derive(Clone, Debug, Serialize, Deserialize)]
pub struct QueueEntry {
    pub name: String,
    pub url: String,
    pub target: PathBuf,
    #[serde(default)]
    pub total: Option<u64>,
    #[serde(default)]
    pub sha256: Option<String>,
    #[serde(default = "default_chunk_threads")]
    pub chunk_threads: usize,
}

#[derive(Clone, Debug, Serialize, Deserialize)]
struct QueueFile {
    version: u32,
    tasks: Vec<QueueEntry>,
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct QueueImportSummary {
    pub added: usize,
    pub duplicates: usize,
    pub invalid: usize,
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
    SameSource,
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
    pub speed_limit_kbps: u64,
    pub mirror_fallback: bool,
    pub credentials: crate::search::Credentials,
    pub columns: crate::settings::TaskColumns,
    history: PathBuf,
    controls: HashMap<u64, Arc<AtomicU8>>,
    tx: mpsc::Sender<Event>,
    rx: mpsc::Receiver<Event>,
    pub message: Option<String>,
    pub notice: Option<String>,
    queue_dialog: Option<(bool, QueueDialogReceiver)>,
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

#[derive(Clone, Copy, PartialEq, Eq)]
pub(crate) enum Icon {
    Download,
    List,
    Check,
    X,
    Pause,
    Play,
    Trash,
    Search,
    File,
    Folder,
    Refresh,
    Grid,
    Terminal,
    External,
    Cube,
    ChevronDown,
    ChevronRight,
    Shield,
}

pub(crate) fn paint_icon(
    painter: &eframe::egui::Painter,
    rect: eframe::egui::Rect,
    icon: Icon,
    color: eframe::egui::Color32,
) {
    use eframe::egui::{pos2, Pos2, Rect, Shape, Stroke, StrokeKind};
    let stroke = Stroke::new(1.5_f32, color);
    let w = rect.width();
    let h = rect.height();
    let p = |x: f32, y: f32| -> Pos2 { pos2(rect.left() + w * x, rect.top() + h * y) };
    match icon {
        Icon::Search => {
            painter.circle_stroke(p(0.42, 0.42), w * 0.27, stroke);
            painter.line_segment([p(0.63, 0.63), p(0.86, 0.86)], Stroke::new(1.6_f32, color));
        }
        Icon::Download => {
            painter.line_segment([p(0.5, 0.14), p(0.5, 0.62)], stroke);
            painter.line_segment([p(0.5, 0.62), p(0.3, 0.42)], stroke);
            painter.line_segment([p(0.5, 0.62), p(0.7, 0.42)], stroke);
            painter.line_segment([p(0.18, 0.7), p(0.18, 0.86)], stroke);
            painter.line_segment([p(0.18, 0.86), p(0.82, 0.86)], stroke);
            painter.line_segment([p(0.82, 0.86), p(0.82, 0.7)], stroke);
        }
        Icon::List => {
            for y in [0.25_f32, 0.5, 0.75] {
                painter.circle_filled(p(0.18, y), w * 0.07, color);
                painter.line_segment([p(0.38, y), p(0.84, y)], stroke);
            }
        }
        Icon::Check => {
            painter.line_segment([p(0.16, 0.52), p(0.41, 0.77)], Stroke::new(1.8_f32, color));
            painter.line_segment([p(0.41, 0.77), p(0.85, 0.25)], Stroke::new(1.8_f32, color));
        }
        Icon::X => {
            painter.line_segment([p(0.22, 0.22), p(0.78, 0.78)], Stroke::new(1.7_f32, color));
            painter.line_segment([p(0.78, 0.22), p(0.22, 0.78)], Stroke::new(1.7_f32, color));
        }
        Icon::Pause => {
            for x in [0.36_f32, 0.64] {
                let bar = Rect::from_min_max(p(x - 0.09, 0.2), p(x + 0.09, 0.8));
                painter.rect_filled(bar, 1.0, color);
            }
        }
        Icon::Play => {
            painter.add(Shape::convex_polygon(
                vec![p(0.3, 0.18), p(0.84, 0.5), p(0.3, 0.82)],
                color,
                Stroke::NONE,
            ));
        }
        Icon::Trash => {
            painter.line_segment([p(0.16, 0.26), p(0.84, 0.26)], stroke);
            painter.line_segment([p(0.38, 0.26), p(0.42, 0.14)], stroke);
            painter.line_segment([p(0.42, 0.14), p(0.58, 0.14)], stroke);
            painter.line_segment([p(0.58, 0.14), p(0.62, 0.26)], stroke);
            let body = vec![p(0.24, 0.3), p(0.3, 0.86), p(0.7, 0.86), p(0.76, 0.3)];
            painter.add(Shape::line(body, stroke));
            painter.line_segment([p(0.42, 0.42), p(0.44, 0.72)], Stroke::new(1.2_f32, color));
            painter.line_segment([p(0.58, 0.42), p(0.56, 0.72)], Stroke::new(1.2_f32, color));
        }
        Icon::File => {
            let outline = vec![
                p(0.26, 0.12),
                p(0.58, 0.12),
                p(0.76, 0.3),
                p(0.76, 0.88),
                p(0.26, 0.88),
                p(0.26, 0.12),
            ];
            painter.add(Shape::line(outline, stroke));
            painter.line_segment([p(0.58, 0.12), p(0.58, 0.3)], Stroke::new(1.3_f32, color));
            painter.line_segment([p(0.58, 0.3), p(0.76, 0.3)], Stroke::new(1.3_f32, color));
        }
        Icon::Folder => {
            let outline = vec![
                p(0.14, 0.28),
                p(0.4, 0.28),
                p(0.48, 0.38),
                p(0.86, 0.38),
                p(0.86, 0.84),
                p(0.14, 0.84),
                p(0.14, 0.28),
            ];
            painter.add(Shape::line(outline, stroke));
        }
        Icon::Refresh => {
            let radius = w * 0.3;
            let center = rect.center();
            let start = -0.55_f32;
            let end = 4.25_f32;
            let mut points = Vec::with_capacity(19);
            for i in 0..=18 {
                let t = start + (end - start) * i as f32 / 18.0;
                points.push(pos2(
                    center.x + radius * t.cos(),
                    center.y + radius * t.sin(),
                ));
            }
            painter.add(Shape::line(points, stroke));
            let tip = pos2(center.x + radius * end.cos(), center.y + radius * end.sin());
            let tangent = eframe::egui::vec2(-end.sin(), end.cos());
            let normal = eframe::egui::vec2(end.cos(), end.sin());
            let head_tip = tip + tangent * (w * 0.13);
            let left = tip - tangent * (w * 0.14) + normal * (w * 0.17);
            let right = tip - tangent * (w * 0.14) - normal * (w * 0.17);
            painter.add(Shape::convex_polygon(
                vec![head_tip, left, right],
                color,
                Stroke::NONE,
            ));
        }
        Icon::Grid => {
            for (x, y) in [
                (0.16_f32, 0.16_f32),
                (0.56, 0.16),
                (0.16, 0.56),
                (0.56, 0.56),
            ] {
                let cell = Rect::from_min_max(p(x, y), p(x + 0.28, y + 0.28));
                painter.rect_stroke(cell, 1.5, Stroke::new(1.4_f32, color), StrokeKind::Inside);
            }
        }
        Icon::Terminal => {
            let outline = vec![
                p(0.12, 0.18),
                p(0.88, 0.18),
                p(0.88, 0.82),
                p(0.12, 0.82),
                p(0.12, 0.18),
            ];
            painter.add(Shape::line(outline, stroke));
            painter.add(Shape::line(
                vec![p(0.26, 0.4), p(0.42, 0.52), p(0.26, 0.64)],
                stroke,
            ));
            painter.line_segment([p(0.5, 0.66), p(0.7, 0.66)], stroke);
        }
        Icon::External => {
            let outline = vec![p(0.14, 0.3), p(0.14, 0.86), p(0.7, 0.86), p(0.7, 0.68)];
            painter.add(Shape::line(outline, stroke));
            painter.line_segment([p(0.46, 0.54), p(0.86, 0.14)], stroke);
            painter.add(Shape::line(
                vec![p(0.62, 0.14), p(0.86, 0.14), p(0.86, 0.38)],
                stroke,
            ));
        }
        Icon::Cube => {
            let top = p(0.5, 0.1);
            let upper_left = p(0.12, 0.3);
            let lower_left = p(0.12, 0.7);
            let bottom = p(0.5, 0.9);
            let lower_right = p(0.88, 0.7);
            let upper_right = p(0.88, 0.3);
            let center = p(0.5, 0.5);
            painter.add(Shape::line(
                vec![
                    top,
                    upper_left,
                    lower_left,
                    bottom,
                    lower_right,
                    upper_right,
                    top,
                ],
                stroke,
            ));
            painter.add(Shape::line(vec![upper_left, center, upper_right], stroke));
            painter.line_segment([center, bottom], stroke);
        }
        Icon::ChevronDown => {
            painter.add(Shape::line(
                vec![p(0.22, 0.38), p(0.5, 0.66), p(0.78, 0.38)],
                stroke,
            ));
        }
        Icon::ChevronRight => {
            painter.add(Shape::line(
                vec![p(0.38, 0.22), p(0.66, 0.5), p(0.38, 0.78)],
                stroke,
            ));
        }
        Icon::Shield => {
            let outline = vec![
                p(0.5, 0.1),
                p(0.84, 0.24),
                p(0.8, 0.58),
                p(0.5, 0.88),
                p(0.2, 0.58),
                p(0.16, 0.24),
                p(0.5, 0.1),
            ];
            painter.add(Shape::line(outline, stroke));
            painter.add(Shape::line(
                vec![p(0.36, 0.46), p(0.47, 0.58), p(0.66, 0.36)],
                Stroke::new(1.4_f32, color),
            ));
        }
    }
}

#[derive(Clone, Copy, PartialEq, Eq)]
pub(crate) enum BtnKind {
    Ghost,
    GhostSmall,
    Subtle,
    Segment,
    Primary,
    PrimarySmall,
}

pub(crate) fn icon_text_button(
    ui: &mut eframe::egui::Ui,
    label: &str,
    icon: Option<Icon>,
    kind: BtnKind,
    active: bool,
    enabled: bool,
    danger: bool,
) -> eframe::egui::Response {
    icon_text_button_sized(ui, label, icon, kind, active, enabled, danger, 0.0)
}

/// 与 [`icon_text_button`] 相同，但保证按钮至少为指定宽度（如搜索按钮）。
#[allow(clippy::too_many_arguments)]
pub(crate) fn icon_text_button_sized(
    ui: &mut eframe::egui::Ui,
    label: &str,
    icon: Option<Icon>,
    kind: BtnKind,
    active: bool,
    enabled: bool,
    danger: bool,
    min_width: f32,
) -> eframe::egui::Response {
    use eframe::egui::{pos2, Align2, CursorIcon, FontId, Rect, Sense, Stroke, StrokeKind, Vec2};
    let dark = ui.visuals().dark_mode;
    let (height, pad_x, font_size, gap, icon_size) = match kind {
        BtnKind::Ghost => (30.0, 11.0, 12.5, 6.0, 14.0),
        BtnKind::GhostSmall => (28.0, 8.0, 12.0, 5.0, 13.0),
        BtnKind::Subtle => (28.0, 9.0, 12.0, 5.0, 13.0),
        BtnKind::Segment => (27.0, 9.0, 12.0, 5.0, 13.0),
        BtnKind::Primary => (38.0, 15.0, 13.5, 6.0, 15.0),
        BtnKind::PrimarySmall => (28.0, 8.0, 12.0, 5.0, 13.0),
    };
    let font = FontId::proportional(font_size);
    let measure_color = crate::theme::text(dark);
    let text_width = ui
        .painter()
        .layout_no_wrap(label.to_owned(), font.clone(), measure_color)
        .size()
        .x;
    let width = (pad_x * 2.0 + text_width + icon.map_or(0.0, |_| icon_size + gap)).max(min_width);
    let sense = if enabled {
        Sense::click()
    } else {
        Sense::hover()
    };
    let (rect, mut response) = ui.allocate_exact_size(Vec2::new(width, height), sense);
    if enabled {
        response = response.on_hover_cursor(CursorIcon::PointingHand);
    }
    if !ui.is_rect_visible(rect) {
        return response;
    }
    let hovered = enabled && response.hovered();
    let primary = matches!(kind, BtnKind::Primary | BtnKind::PrimarySmall);
    let fg = if primary {
        if enabled {
            eframe::egui::Color32::WHITE
        } else {
            eframe::egui::Color32::from_rgba_unmultiplied(255, 255, 255, 150)
        }
    } else if !enabled {
        if kind == BtnKind::GhostSmall {
            crate::theme::text2(dark)
        } else {
            crate::theme::text3(dark).gamma_multiply(0.8)
        }
    } else if danger {
        crate::theme::danger(dark)
    } else if kind == BtnKind::Segment && !active {
        crate::theme::text2(dark)
    } else {
        crate::theme::text(dark)
    };
    match kind {
        BtnKind::Ghost | BtnKind::GhostSmall => {
            let bg = if !enabled {
                crate::theme::surface2(dark)
            } else if hovered && danger {
                crate::theme::danger_soft(dark)
            } else if hovered {
                crate::theme::surface2(dark)
            } else {
                crate::theme::surface(dark)
            };
            let border = if !enabled {
                crate::theme::border(dark)
            } else {
                crate::theme::border_strong(dark)
            };
            ui.painter().rect_filled(rect, 8.0, bg);
            ui.painter()
                .rect_stroke(rect, 8.0, Stroke::new(1.0_f32, border), StrokeKind::Inside);
        }
        BtnKind::Primary | BtnKind::PrimarySmall => {
            let accent = crate::theme::accent_for(dark);
            let fill = if !enabled {
                crate::theme::accent_soft(dark)
            } else if hovered {
                accent.gamma_multiply(1.08)
            } else {
                accent
            };
            ui.painter().rect_filled(rect, 8.0, fill);
        }
        BtnKind::Subtle => {
            if hovered {
                ui.painter().rect_filled(
                    rect,
                    7.0,
                    if danger {
                        crate::theme::danger_soft(dark)
                    } else {
                        crate::theme::surface3(dark)
                    },
                );
            }
        }
        BtnKind::Segment => {
            if active {
                ui.painter()
                    .rect_filled(rect, 6.0, crate::theme::surface(dark));
                ui.painter().rect_stroke(
                    rect,
                    6.0,
                    Stroke::new(1.0_f32, crate::theme::border(dark)),
                    StrokeKind::Inside,
                );
            } else if hovered {
                ui.painter()
                    .rect_filled(rect, 6.0, crate::theme::surface3(dark));
            }
        }
    }
    let content_width = pad_x * 2.0 + text_width + icon.map_or(0.0, |_| icon_size + gap);
    let mut x = rect.center().x - content_width / 2.0 + pad_x;
    if let Some(icon) = icon {
        let icon_rect = Rect::from_min_size(
            pos2(x, rect.center().y - icon_size / 2.0),
            Vec2::splat(icon_size),
        );
        paint_icon(ui.painter(), icon_rect, icon, fg);
        x += icon_size + gap;
    }
    ui.painter().text(
        pos2(x, rect.center().y),
        Align2::LEFT_CENTER,
        label,
        font,
        fg,
    );
    response
}

fn icon_only_button(
    ui: &mut eframe::egui::Ui,
    icon: Icon,
    tooltip: &str,
    danger: bool,
    enabled: bool,
) -> eframe::egui::Response {
    use eframe::egui::{pos2, CursorIcon, Rect, Sense, Stroke, StrokeKind, Vec2};
    let dark = ui.visuals().dark_mode;
    let size = 28.0;
    let sense = if enabled {
        Sense::click()
    } else {
        Sense::hover()
    };
    let (rect, mut response) = ui.allocate_exact_size(Vec2::splat(size), sense);
    if enabled {
        response = response.on_hover_cursor(CursorIcon::PointingHand);
    }
    response = response.on_hover_text(tooltip);
    if !ui.is_rect_visible(rect) {
        return response;
    }
    let hovered = enabled && response.hovered();
    let fg = if !enabled {
        crate::theme::text3(dark).gamma_multiply(0.7)
    } else if danger {
        crate::theme::danger(dark)
    } else {
        crate::theme::text2(dark)
    };
    if hovered {
        ui.painter().rect_filled(
            rect,
            7.0,
            if danger {
                crate::theme::danger_soft(dark)
            } else {
                crate::theme::surface3(dark)
            },
        );
        if danger {
            ui.painter().rect_stroke(
                rect,
                7.0,
                Stroke::new(1.0_f32, crate::theme::danger_soft(dark)),
                StrokeKind::Inside,
            );
        }
    }
    let icon_rect =
        Rect::from_center_size(pos2(rect.center().x, rect.center().y), Vec2::splat(14.0));
    paint_icon(ui.painter(), icon_rect, icon, fg);
    response
}

fn select_checkbox(
    ui: &mut eframe::egui::Ui,
    checked: bool,
    tooltip: Option<&str>,
) -> eframe::egui::Response {
    use eframe::egui::{pos2, CursorIcon, Sense, Stroke, StrokeKind, Vec2};
    let dark = ui.visuals().dark_mode;
    let (rect, mut response) = ui.allocate_exact_size(Vec2::splat(15.0), Sense::click());
    response = response.on_hover_cursor(CursorIcon::PointingHand);
    if let Some(tooltip) = tooltip {
        response = response.on_hover_text(tooltip);
    }
    if !ui.is_rect_visible(rect) {
        return response;
    }
    if checked {
        let fill = crate::theme::accent_for(dark);
        ui.painter().rect_filled(rect, 4.0, fill);
        let check = Stroke::new(1.7_f32, eframe::egui::Color32::WHITE);
        ui.painter().line_segment(
            [
                pos2(rect.left() + 3.2, rect.center().y),
                pos2(rect.left() + 6.4, rect.bottom() - 3.4),
            ],
            check,
        );
        ui.painter().line_segment(
            [
                pos2(rect.left() + 6.4, rect.bottom() - 3.4),
                pos2(rect.right() - 3.0, rect.top() + 3.6),
            ],
            check,
        );
    } else {
        let stroke_color = if response.hovered() {
            crate::theme::text2(dark)
        } else {
            crate::theme::border_strong(dark)
        };
        ui.painter()
            .rect_filled(rect, 4.0, crate::theme::input_bg(dark));
        ui.painter().rect_stroke(
            rect,
            4.0,
            Stroke::new(1.0_f32, stroke_color),
            StrokeKind::Inside,
        );
    }
    response
}

fn state_badge(ui: &mut eframe::egui::Ui, state: State) -> eframe::egui::Response {
    use eframe::egui::{pos2, Align2, FontId, Sense, Vec2};
    let dark = ui.visuals().dark_mode;
    let color = state_color(state, dark);
    let background = state_background(state, dark);
    let label = match state {
        State::Retrying(n) => format!("等待自动重试（{n}/3）"),
        _ => state.label().to_owned(),
    };
    let font = FontId::proportional(11.5);
    let text_width = ui
        .painter()
        .layout_no_wrap(label.clone(), font.clone(), color)
        .size()
        .x;
    let width = 8.0 + 6.0 + 5.0 + text_width + 8.0;
    let (rect, response) = ui.allocate_exact_size(Vec2::new(width, 22.0), Sense::hover());
    if ui.is_rect_visible(rect) {
        ui.painter().rect_filled(rect, 11.0, background);
        ui.painter()
            .circle_filled(pos2(rect.left() + 8.0 + 3.0, rect.center().y), 3.0, color);
        ui.painter().text(
            pos2(rect.left() + 8.0 + 6.0 + 5.0, rect.center().y),
            Align2::LEFT_CENTER,
            label,
            font,
            color,
        );
    }
    response
}

fn segmented_toggle_width(ui: &mut eframe::egui::Ui) -> f32 {
    let dark = ui.visuals().dark_mode;
    let font = eframe::egui::FontId::proportional(12.0);
    let color = crate::theme::text(dark);
    let width = |label: &str| {
        18.0 + 13.0
            + 5.0
            + ui.painter()
                .layout_no_wrap(label.to_owned(), font.clone(), color)
                .size()
                .x
    };
    4.0 + 2.0 + width("表格") + 2.0 + width("卡片") + 2.0
}

fn segmented_toggle(ui: &mut eframe::egui::Ui, table_view: &mut bool) {
    let dark = ui.visuals().dark_mode;
    eframe::egui::Frame::new()
        .fill(crate::theme::surface2(dark))
        .stroke(eframe::egui::Stroke::new(
            1.0_f32,
            crate::theme::border(dark),
        ))
        .corner_radius(8.0)
        .inner_margin(eframe::egui::Margin::same(2))
        .show(ui, |ui| {
            ui.spacing_mut().item_spacing.x = 2.0;
            ui.horizontal(|ui| {
                if icon_text_button(
                    ui,
                    "表格",
                    Some(Icon::List),
                    BtnKind::Segment,
                    *table_view,
                    true,
                    false,
                )
                .clicked()
                {
                    *table_view = true;
                }
                if icon_text_button(
                    ui,
                    "卡片",
                    Some(Icon::Grid),
                    BtnKind::Segment,
                    !*table_view,
                    true,
                    false,
                )
                .clicked()
                {
                    *table_view = false;
                }
            });
        });
}

fn state_badge_width(ui: &mut eframe::egui::Ui, state: State) -> f32 {
    let dark = ui.visuals().dark_mode;
    let label = match state {
        State::Retrying(n) => format!("等待自动重试（{n}/3）"),
        _ => state.label().to_owned(),
    };
    let width = ui
        .painter()
        .layout_no_wrap(
            label,
            eframe::egui::FontId::proportional(11.5),
            crate::theme::text(dark),
        )
        .size()
        .x;
    8.0 + 6.0 + 5.0 + width + 8.0
}

fn format_speed(speed: f64) -> String {
    if !speed.is_finite() || speed <= 0.0 {
        return "0 MB/s".to_owned();
    }
    let mb = speed / 1_048_576.0;
    if mb >= 10.0 {
        format!("{mb:.1} MB/s")
    } else {
        format!("{mb:.2} MB/s")
    }
}

fn format_total(total: Option<u64>) -> String {
    total.map(format_size).unwrap_or_else(|| "—".to_owned())
}

fn progress_meta(task: &Task) -> String {
    match task.state {
        State::Downloading => {
            let speed = format_speed(task.speed);
            let remaining = task
                .total
                .and_then(|total| format_remaining(total, task.received, task.speed))
                .unwrap_or_else(|| "--:--:--".to_owned());
            if task.chunk_threads > 1 {
                format!("{speed} · 剩余 {remaining} · {} 线程", task.chunk_threads)
            } else {
                format!("{speed} · 剩余 {remaining}")
            }
        }
        State::Complete => "大小校验通过 · 已原子落盘".to_owned(),
        State::Paused => format!("已保留临时文件 · 已下载 {}", format_size(task.received)),
        State::Queued => format!("等待调度 · 分块线程 {}", task.chunk_threads),
        State::Retrying(n) => format!("等待自动重试（{n}/3）"),
        State::Failed => match &task.error {
            Some(error) => format!("{}：{error}", classify_failure(error).label()),
            None => "下载失败".to_owned(),
        },
        State::Interrupted => task
            .error
            .clone()
            .unwrap_or_else(|| "上次退出时未完成，点击继续可断点续传".to_owned()),
        State::Cancelled => "已取消并清理临时文件".to_owned(),
    }
}

fn task_repo(url: &str) -> Option<String> {
    let parsed = reqwest::Url::parse(url).ok()?;
    let host = parsed.host_str()?;
    let segments: Vec<&str> = parsed
        .path_segments()?
        .filter(|segment| !segment.is_empty())
        .collect();
    match host {
        "huggingface.co" | "hf-mirror.com" | "hf.co" => {
            (segments.len() >= 2).then(|| format!("{}/{}", segments[0], segments[1]))
        }
        "modelscope.cn" | "www.modelscope.cn" => {
            if segments.len() >= 3 && segments[0] == "models" {
                Some(format!("{}/{}", segments[1], segments[2]))
            } else {
                None
            }
        }
        "civitai.com" | "www.civitai.com" | "civitai.red" | "www.civitai.red" => {
            if segments.len() >= 4 && segments[0] == "api" && segments[2] == "models" {
                Some(format!("models/{}", segments[3]))
            } else {
                segments.first().map(|segment| (*segment).to_owned())
            }
        }
        _ => None,
    }
}

fn task_subtitle(task: &Task) -> String {
    let repo = task_repo(&task.url).unwrap_or_else(|| "—".to_owned());
    let platform = task_source(&task.url).label();
    format!("{repo} · {platform}")
}

fn progress_block(
    ui: &mut eframe::egui::Ui,
    task: &Task,
    width: f32,
    height: f32,
    line_y: f32,
    meta_y: f32,
) {
    use eframe::egui::{pos2, Align2, FontId, Rect, Sense, Vec2};
    let dark = ui.visuals().dark_mode;
    let (rect, _) = ui.allocate_exact_size(Vec2::new(width, height), Sense::hover());
    if !ui.is_rect_visible(rect) {
        return;
    }
    let fraction = task_fraction(task) as f32;
    let pct = (fraction * 100.0).round() as i32;
    let pct_width = 38.0;
    let gap = 8.0;
    let track_width = (width - pct_width - gap).max(40.0);
    let track = Rect::from_min_size(
        pos2(rect.left(), rect.top() + line_y - 3.0),
        Vec2::new(track_width, 6.0),
    );
    ui.painter()
        .rect_filled(track, 3.0, crate::theme::surface3(dark));
    if fraction > 0.0 {
        let fill_color = match task.state {
            State::Complete => crate::theme::success(dark),
            State::Failed | State::Interrupted => crate::theme::danger(dark),
            State::Paused | State::Queued | State::Cancelled | State::Retrying(_) => {
                crate::theme::warning(dark)
            }
            _ => crate::theme::accent_for(dark),
        };
        let fill_width = (track_width * fraction).clamp(0.0, track_width);
        ui.painter().rect_filled(
            Rect::from_min_size(track.min, Vec2::new(fill_width, 6.0)),
            3.0,
            fill_color,
        );
    }
    ui.painter().text(
        pos2(rect.right(), rect.top() + line_y),
        Align2::RIGHT_CENTER,
        format!("{pct}%"),
        FontId::proportional(12.0),
        crate::theme::text(dark),
    );
    let meta = progress_meta(task);
    let error = matches!(task.state, State::Failed | State::Interrupted);
    let meta_color = if error {
        crate::theme::danger(dark)
    } else {
        crate::theme::text3(dark)
    };
    let meta_rect = Rect::from_min_max(
        pos2(rect.left(), rect.top() + meta_y - 9.0),
        pos2(rect.right(), rect.top() + meta_y + 9.0),
    );
    ui.painter().with_clip_rect(meta_rect).text(
        pos2(rect.left(), rect.top() + meta_y),
        Align2::LEFT_CENTER,
        meta,
        FontId::proportional(11.5),
        meta_color,
    );
}

fn row_action_buttons(state: State) -> Vec<(u8, Icon, &'static str, bool)> {
    match state {
        State::Downloading | State::Queued | State::Retrying(_) => vec![
            (0, Icon::Pause, "暂停", false),
            (2, Icon::X, "取消", false),
            (3, Icon::Trash, "删除记录", true),
        ],
        State::Paused => vec![
            (1, Icon::Play, "继续", false),
            (2, Icon::X, "取消", false),
            (3, Icon::Trash, "删除记录", true),
        ],
        State::Complete => vec![
            (4, Icon::Folder, "打开文件所在目录", false),
            (3, Icon::Trash, "删除记录", true),
        ],
        State::Failed | State::Interrupted => vec![
            (
                1,
                Icon::Refresh,
                if state == State::Interrupted {
                    "继续"
                } else {
                    "重试"
                },
                false,
            ),
            (3, Icon::Trash, "删除记录", true),
        ],
        State::Cancelled => vec![
            (1, Icon::Refresh, "重试", false),
            (3, Icon::Trash, "删除记录", true),
        ],
    }
}

fn card_action_buttons(state: State) -> Vec<(u8, Icon, &'static str, bool)> {
    match state {
        State::Downloading | State::Queued | State::Retrying(_) => vec![
            (0, Icon::Pause, "暂停", false),
            (2, Icon::X, "取消", false),
            (3, Icon::Trash, "删除", true),
        ],
        State::Paused => vec![
            (1, Icon::Play, "继续", false),
            (2, Icon::X, "取消", false),
            (3, Icon::Trash, "删除", true),
        ],
        State::Complete => vec![
            (4, Icon::Folder, "打开目录", false),
            (3, Icon::Trash, "删除", true),
        ],
        State::Failed | State::Interrupted => vec![
            (
                1,
                Icon::Refresh,
                if state == State::Interrupted {
                    "继续"
                } else {
                    "重试"
                },
                false,
            ),
            (3, Icon::Trash, "删除", true),
        ],
        State::Cancelled => vec![
            (1, Icon::Refresh, "重试", false),
            (3, Icon::Trash, "删除", true),
        ],
    }
}

fn table_cell_text(
    ui: &mut eframe::egui::Ui,
    width: f32,
    height: f32,
    text: &str,
    align_right: bool,
    size: f32,
    color: eframe::egui::Color32,
) {
    use eframe::egui::{Align, Label, Layout, RichText, Vec2};
    ui.allocate_ui_with_layout(
        Vec2::new(width, height),
        Layout::left_to_right(Align::Center),
        |ui| {
            ui.set_min_size(Vec2::new(width, height));
            ui.add_space(12.0);
            let label = Label::new(RichText::new(text).size(size).color(color))
                .truncate()
                .selectable(false);
            let label = if align_right {
                label.halign(Align::RIGHT)
            } else {
                label
            };
            ui.add_sized([(width - 24.0).max(10.0), height], label)
                .on_hover_text(text);
        },
    );
}

const TABLE_ROW_H: f32 = 54.0;
const TABLE_HEADER_H: f32 = 34.0;
const TABLE_CHECK_W: f32 = 40.0;
const HEADER_GRIP_W: f32 = 8.0;

/// 计算下载表格各列宽度与表格总宽度。
///
/// 列宽来自用户设置（文件名 / 已下载 / 总大小 / 状态 / 进度 / 操作）。当勾选列与各列之和
/// 小于可用宽度时，把多余空间补给“文件名”列（与设计稿一致，操作列保持紧凑贴右），
/// 使表格铺满容器且不出现横向滚动条；当用户把列拖宽到超出可用宽度时保持用户列宽并允许横向滚动。
fn download_table_layout(columns: &[u16; 6], available: f32) -> ([f32; 6], f32) {
    let mut widths = [0.0_f32; 6];
    let mut total = TABLE_CHECK_W;
    for (index, column) in columns.iter().enumerate() {
        let width = (*column).clamp(
            crate::settings::DOWNLOAD_WIDTHS_MIN[index],
            crate::settings::DOWNLOAD_WIDTH_MAX,
        ) as f32;
        widths[index] = width;
        total += width;
    }
    // 预留 1px，避免布局取整后内容略宽于可用宽度而出现横向滚动条。
    let fit = available - 1.0;
    if total < fit {
        widths[0] += fit - total;
        total = fit;
    }
    (widths, total)
}

fn resized_column_width(current: u16, delta: f32, min: u16) -> u16 {
    (current as f32 + delta)
        .round()
        .clamp(min as f32, crate::settings::DOWNLOAD_WIDTH_MAX as f32) as u16
}

#[allow(clippy::too_many_arguments)]
fn sortable_header_cell(
    ui: &mut eframe::egui::Ui,
    id_salt: usize,
    width: f32,
    title: &str,
    numeric: bool,
    sorted: bool,
    descending: bool,
    resize: Option<(&mut u16, u16)>,
) -> bool {
    use eframe::egui::{pos2, Align2, CursorIcon, FontId, Rect, Sense, Shape, Stroke, Vec2};
    let dark = ui.visuals().dark_mode;
    let (rect, _) = ui.allocate_exact_size(Vec2::new(width, TABLE_HEADER_H), Sense::hover());
    let (resize, sort_rect) = match resize {
        Some((stored, min)) => {
            let grip = Rect::from_min_max(
                pos2(rect.right() - HEADER_GRIP_W, rect.top()),
                rect.right_bottom(),
            );
            (
                Some((stored, min, grip)),
                Rect::from_min_max(rect.min, pos2(rect.right() - HEADER_GRIP_W, rect.bottom())),
            )
        }
        None => (None, rect),
    };
    let sort_response = ui
        .interact(
            sort_rect,
            ui.id().with(("download_header", id_salt)),
            Sense::click(),
        )
        .on_hover_cursor(CursorIcon::PointingHand);
    let mut clicked = sort_response.clicked();
    let mut grip_active = false;
    let mut grip_rect_for_paint: Option<Rect> = None;
    if let Some((stored, min, grip_rect)) = resize {
        grip_rect_for_paint = Some(grip_rect);
        let grip_response = ui.interact(
            grip_rect,
            ui.id().with(("download_header_grip", id_salt)),
            Sense::drag(),
        );
        if grip_response.hovered() || grip_response.dragged() {
            grip_active = true;
            ui.ctx().set_cursor_icon(CursorIcon::ResizeColumn);
        }
        if grip_response.dragged() {
            clicked = false;
            // 文件名列会吸收多余宽度，拖动开始时以实际渲染宽度为基准，避免出现拖动无响应。
            if grip_response.drag_started() {
                *stored = width
                    .round()
                    .clamp(min as f32, crate::settings::DOWNLOAD_WIDTH_MAX as f32)
                    as u16;
            }
            let next = resized_column_width(*stored, grip_response.drag_delta().x, min);
            *stored = next;
        }
    }
    if !ui.is_rect_visible(rect) {
        return clicked;
    }
    let hovered = sort_response.hovered() || grip_active;
    if let Some(grip_rect) = grip_rect_for_paint {
        let line_x = grip_rect.right() - 1.0;
        let color = if grip_active {
            crate::theme::accent_for(dark)
        } else {
            crate::theme::border(dark).gamma_multiply(0.55)
        };
        let width = if grip_active { 2.0_f32 } else { 1.0_f32 };
        ui.painter().line_segment(
            [
                pos2(line_x, rect.top() + 8.0),
                pos2(line_x, rect.bottom() - 8.0),
            ],
            Stroke::new(width, color),
        );
    }
    let color = if sorted || hovered {
        crate::theme::text(dark)
    } else {
        crate::theme::table_header_text(dark)
    };
    let font = FontId::proportional(12.0);
    let text_width = ui
        .painter()
        .layout_no_wrap(title.to_owned(), font.clone(), color)
        .size()
        .x;
    let indicator_width = 9.0;
    let gap = 4.0;
    let group = text_width + gap + indicator_width;
    let start_x = if numeric {
        rect.right() - 12.0 - group
    } else {
        rect.left() + 12.0
    };
    let cy = rect.center().y;
    ui.painter()
        .text(pos2(start_x, cy), Align2::LEFT_CENTER, title, font, color);
    let ind_x = start_x + text_width + gap + indicator_width / 2.0;
    let ind_color = if sorted {
        crate::theme::accent_for(dark)
    } else {
        crate::theme::text3(dark).gamma_multiply(0.8)
    };
    if sorted {
        let (top, bottom, tip_y) = if descending {
            (cy - 2.0, cy - 2.0, cy + 3.0)
        } else {
            (cy + 2.0, cy + 2.0, cy - 3.0)
        };
        ui.painter().add(Shape::convex_polygon(
            vec![
                pos2(ind_x - 3.5, top),
                pos2(ind_x + 3.5, bottom),
                pos2(ind_x, tip_y),
            ],
            ind_color,
            Stroke::NONE,
        ));
    } else {
        ui.painter().add(Shape::convex_polygon(
            vec![
                pos2(ind_x - 3.0, cy - 0.8),
                pos2(ind_x + 3.0, cy - 0.8),
                pos2(ind_x, cy - 4.2),
            ],
            ind_color,
            Stroke::NONE,
        ));
        ui.painter().add(Shape::convex_polygon(
            vec![
                pos2(ind_x - 3.0, cy + 0.8),
                pos2(ind_x + 3.0, cy + 0.8),
                pos2(ind_x, cy + 4.2),
            ],
            ind_color,
            Stroke::NONE,
        ));
    }
    clicked
}

#[allow(clippy::too_many_arguments)]
fn show_download_table(
    ui: &mut eframe::egui::Ui,
    tasks: &[Task],
    visible: &[usize],
    view: &mut TaskView,
    download_widths: &mut [u16; 6],
    deleting: bool,
    busy: &HashSet<u64>,
    row_rects: &mut Vec<(usize, eframe::egui::Rect)>,
    header_rect: &mut Option<eframe::egui::Rect>,
    action: &mut Option<(usize, u8)>,
) {
    use eframe::egui::{
        pos2, Align, Align2, Color32, Direction, FontId, Label, Layout, Rect, RichText, Sense,
        Stroke, Vec2,
    };
    let dark = ui.visuals().dark_mode;
    let (header_viewport, _) = ui.allocate_exact_size(
        Vec2::new(ui.available_width(), TABLE_HEADER_H),
        Sense::hover(),
    );
    *header_rect = Some(header_viewport);
    let mut header_widths = [0.0_f32; 6];
    let mut header_full_width = 0.0_f32;
    let scroll_output = eframe::egui::ScrollArea::both()
        .id_salt("download_table")
        .auto_shrink([false, false])
        .max_height((ui.available_height() - 36.0).max(100.0))
        .show(ui, |ui| {
            ui.style_mut().interaction.selectable_labels = false;
            ui.spacing_mut().item_spacing = Vec2::ZERO;
            let available = ui.available_width();
            let (widths, full_width) = download_table_layout(download_widths, available);
            header_widths = widths;
            header_full_width = full_width;
            let [name_w, received_w, total_w, state_w, progress_w, actions_w] = widths;
            let check_w = TABLE_CHECK_W;
            ui.set_min_width(full_width);
            let last_row = visible.len().saturating_sub(1);
            for (position, &index) in visible.iter().enumerate() {
                let task = &tasks[index];
                let row_start = ui.cursor().min;
                let row_rect = Rect::from_min_size(row_start, Vec2::new(full_width, TABLE_ROW_H));
                row_rects.push((index, row_rect));
                let row_response = ui.interact(
                    row_rect,
                    ui.id().with(("download_row", index)),
                    Sense::click(),
                );
                let selected = view.selected.contains(&index);
                let fill = if selected {
                    crate::theme::table_selected(dark)
                } else if row_response.hovered() {
                    crate::theme::table_hover(dark)
                } else {
                    Color32::TRANSPARENT
                };
                ui.painter().rect_filled(row_rect, 0.0, fill);
                if position != last_row {
                    ui.painter().line_segment(
                        [row_rect.left_bottom(), row_rect.right_bottom()],
                        Stroke::new(1.0_f32, crate::theme::row_divider(dark)),
                    );
                }
                let mut checkbox_clicked = false;
                let mut row_action: Option<u8> = None;
                let can_delete = !deleting && !busy.contains(&task.id);
                ui.horizontal(|ui| {
                    ui.spacing_mut().item_spacing.x = 0.0;
                    ui.allocate_ui_with_layout(
                        Vec2::new(check_w, TABLE_ROW_H),
                        Layout::centered_and_justified(Direction::LeftToRight),
                        |ui| {
                            if select_checkbox(ui, selected, None).clicked() {
                                checkbox_clicked = true;
                            }
                        },
                    );
                    ui.allocate_ui_with_layout(
                        Vec2::new(name_w, TABLE_ROW_H),
                        Layout::left_to_right(Align::Center),
                        |ui| {
                            ui.set_min_size(Vec2::new(name_w, TABLE_ROW_H));
                            ui.spacing_mut().item_spacing.x = 9.0;
                            ui.add_space(12.0);
                            let (icon_rect, _) =
                                ui.allocate_exact_size(Vec2::splat(15.0), Sense::hover());
                            let (icon, icon_color) = if task.state == State::Complete {
                                (Icon::Check, crate::theme::success(dark))
                            } else {
                                (Icon::File, crate::theme::text3(dark))
                            };
                            paint_icon(ui.painter(), icon_rect, icon, icon_color);
                            let text_width = (name_w - 12.0 - 15.0 - 9.0 - 12.0).max(40.0);
                            ui.vertical(|ui| {
                                ui.spacing_mut().item_spacing.y = 1.0;
                                ui.add_sized(
                                    [text_width, 18.0],
                                    Label::new(
                                        RichText::new(&task.name)
                                            .size(13.0)
                                            .strong()
                                            .color(crate::theme::text(dark)),
                                    )
                                    .truncate()
                                    .selectable(false),
                                )
                                .on_hover_text(&task.name);
                                let subtitle = task_subtitle(task);
                                ui.add_sized(
                                    [text_width, 15.0],
                                    Label::new(
                                        RichText::new(&subtitle)
                                            .size(11.5)
                                            .color(crate::theme::text3(dark)),
                                    )
                                    .truncate()
                                    .selectable(false),
                                )
                                .on_hover_text(task.target.display().to_string());
                            });
                        },
                    );
                    table_cell_text(
                        ui,
                        received_w,
                        TABLE_ROW_H,
                        &format_size(task.received),
                        true,
                        12.5,
                        crate::theme::text(dark),
                    );
                    table_cell_text(
                        ui,
                        total_w,
                        TABLE_ROW_H,
                        &format_total(task.total),
                        true,
                        12.5,
                        crate::theme::text2(dark),
                    );
                    ui.allocate_ui_with_layout(
                        Vec2::new(state_w, TABLE_ROW_H),
                        Layout::left_to_right(Align::Center),
                        |ui| {
                            ui.set_min_size(Vec2::new(state_w, TABLE_ROW_H));
                            ui.add_space(10.0);
                            state_badge(ui, task.state);
                        },
                    );
                    ui.allocate_ui_with_layout(
                        Vec2::new(progress_w, TABLE_ROW_H),
                        Layout::left_to_right(Align::Center),
                        |ui| {
                            ui.set_min_size(Vec2::new(progress_w, TABLE_ROW_H));
                            ui.add_space(10.0);
                            progress_block(ui, task, progress_w - 20.0, TABLE_ROW_H, 18.0, 37.0);
                        },
                    );
                    ui.allocate_ui_with_layout(
                        Vec2::new(actions_w, TABLE_ROW_H),
                        Layout::right_to_left(Align::Center),
                        |ui| {
                            ui.set_min_size(Vec2::new(actions_w, TABLE_ROW_H));
                            ui.add_space(8.0);
                            ui.spacing_mut().item_spacing.x = 4.0;
                            for (op, icon, tooltip, danger) in
                                row_action_buttons(task.state).into_iter().rev()
                            {
                                let enabled = match op {
                                    3 => can_delete,
                                    4 => true,
                                    _ => !deleting,
                                };
                                if icon_only_button(ui, icon, tooltip, danger, enabled).clicked() {
                                    row_action = Some(op);
                                }
                            }
                        },
                    );
                });
                if let Some(op) = row_action {
                    *action = Some((index, op));
                }
                let toggled = checkbox_clicked || (row_action.is_none() && row_response.clicked());
                if toggled && !view.selected.remove(&index) {
                    view.selected.insert(index);
                }
                row_response.context_menu(|ui| {
                    if matches!(
                        task.state,
                        State::Queued | State::Downloading | State::Retrying(_)
                    ) && ui.button("暂停").clicked()
                    {
                        *action = Some((index, 0));
                        ui.close_menu();
                    }
                    if matches!(
                        task.state,
                        State::Paused | State::Interrupted | State::Failed | State::Cancelled
                    ) && ui.button("继续").clicked()
                    {
                        *action = Some((index, 1));
                        ui.close_menu();
                    }
                    if ui.button("打开文件所在目录").clicked() {
                        *action = Some((index, 4));
                        ui.close_menu();
                    }
                    if ui
                        .add_enabled(can_delete, eframe::egui::Button::new("删除记录"))
                        .clicked()
                    {
                        *action = Some((index, 3));
                        ui.close_menu();
                    }
                });
            }
        });
    let offset_x = scroll_output.state.offset.x;
    ui.painter()
        .rect_filled(header_viewport, 0.0, crate::theme::surface2(dark));
    ui.painter().line_segment(
        [
            header_viewport.left_bottom(),
            header_viewport.right_bottom(),
        ],
        Stroke::new(1.0_f32, crate::theme::border(dark)),
    );
    let header_content = Rect::from_min_size(
        pos2(header_viewport.left() - offset_x, header_viewport.top()),
        Vec2::new(header_full_width, TABLE_HEADER_H),
    );
    let mut header_ui = ui.new_child(eframe::egui::UiBuilder::new().max_rect(header_content));
    header_ui.set_clip_rect(header_viewport);
    let [name_w, received_w, total_w, state_w, progress_w, actions_w] = header_widths;
    let check_w = TABLE_CHECK_W;
    let all_selected =
        !visible.is_empty() && visible.iter().all(|index| view.selected.contains(index));
    let mut toggle_all = false;
    let mut sort_clicked: Option<usize> = None;
    header_ui.horizontal(|ui| {
        ui.spacing_mut().item_spacing.x = 0.0;
        ui.allocate_ui_with_layout(
            Vec2::new(check_w, TABLE_HEADER_H),
            Layout::centered_and_justified(Direction::LeftToRight),
            |ui| {
                if select_checkbox(ui, all_selected, Some("全选可见任务")).clicked() {
                    toggle_all = true;
                }
            },
        );
        let mut column = |ui: &mut eframe::egui::Ui,
                          width: f32,
                          title: &str,
                          sort: usize,
                          numeric: bool,
                          resizable: bool| {
            let clicked = sortable_header_cell(
                ui,
                sort,
                width,
                title,
                numeric,
                view.sort == sort,
                view.descending,
                resizable.then(|| {
                    (
                        &mut download_widths[sort],
                        crate::settings::DOWNLOAD_WIDTHS_MIN[sort],
                    )
                }),
            );
            if clicked {
                sort_clicked = Some(sort);
            }
        };
        column(ui, name_w, "文件名", 0, false, true);
        column(ui, received_w, "已下载", 1, true, true);
        column(ui, total_w, "总大小", 2, true, true);
        column(ui, state_w, "状态", 3, false, true);
        column(ui, progress_w, "进度", 4, false, true);
        let (rect, _) =
            ui.allocate_exact_size(Vec2::new(actions_w, TABLE_HEADER_H), Sense::hover());
        ui.painter().text(
            pos2(rect.right() - 12.0, rect.center().y),
            Align2::RIGHT_CENTER,
            "操作",
            FontId::proportional(12.0),
            crate::theme::table_header_text(dark),
        );
    });
    if toggle_all {
        if all_selected {
            for index in visible {
                view.selected.remove(index);
            }
        } else {
            view.selected.extend(visible.iter().copied());
        }
    }
    if let Some(column) = sort_clicked {
        view.sort_by_column(column);
    }
}

#[allow(clippy::too_many_arguments)]
fn show_download_cards(
    ui: &mut eframe::egui::Ui,
    tasks: &[Task],
    visible: &[usize],
    view: &mut TaskView,
    deleting: bool,
    busy: &HashSet<u64>,
    row_rects: &mut Vec<(usize, eframe::egui::Rect)>,
    action: &mut Option<(usize, u8)>,
) {
    use eframe::egui::{vec2, Align, Label, Layout, RichText, Sense, Vec2};
    let dark = ui.visuals().dark_mode;
    eframe::egui::ScrollArea::vertical()
        .id_salt("download_cards")
        .auto_shrink([false, false])
        .max_height((ui.available_height() - 36.0).max(100.0))
        .show(ui, |ui| {
            ui.style_mut().interaction.selectable_labels = false;
            let pad = 12.0_f32;
            let gap = 10.0_f32;
            let card_height = 170.0_f32;
            let inner_width = (ui.available_width() - pad * 2.0).max(220.0);
            let column_count = (((inner_width + gap) / (330.0 + gap)).floor() as usize).max(1);
            let card_width = ((inner_width - gap * (column_count.saturating_sub(1) as f32))
                / column_count as f32)
                .max(220.0);
            let content_width = (card_width - 24.0).max(160.0);
            ui.add_space(pad);
            for chunk in visible.chunks(column_count) {
                ui.horizontal_top(|ui| {
                    ui.spacing_mut().item_spacing = vec2(gap, 0.0);
                    ui.add_space(pad);
                    for &index in chunk {
                        let task = &tasks[index];
                        let selected = view.selected.contains(&index);
                        let can_delete = !deleting && !busy.contains(&task.id);
                        let mut toggle = false;
                        let mut card_action: Option<u8> = None;
                        let card = ui.allocate_ui_with_layout(
                            vec2(card_width, card_height),
                            Layout::top_down(Align::LEFT),
                            |ui| {
                                ui.set_min_size(vec2(card_width, card_height));
                                eframe::egui::Frame::new()
                                    .fill(if selected {
                                        crate::theme::table_selected(dark)
                                    } else {
                                        crate::theme::surface2(dark)
                                    })
                                    .stroke(eframe::egui::Stroke::new(
                                        1.0_f32,
                                        if selected {
                                            crate::theme::accent_border(dark)
                                        } else {
                                            crate::theme::border(dark)
                                        },
                                    ))
                                    .corner_radius(10.0)
                                    .inner_margin(eframe::egui::Margin::same(12))
                                    .show(ui, |ui| {
                                        ui.set_min_size(vec2(
                                            content_width,
                                            (card_height - 24.0).max(80.0),
                                        ));
                                        ui.set_max_width(content_width);
                                        ui.spacing_mut().item_spacing = Vec2::ZERO;
                                        ui.horizontal_top(|ui| {
                                            ui.spacing_mut().item_spacing.x = 8.0;
                                            if select_checkbox(ui, selected, None).clicked() {
                                                toggle = true;
                                            }
                                            let badge_width = state_badge_width(ui, task.state);
                                            let text_width =
                                                (ui.available_width() - badge_width - 8.0)
                                                    .max(60.0);
                                            ui.allocate_ui_with_layout(
                                                vec2(text_width, 36.0),
                                                Layout::top_down(Align::LEFT),
                                                |ui| {
                                                    ui.set_width(text_width);
                                                    ui.spacing_mut().item_spacing.y = 1.0;
                                                    let name = ui.add_sized(
                                                        [text_width, 18.0],
                                                        Label::new(
                                                            RichText::new(&task.name)
                                                                .size(13.0)
                                                                .strong()
                                                                .color(crate::theme::text(dark)),
                                                        )
                                                        .truncate()
                                                        .selectable(false)
                                                        .sense(Sense::click()),
                                                    );
                                                    let name = name.on_hover_text(&task.name);
                                                    if name.clicked() {
                                                        toggle = true;
                                                    }
                                                    ui.add_sized(
                                                        [text_width, 15.0],
                                                        Label::new(
                                                            RichText::new(task_subtitle(task))
                                                                .size(11.5)
                                                                .color(crate::theme::text3(dark)),
                                                        )
                                                        .truncate()
                                                        .selectable(false),
                                                    )
                                                    .on_hover_text(
                                                        task.target.display().to_string(),
                                                    );
                                                },
                                            );
                                            ui.with_layout(
                                                Layout::right_to_left(Align::Min),
                                                |ui| {
                                                    state_badge(ui, task.state);
                                                },
                                            );
                                        });
                                        ui.add_space(9.0);
                                        progress_block(ui, task, content_width, 34.0, 8.0, 25.0);
                                        ui.add_space(9.0);
                                        ui.horizontal(|ui| {
                                            ui.spacing_mut().item_spacing.x = 8.0;
                                            ui.add(
                                                Label::new(
                                                    RichText::new(format!(
                                                        "已下载 {} / {}",
                                                        format_size(task.received),
                                                        format_total(task.total)
                                                    ))
                                                    .size(12.0)
                                                    .color(crate::theme::text3(dark)),
                                                )
                                                .selectable(false),
                                            );
                                            ui.with_layout(
                                                Layout::right_to_left(Align::Center),
                                                |ui| {
                                                    ui.add(
                                                        Label::new(
                                                            RichText::new(format!(
                                                                "{} 线程",
                                                                task.chunk_threads
                                                            ))
                                                            .size(12.0)
                                                            .color(crate::theme::text3(dark)),
                                                        )
                                                        .selectable(false),
                                                    );
                                                },
                                            );
                                        });
                                        ui.add_space(9.0);
                                        let (line, _) = ui.allocate_exact_size(
                                            vec2(content_width, 1.0),
                                            Sense::hover(),
                                        );
                                        ui.painter().rect_filled(
                                            line,
                                            0.0,
                                            crate::theme::border(dark),
                                        );
                                        ui.add_space(6.0);
                                        ui.horizontal_wrapped(|ui| {
                                            ui.spacing_mut().item_spacing.x = 2.0;
                                            ui.spacing_mut().item_spacing.y = 2.0;
                                            for (op, icon, label, danger) in
                                                card_action_buttons(task.state)
                                            {
                                                let enabled = match op {
                                                    3 => can_delete,
                                                    4 => true,
                                                    _ => !deleting,
                                                };
                                                if icon_text_button(
                                                    ui,
                                                    label,
                                                    Some(icon),
                                                    BtnKind::Subtle,
                                                    false,
                                                    enabled,
                                                    danger,
                                                )
                                                .clicked()
                                                {
                                                    card_action = Some(op);
                                                }
                                            }
                                        });
                                    });
                            },
                        );
                        row_rects.push((index, card.response.rect));
                        if let Some(op) = card_action {
                            *action = Some((index, op));
                        }
                        if toggle && !view.selected.remove(&index) {
                            view.selected.insert(index);
                        }
                    }
                });
                ui.add_space(gap);
            }
            ui.add_space((pad - gap).max(0.0));
        });
}

fn downloads_empty_state(ui: &mut eframe::egui::Ui, filtered: bool, clear_filters: &mut bool) {
    use eframe::egui::{Align, Label, RichText, Stroke, StrokeKind, Vec2};
    let dark = ui.visuals().dark_mode;
    ui.add_space(24.0);
    ui.vertical_centered(|ui| {
        let (tile, _) = ui.allocate_exact_size(Vec2::splat(44.0), eframe::egui::Sense::hover());
        ui.painter()
            .rect_filled(tile, 12.0, crate::theme::surface2(dark));
        ui.painter().rect_stroke(
            tile,
            12.0,
            Stroke::new(1.0_f32, crate::theme::border(dark)),
            StrokeKind::Inside,
        );
        paint_icon(
            ui.painter(),
            eframe::egui::Rect::from_center_size(tile.center(), Vec2::splat(20.0)),
            Icon::Download,
            crate::theme::text2(dark),
        );
        ui.add_space(6.0);
        ui.label(
            RichText::new(if filtered {
                "没有符合条件的下载任务"
            } else {
                "暂无下载任务"
            })
            .size(13.5)
            .strong()
            .color(crate::theme::text(dark)),
        );
        ui.add_space(2.0);
        let body = if filtered {
            "当前筛选或搜索条件下没有任务，可调整条件或清除筛选。"
        } else {
            "在“模型解析”页勾选模型文件并加入下载队列后，任务会显示在这里。"
        };
        ui.add_sized(
            [440.0, 20.0],
            Label::new(
                RichText::new(body)
                    .size(12.5)
                    .color(crate::theme::text3(dark)),
            )
            .halign(Align::Center)
            .selectable(false),
        );
        if filtered {
            ui.add_space(6.0);
            if icon_text_button(ui, "清除筛选条件", None, BtnKind::Ghost, false, true, false)
                .clicked()
            {
                *clear_filters = true;
            }
        }
    });
    ui.add_space(24.0);
}

fn download_stat_cards(ui: &mut eframe::egui::Ui, tasks: &[Task]) {
    let dark = ui.visuals().dark_mode;
    let failed = tasks
        .iter()
        .filter(|task| matches!(task.state, State::Failed | State::Interrupted))
        .count();
    let (failed_fg, failed_bg) = if failed > 0 {
        (
            crate::theme::warning(dark),
            crate::theme::warning_soft(dark),
        )
    } else {
        (crate::theme::text2(dark), crate::theme::surface3(dark))
    };
    let cards = [
        (
            "下载中",
            tasks
                .iter()
                .filter(|task| task.state == State::Downloading)
                .count(),
            Icon::Download,
            crate::theme::accent_for(dark),
            crate::theme::accent_soft(dark),
        ),
        (
            "等待中",
            tasks
                .iter()
                .filter(|task| matches!(task.state, State::Queued | State::Retrying(_)))
                .count(),
            Icon::List,
            crate::theme::text2(dark),
            crate::theme::surface3(dark),
        ),
        (
            "已完成",
            tasks
                .iter()
                .filter(|task| task.state == State::Complete)
                .count(),
            Icon::Check,
            crate::theme::success(dark),
            crate::theme::success_soft(dark),
        ),
        ("失败 / 已中断", failed, Icon::X, failed_fg, failed_bg),
    ];
    use eframe::egui::{pos2, Align2, FontId, Rect, Sense, Stroke, StrokeKind, Vec2};
    let gap = 10.0;
    let total_width = ui.available_width();
    let (row_rect, _) = ui.allocate_exact_size(Vec2::new(total_width, 54.0), Sense::hover());
    if !ui.is_rect_visible(row_rect) {
        return;
    }
    let card_width = ((total_width - gap * 3.0) / 4.0).max(120.0);
    let painter = ui.painter();
    for (i, (label, value, icon, fg, bg)) in cards.into_iter().enumerate() {
        let left = row_rect.left() + i as f32 * (card_width + gap);
        let card = Rect::from_min_size(
            pos2(left, row_rect.top()),
            Vec2::new(card_width, row_rect.height()),
        );
        painter.rect_filled(card, 10.0, crate::theme::surface(dark));
        painter.rect_stroke(
            card,
            10.0,
            Stroke::new(1.0_f32, crate::theme::border(dark)),
            StrokeKind::Inside,
        );
        let tile = Rect::from_min_size(
            pos2(card.left() + 13.0, card.center().y - 16.0),
            Vec2::splat(32.0),
        );
        painter.rect_filled(tile, 8.0, bg);
        paint_icon(
            painter,
            Rect::from_center_size(tile.center(), Vec2::splat(16.0)),
            icon,
            fg,
        );
        let text_x = tile.right() + 10.0;
        painter.text(
            pos2(text_x, card.center().y - 9.0),
            Align2::LEFT_CENTER,
            value.to_string(),
            FontId::proportional(17.0),
            crate::theme::text(dark),
        );
        painter.text(
            pos2(text_x, card.center().y + 10.0),
            Align2::LEFT_CENTER,
            label,
            FontId::proportional(11.5),
            crate::theme::text3(dark),
        );
    }
}

#[cfg(test)]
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

fn default_history_path(home: &Path) -> PathBuf {
    #[cfg(test)]
    {
        let _ = home;
        static TEST_HISTORY: AtomicU64 = AtomicU64::new(1);
        std::env::temp_dir().join(format!(
            "aicraft-test-history-{}-{}.json",
            std::process::id(),
            TEST_HISTORY.fetch_add(1, Ordering::Relaxed)
        ))
    }
    #[cfg(not(test))]
    {
        std::env::var_os("LOCALAPPDATA")
            .map(PathBuf::from)
            .unwrap_or_else(|| home.to_owned())
            .join("AICraft")
            .join("tasks.json")
    }
}

impl Default for Downloads {
    fn default() -> Self {
        let home = std::env::var_os("USERPROFILE")
            .map(PathBuf::from)
            .unwrap_or_else(std::env::temp_dir);
        let history = default_history_path(&home);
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
            speed_limit_kbps: 0,
            mirror_fallback: true,
            credentials: crate::search::Credentials::default(),
            columns: crate::settings::TaskColumns::default(),
            history,
            controls: HashMap::new(),
            tx,
            rx,
            message: None,
            notice: None,
            queue_dialog: None,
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
    pub fn header_actions(&mut self, ui: &mut eframe::egui::Ui) {
        let has_active = self.tasks.iter().any(|task| {
            matches!(
                task.state,
                State::Downloading | State::Queued | State::Retrying(_)
            )
        });
        let has_resumable = self
            .tasks
            .iter()
            .any(|task| matches!(task.state, State::Paused | State::Interrupted));
        let has_unfinished = self.tasks.iter().any(|task| {
            matches!(
                task.state,
                State::Downloading
                    | State::Queued
                    | State::Retrying(_)
                    | State::Paused
                    | State::Interrupted
            )
        });
        let has_completed = self.tasks.iter().any(|task| task.state == State::Complete);
        let enabled = !self.deleting;
        // Right-to-left layout: visual order matches the mock
        // (全部暂停 / 全部继续 / 取消全部 / 清除已完成).
        if icon_text_button(
            ui,
            "清除已完成",
            Some(Icon::Trash),
            BtnKind::Ghost,
            false,
            enabled && has_completed,
            false,
        )
        .clicked()
        {
            self.pending_delete = None;
            self.clear_completed();
        }
        if icon_text_button(
            ui,
            "取消全部",
            Some(Icon::X),
            BtnKind::Ghost,
            false,
            enabled && has_unfinished,
            true,
        )
        .clicked()
        {
            self.confirm_cancel_all = true;
        }
        if icon_text_button(
            ui,
            "全部继续",
            Some(Icon::Play),
            BtnKind::Ghost,
            false,
            enabled && has_resumable,
            false,
        )
        .clicked()
        {
            self.resume_all();
        }
        if icon_text_button(
            ui,
            "全部暂停",
            Some(Icon::Pause),
            BtnKind::Ghost,
            false,
            enabled && has_active,
            false,
        )
        .clicked()
        {
            self.pause_all();
        }
        let has_exportable = self
            .tasks
            .iter()
            .any(|task| !matches!(task.state, State::Complete | State::Cancelled));
        if icon_text_button(
            ui,
            "导出队列",
            Some(Icon::List),
            BtnKind::Ghost,
            false,
            enabled && has_exportable,
            false,
        )
        .clicked()
        {
            self.message = None;
            self.queue_dialog = Some((true, choose_queue_file(true)));
        }
        if icon_text_button(
            ui,
            "导入队列",
            Some(Icon::File),
            BtnKind::Ghost,
            false,
            enabled,
            false,
        )
        .clicked()
        {
            self.message = None;
            self.queue_dialog = Some((false, choose_queue_file(false)));
        }
    }

    pub fn set_concurrency(&mut self, count: usize) {
        self.concurrency = count.clamp(1, 8);
        self.schedule();
    }

    /// 启动时自动恢复上次未完成的任务；返回恢复的任务数量。
    pub fn resume_interrupted(&mut self) -> usize {
        let mut count = 0;
        for task in &mut self.tasks {
            if task.state == State::Interrupted
                && (task.url.starts_with("http://") || task.url.starts_with("https://"))
                && task.target.is_absolute()
            {
                task.state = State::Queued;
                task.error = None;
                count += 1;
            }
        }
        if count > 0 {
            crate::settings::log(&format!("自动恢复 {count} 个未完成下载任务"));
            self.save();
            self.schedule();
        }
        count
    }

    /// 导出队列中未完成（含暂停、中断、失败）的任务为 JSON。
    pub fn export_queue(&self) -> Result<String, String> {
        let tasks: Vec<QueueEntry> = self
            .tasks
            .iter()
            .filter(|task| !matches!(task.state, State::Complete | State::Cancelled))
            .map(|task| QueueEntry {
                name: task.name.clone(),
                url: task.url.clone(),
                target: task.target.clone(),
                total: task.total,
                sha256: task.sha256.clone(),
                chunk_threads: task.chunk_threads,
            })
            .collect();
        if tasks.is_empty() {
            return Err("没有可导出的未完成任务".into());
        }
        serde_json::to_string_pretty(&QueueFile { version: 1, tasks })
            .map_err(|error| format!("导出队列失败：{error}"))
    }

    pub fn export_queue_to(&self, path: &Path) -> Result<usize, String> {
        let content = self.export_queue()?;
        let count = serde_json::from_str::<QueueFile>(&content)
            .map(|file| file.tasks.len())
            .unwrap_or(0);
        fs::write(path, content).map_err(|error| format!("写入队列文件失败：{error}"))?;
        Ok(count)
    }

    /// 导入队列 JSON：跳过与现有任务重复的条目，并校验地址与目标路径。
    pub fn import_queue(&mut self, content: &str) -> Result<QueueImportSummary, String> {
        let trimmed = content.trim().trim_start_matches('\u{feff}');
        if trimmed.is_empty() {
            return Err("队列文件为空".into());
        }
        let value: serde_json::Value =
            serde_json::from_str(trimmed).map_err(|error| format!("队列文件解析失败：{error}"))?;
        let entries: Vec<QueueEntry> = match value.get("tasks") {
            Some(tasks) => serde_json::from_value(tasks.clone())
                .map_err(|error| format!("队列文件格式无效：{error}"))?,
            None => serde_json::from_value(value)
                .map_err(|error| format!("队列文件格式无效：{error}"))?,
        };
        let mut summary = QueueImportSummary::default();
        for entry in entries {
            let Some(name) = entry
                .target
                .file_name()
                .and_then(|name| name.to_str())
                .and_then(safe_name)
            else {
                summary.invalid += 1;
                continue;
            };
            let url = entry.url.trim().to_owned();
            if !(url.starts_with("https://") || url.starts_with("http://")) {
                summary.invalid += 1;
                continue;
            }
            if !entry.target.is_absolute() {
                summary.invalid += 1;
                continue;
            }
            let duplicate = self.tasks.iter().any(|task| {
                !matches!(task.state, State::Cancelled)
                    && (same_target(&task.target, &entry.target)
                        || (!task.url.is_empty() && task.url == url))
            });
            if duplicate {
                summary.duplicates += 1;
                continue;
            }
            let task = Task {
                id: next_task_id(),
                name,
                url,
                target: entry.target,
                state: State::Queued,
                received: 0,
                total: entry.total,
                sha256: entry
                    .sha256
                    .map(|hash| hash.trim().to_owned())
                    .filter(|hash| !hash.is_empty()),
                overwrite: false,
                chunk_threads: entry.chunk_threads.clamp(1, MAX_SEGMENT_THREADS),
                error: None,
                speed: 0.0,
            };
            self.tasks.push(task);
            summary.added += 1;
        }
        if summary.added > 0 {
            self.save();
            self.schedule();
        }
        Ok(summary)
    }

    pub fn import_queue_from(&mut self, path: &Path) -> Result<QueueImportSummary, String> {
        let content =
            fs::read_to_string(path).map_err(|error| format!("读取队列文件失败：{error}"))?;
        self.import_queue(&content)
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
                ConflictKind::SameSource => (
                    "已有相同来源的下载任务",
                    format!(
                        "已有一个相同下载地址的任务：{}。继续下载会重复下载同一文件。",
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
        if let Some(notice) = &self.notice {
            ui.colored_label(crate::theme::accent_for(ui.visuals().dark_mode), notice);
        }
        ui.add_space(2.0);
        eframe::egui::Frame::new()
            .fill(crate::theme::surface(dark))
            .stroke(eframe::egui::Stroke::new(
                1.0_f32,
                crate::theme::border(dark),
            ))
            .corner_radius(12.0)
            .inner_margin(eframe::egui::Margin::symmetric(12, 10))
            .show(ui, |ui| {
                ui.set_width(ui.available_width());
                ui.horizontal(|ui| {
                    ui.spacing_mut().item_spacing.x = 8.0;
                    eframe::egui::Frame::new()
                        .fill(crate::theme::input_bg(dark))
                        .stroke(eframe::egui::Stroke::new(
                            1.0_f32,
                            crate::theme::border_strong(dark),
                        ))
                        .corner_radius(8.0)
                        .inner_margin(eframe::egui::Margin::symmetric(10, 0))
                        .show(ui, |ui| {
                            ui.set_height(32.0);
                            ui.set_width(240.0);
                            ui.horizontal_centered(|ui| {
                                ui.spacing_mut().item_spacing.x = 6.0;
                                let (icon, _) = ui.allocate_exact_size(
                                    eframe::egui::vec2(15.0, 15.0),
                                    eframe::egui::Sense::hover(),
                                );
                                paint_icon(
                                    ui.painter(),
                                    icon,
                                    Icon::Search,
                                    crate::theme::text3(dark),
                                );
                                let (edit_rect, _) = ui.allocate_exact_size(
                                    eframe::egui::vec2(ui.available_width(), 32.0),
                                    eframe::egui::Sense::hover(),
                                );
                                crate::singleline_text_field(
                                    ui,
                                    "download_search_input",
                                    edit_rect,
                                    4,
                                    eframe::egui::TextEdit::singleline(&mut self.view.query)
                                        .hint_text(
                                            eframe::egui::RichText::new("查找文件")
                                                .color(crate::theme::text3(dark)),
                                        )
                                        .frame(false)
                                        .text_color(crate::theme::text(dark)),
                                )
                                .on_hover_text("按文件名搜索，忽略大小写");
                            });
                        });
                    ui.scope(|ui| {
                        ui.spacing_mut().interact_size.y = 32.0;
                        ui.spacing_mut().button_padding = eframe::egui::vec2(9.0, 6.0);
                        eframe::egui::ComboBox::from_id_salt("task_filter")
                            .width(132.0)
                            .selected_text(
                                eframe::egui::RichText::new(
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
                                .size(12.5)
                                .color(crate::theme::text(dark)),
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
                    });
                    let toggle_width = segmented_toggle_width(ui);
                    let remaining = ui.available_width() - toggle_width;
                    if remaining > 0.0 {
                        ui.add_space(remaining);
                    }
                    segmented_toggle(ui, &mut self.columns.table_view);
                });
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
        let mut action: Option<(usize, u8)> = None;
        let mut clear_filters = false;
        let list_panel = ui.available_rect_before_wrap();
        let mut row_rects: Vec<(usize, eframe::egui::Rect)> = Vec::new();
        let mut header_rect: Option<eframe::egui::Rect> = None;
        {
            let dark = ui.visuals().dark_mode;
            let busy: HashSet<u64> = self.controls.keys().copied().collect();
            eframe::egui::Frame::new()
                .fill(crate::theme::surface(dark))
                .stroke(eframe::egui::Stroke::new(
                    1.0_f32,
                    crate::theme::border(dark),
                ))
                .corner_radius(12.0)
                .inner_margin(eframe::egui::Margin::same(1))
                .show(ui, |ui| {
                    ui.set_width(ui.available_width());
                    ui.spacing_mut().item_spacing.y = 0.0;
                    eframe::egui::Frame::new()
                        .fill(crate::theme::surface2(dark))
                        .corner_radius(eframe::egui::CornerRadius {
                            nw: 11,
                            ne: 11,
                            sw: 0,
                            se: 0,
                        })
                        .inner_margin(eframe::egui::Margin::symmetric(10, 6))
                        .show(ui, |ui| {
                            ui.set_width(ui.available_width());
                            ui.horizontal(|ui| {
                                ui.spacing_mut().item_spacing.x = 4.0;
                                let visible = self.view.indices(&self.tasks);
                                if icon_text_button(
                                    ui,
                                    "全选可见",
                                    None,
                                    BtnKind::Subtle,
                                    false,
                                    !visible.is_empty(),
                                    false,
                                )
                                .clicked()
                                {
                                    self.view.selected.extend(visible);
                                }
                                let has_selected = !self.view.selected.is_empty();
                                if icon_text_button(
                                    ui,
                                    "清除选择",
                                    None,
                                    BtnKind::Subtle,
                                    false,
                                    has_selected,
                                    false,
                                )
                                .clicked()
                                {
                                    self.view.selected.clear();
                                }
                                let count_label = if has_selected {
                                    format!("已选择 {} 条任务", self.view.selected.len())
                                } else {
                                    "未选择任务".to_owned()
                                };
                                ui.add_space(2.0);
                                ui.add(
                                    eframe::egui::Label::new(
                                        eframe::egui::RichText::new(count_label)
                                            .size(12.0)
                                            .color(crate::theme::text3(dark)),
                                    )
                                    .selectable(false),
                                );
                                ui.with_layout(
                                    eframe::egui::Layout::right_to_left(
                                        eframe::egui::Align::Center,
                                    ),
                                    |ui| {
                                        ui.spacing_mut().item_spacing.x = 4.0;
                                        let can_delete = self.can_delete_selected();
                                        if icon_text_button(
                                            ui,
                                            "删除所选",
                                            Some(Icon::Trash),
                                            BtnKind::Subtle,
                                            false,
                                            can_delete,
                                            true,
                                        )
                                        .clicked()
                                        {
                                            self.confirm_selected_delete = true;
                                            self.delete_local = false;
                                        }
                                        if icon_text_button(
                                            ui,
                                            "继续所选",
                                            Some(Icon::Play),
                                            BtnKind::Subtle,
                                            false,
                                            !self.deleting && has_selected,
                                            false,
                                        )
                                        .clicked()
                                        {
                                            for i in self.view.selected.clone() {
                                                if matches!(
                                                    self.tasks[i].state,
                                                    State::Paused
                                                        | State::Interrupted
                                                        | State::Failed
                                                        | State::Cancelled
                                                ) {
                                                    self.resume(i);
                                                }
                                            }
                                        }
                                        if icon_text_button(
                                            ui,
                                            "暂停所选",
                                            Some(Icon::Pause),
                                            BtnKind::Subtle,
                                            false,
                                            !self.deleting && has_selected,
                                            false,
                                        )
                                        .clicked()
                                        {
                                            for i in self.view.selected.clone() {
                                                self.pause(i);
                                            }
                                        }
                                    },
                                );
                            });
                        });
                    let (line, _) = ui.allocate_exact_size(
                        eframe::egui::vec2(ui.available_width(), 1.0),
                        eframe::egui::Sense::hover(),
                    );
                    ui.painter()
                        .rect_filled(line, 0.0, crate::theme::border(dark));
                    let visible = self.view.indices(&self.tasks);
                    if visible.is_empty() {
                        downloads_empty_state(ui, true, &mut clear_filters);
                    } else {
                        if self.columns.table_view {
                            show_download_table(
                                ui,
                                &self.tasks,
                                &visible,
                                &mut self.view,
                                &mut self.columns.download_widths,
                                self.deleting,
                                &busy,
                                &mut row_rects,
                                &mut header_rect,
                                &mut action,
                            );
                        } else {
                            show_download_cards(
                                ui,
                                &self.tasks,
                                &visible,
                                &mut self.view,
                                self.deleting,
                                &busy,
                                &mut row_rects,
                                &mut action,
                            );
                        }
                        let shown = self.view.indices(&self.tasks).len();
                        let selected = self.view.selected.len();
                        let (line, _) = ui.allocate_exact_size(
                            eframe::egui::vec2(ui.available_width(), 1.0),
                            eframe::egui::Sense::hover(),
                        );
                        ui.painter()
                            .rect_filled(line, 0.0, crate::theme::border(dark));
                        eframe::egui::Frame::new()
                            .fill(crate::theme::surface2(dark))
                            .corner_radius(eframe::egui::CornerRadius {
                                nw: 0,
                                ne: 0,
                                sw: 11,
                                se: 11,
                            })
                            .inner_margin(eframe::egui::Margin::symmetric(12, 8))
                            .show(ui, |ui| {
                                ui.set_width(ui.available_width());
                                ui.horizontal(|ui| {
                                    ui.spacing_mut().item_spacing.x = 10.0;
                                    ui.add(
                                        eframe::egui::Label::new(
                                            eframe::egui::RichText::new(format!(
                                                "显示 {shown} / {} 条任务 · 已选择 {selected} 条",
                                                self.tasks.len()
                                            ))
                                            .size(12.0)
                                            .color(crate::theme::text2(dark)),
                                        )
                                        .selectable(false),
                                    );
                                    ui.with_layout(
                                        eframe::egui::Layout::right_to_left(
                                            eframe::egui::Align::Center,
                                        ),
                                        |ui| {
                                            let hint = if self.columns.table_view {
                                                "点击表头可切换排序方向"
                                            } else {
                                                "卡片视图"
                                            };
                                            ui.add(
                                                eframe::egui::Label::new(
                                                    eframe::egui::RichText::new(hint)
                                                        .size(12.0)
                                                        .color(crate::theme::text3(dark)),
                                                )
                                                .selectable(false),
                                            );
                                        },
                                    );
                                });
                            });
                    }
                });
        }
        if clear_filters {
            self.view.filter = 0;
            self.view.query.clear();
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
            let Some((name, target)) = target_path(&root, &file) else {
                self.message = Some("文件名无效".into());
                continue;
            };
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
            if let Some(existing) = active.clone().find(|t| {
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
        if !task.url.trim().is_empty() {
            if let Some(existing) =
                active.find(|t| unfinished(t) && !t.url.is_empty() && t.url == task.url)
            {
                return Some((
                    ConflictKind::SameSource,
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
            let speed_limit_kbps = self.speed_limit_kbps;
            let mirror_fallback = self.mirror_fallback;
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
                            speed_limit_kbps,
                            mirror_fallback,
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
        if let Some((save, receiver)) = self.queue_dialog.take() {
            match receiver.try_recv() {
                Ok(result) => match result {
                    Ok(Some(path)) => {
                        let path = PathBuf::from(path);
                        if save {
                            match self.export_queue_to(&path) {
                                Ok(count) => {
                                    self.message = None;
                                    self.notice =
                                        Some(format!("已导出 {count} 个任务到 {}", path.display()));
                                }
                                Err(error) => self.message = Some(error),
                            }
                        } else {
                            match self.import_queue_from(&path) {
                                Ok(summary) => {
                                    self.message = None;
                                    let mut parts =
                                        vec![format!("已导入 {} 个任务", summary.added)];
                                    if summary.duplicates > 0 {
                                        parts.push(format!(
                                            "跳过 {} 个重复任务",
                                            summary.duplicates
                                        ));
                                    }
                                    if summary.invalid > 0 {
                                        parts.push(format!("忽略 {} 个无效条目", summary.invalid));
                                    }
                                    self.notice = Some(parts.join("，"));
                                }
                                Err(error) => self.message = Some(error),
                            }
                        }
                    }
                    Ok(None) => {}
                    Err(error) => self.message = Some(format!("选择队列文件失败：{error}")),
                },
                Err(mpsc::TryRecvError::Disconnected) => {}
                Err(mpsc::TryRecvError::Empty) => self.queue_dialog = Some((save, receiver)),
            }
        }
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
                        let failure = if state == State::Failed {
                            error
                                .as_deref()
                                .map(|message| format!("（{}）", classify_failure(message).label()))
                                .unwrap_or_default()
                        } else {
                            String::new()
                        };
                        crate::settings::log(&format!(
                            "下载任务 {}：{}{}",
                            self.tasks[i].name,
                            state.label(),
                            failure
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
            let root = PathBuf::from(self.directory.trim());
            cleanup(&self.tasks[index].target);
            prune_empty_dirs(&self.tasks[index].target, &root);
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
                let root = PathBuf::from(self.directory.trim());
                cleanup(&task.target);
                prune_empty_dirs(&task.target, &root);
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
            let root = PathBuf::from(self.directory.trim());
            self.deleting = true;
            std::thread::spawn(move || {
                let results = tasks
                    .into_iter()
                    .map(|task| {
                        let result = if task.state == State::Complete {
                            match fs::remove_file(&task.target) {
                                Ok(()) => {
                                    prune_empty_dirs(&task.target, &root);
                                    Ok(())
                                }
                                Err(error) if error.kind() == std::io::ErrorKind::NotFound => {
                                    prune_empty_dirs(&task.target, &root);
                                    Ok(())
                                }
                                Err(error) => Err(error.to_string()),
                            }
                        } else {
                            cleanup(&task.target);
                            prune_empty_dirs(&task.target, &root);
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
        let root = PathBuf::from(self.directory.trim());
        self.deleting = true;
        std::thread::spawn(move || {
            let result = if task.state == State::Complete {
                match fs::remove_file(&task.target) {
                    Ok(()) => {
                        prune_empty_dirs(&task.target, &root);
                        Ok(())
                    }
                    Err(error) if error.kind() == std::io::ErrorKind::NotFound => {
                        prune_empty_dirs(&task.target, &root);
                        Ok(())
                    }
                    Err(error) => Err(error.to_string()),
                }
            } else {
                cleanup(&task.target);
                prune_empty_dirs(&task.target, &root);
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
                let (tile, _) =
                    ui.allocate_exact_size(egui::vec2(44.0, 44.0), egui::Sense::hover());
                ui.painter()
                    .rect_filled(tile, 12.0, crate::theme::surface2(dark));
                ui.painter().rect_stroke(
                    tile,
                    12.0,
                    Stroke::new(1.0_f32, crate::theme::border(dark)),
                    egui::StrokeKind::Inside,
                );
                paint_icon(
                    ui.painter(),
                    egui::Rect::from_center_size(tile.center(), egui::Vec2::splat(20.0)),
                    Icon::Download,
                    crate::theme::text2(dark),
                );
                ui.add_space(8.0);
                ui.label(
                    RichText::new("暂无下载任务")
                        .size(13.5)
                        .strong()
                        .color(crate::theme::text(dark)),
                );
                ui.add_space(2.0);
                ui.label(
                    RichText::new("在“模型解析”页勾选模型文件并加入下载队列后，任务会显示在这里。")
                        .size(12.5)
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

/// 在 Hugging Face 官方站点与 hf-mirror.com 之间切换；其他站点返回 None。
fn alternate_mirror_url(original: &str) -> Option<String> {
    let mut url = reqwest::Url::parse(original).ok()?;
    if url.scheme() != "https" {
        return None;
    }
    let host = match url.host_str()? {
        "huggingface.co" => "hf-mirror.com",
        "hf-mirror.com" => "huggingface.co",
        _ => return None,
    };
    url.set_host(Some(host)).ok()?;
    Some(url.into())
}

/// 弹出系统文件对话框选择队列 JSON 的保存或打开路径。
type QueueDialogReceiver = mpsc::Receiver<Result<Option<String>, String>>;

fn choose_queue_file(save: bool) -> QueueDialogReceiver {
    let (tx, rx) = mpsc::channel();
    std::thread::spawn(move || {
        let dialog = if save {
            "$d = New-Object System.Windows.Forms.SaveFileDialog; $d.Title = '导出下载队列'; $d.Filter = 'JSON 文件 (*.json)|*.json'; $d.FileName = 'aicraft-queue.json'"
        } else {
            "$d = New-Object System.Windows.Forms.OpenFileDialog; $d.Title = '导入下载队列'; $d.Filter = 'JSON 文件 (*.json)|*.json|所有文件 (*.*)|*.*'"
        };
        let script = format!(
            "[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false); Add-Type -AssemblyName System.Windows.Forms; {dialog}; if ($d.ShowDialog() -eq 'OK') {{ [Console]::Write($d.FileName) }}; $d.Dispose()"
        );
        let mut command = std::process::Command::new("powershell.exe");
        command.args(["-NoProfile", "-NonInteractive", "-STA", "-Command", &script]);
        #[cfg(windows)]
        {
            use std::os::windows::process::CommandExt;
            command.creation_flags(0x08000000);
        }
        let result = command
            .output()
            .map_err(|error| error.to_string())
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

/// 限速器：按平均速率节流，支持在暂停/取消时及时退出等待。
struct RateLimiter {
    bytes_per_sec: f64,
    sent: u64,
    start: Instant,
}

impl RateLimiter {
    fn new(limit_kbps: u64) -> Self {
        Self {
            bytes_per_sec: limit_kbps as f64 * 1024.0,
            sent: 0,
            start: Instant::now(),
        }
    }

    fn delay_for(&self, bytes: u64) -> std::time::Duration {
        if self.bytes_per_sec <= 0.0 {
            return std::time::Duration::ZERO;
        }
        let expected =
            std::time::Duration::from_secs_f64((self.sent + bytes) as f64 / self.bytes_per_sec);
        expected.saturating_sub(self.start.elapsed())
    }

    async fn consume_with(&mut self, bytes: u64, control: Option<&AtomicU8>) {
        self.sent += bytes;
        if self.bytes_per_sec <= 0.0 {
            return;
        }
        loop {
            if control.is_some_and(|control| control.load(Ordering::Relaxed) != 0) {
                break;
            }
            let wait = self.delay_for(0).min(std::time::Duration::from_millis(100));
            if wait.is_zero() {
                break;
            }
            tokio::time::sleep(wait).await;
        }
    }

    async fn consume(&mut self, bytes: u64, control: &AtomicU8) {
        self.consume_with(bytes, Some(control)).await;
    }

    async fn consume_uninterruptible(&mut self, bytes: u64) {
        self.consume_with(bytes, None).await;
    }
}

/// 下载失败原因分类，用于界面与日志展示。
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum FailureKind {
    Disk,
    Validation,
    Content,
    Timeout,
    Auth,
    NotFound,
    RateLimited,
    Server,
    Network,
    Other,
}

impl FailureKind {
    pub fn label(self) -> &'static str {
        match self {
            Self::Disk => "磁盘或写入错误",
            Self::Validation => "文件校验失败",
            Self::Content => "内容校验失败",
            Self::Timeout => "连接或传输超时",
            Self::Auth => "权限或凭据问题",
            Self::NotFound => "资源不存在",
            Self::RateLimited => "触发服务器限流",
            Self::Server => "服务器错误",
            Self::Network => "网络连接错误",
            Self::Other => "其他错误",
        }
    }
}

pub fn classify_failure(message: &str) -> FailureKind {
    let text = message.to_ascii_lowercase();
    if text.contains("磁盘空间不足") || text.contains("落盘失败") || text.contains("备份文件已存在")
    {
        FailureKind::Disk
    } else if text.contains("sha-256")
        || text.contains("大小校验")
        || text.contains("续传位置")
        || text.contains("版本已变化")
    {
        FailureKind::Validation
    } else if text.contains("网页或 json") || text.contains("内容是网页") {
        FailureKind::Content
    } else if text.contains("超时") || text.contains("timed out") {
        FailureKind::Timeout
    } else if text.contains("http 401")
        || text.contains("http 403")
        || text.contains("登录")
        || text.contains("令牌")
        || text.contains("拒绝下载")
    {
        FailureKind::Auth
    } else if text.contains("http 404") || text.contains("http 410") {
        FailureKind::NotFound
    } else if text.contains("http 429") || text.contains("限流") {
        FailureKind::RateLimited
    } else if text.contains("http 5") {
        FailureKind::Server
    } else if text.contains("连接")
        || text.contains("connect")
        || text.contains("dns")
        || text.contains("network")
        || text.contains("tls")
        || text.contains("request")
    {
        FailureKind::Network
    } else {
        FailureKind::Other
    }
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

/// 计算任务保存路径：整仓库下载时放入仓库子目录，并保留仓库内相对目录结构。
fn target_path(root: &Path, file: &ModelFile) -> Option<(String, PathBuf)> {
    let name = safe_name(&file.path)?;
    let mut directory = root.to_path_buf();
    if let Some(folder) = file.target_subdir.as_deref().and_then(safe_name) {
        directory.push(folder);
        let segments: Vec<&str> = file
            .path
            .split(['/', '\\'])
            .filter(|segment| !segment.is_empty())
            .collect();
        for segment in &segments[..segments.len().saturating_sub(1)] {
            directory.push(safe_name(segment)?);
        }
    }
    let target = directory.join(&name);
    Some((name, target))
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

/// 判断路径是否位于保存根目录之下（不包含根目录本身）。
fn path_within(path: &Path, root: &Path) -> bool {
    let path_parts: Vec<_> = path.components().collect();
    let root_parts: Vec<_> = root.components().collect();
    if root_parts.is_empty() || path_parts.len() <= root_parts.len() {
        return false;
    }
    root_parts.iter().zip(&path_parts).all(|(left, right)| {
        if cfg!(windows) {
            left.as_os_str()
                .to_string_lossy()
                .eq_ignore_ascii_case(&right.as_os_str().to_string_lossy())
        } else {
            left == right
        }
    })
}

/// 删除任务文件后，自下而上清理保存根目录内变空的仓库/子目录，且不会删除根目录。
fn prune_empty_dirs(target: &Path, root: &Path) {
    let mut current = target.parent();
    while let Some(dir) = current {
        if !path_within(dir, root) {
            break;
        }
        if fs::remove_dir(dir).is_err() {
            break;
        }
        current = dir.parent();
    }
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
        0,
        false,
    )
    .await
}

async fn transfer_with_credentials(
    index: u64,
    task: &Task,
    control: &AtomicU8,
    tx: &mpsc::Sender<Event>,
    credentials: &crate::search::Credentials,
    speed_limit_kbps: u64,
    mirror_fallback: bool,
) -> Result<State, String> {
    let mut active_url = task.url.clone();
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
        let options = TransferOptions {
            url: active_url.clone(),
            speed_limit_kbps,
        };
        match transfer_authenticated(index, task, control, tx, credentials, &options).await {
            Ok(state) => return Ok(state),
            Err(error) if error.retryable && attempt < 3 => {
                let retry = attempt + 1;
                let _ = tx.send(Event::Retrying(index, retry));
                if mirror_fallback {
                    if let Some(alternate) = alternate_mirror_url(&active_url) {
                        if alternate != active_url {
                            crate::settings::log(&format!(
                                "下载源失败，切换备用地址重试：{}",
                                task.name
                            ));
                        }
                        active_url = alternate;
                    }
                }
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
    let options = TransferOptions {
        url: task.url.clone(),
        speed_limit_kbps: 0,
    };
    transfer_authenticated(
        index,
        task,
        control,
        tx,
        &crate::search::Credentials::default(),
        &options,
    )
    .await
}

struct TransferOptions {
    url: String,
    speed_limit_kbps: u64,
}

async fn transfer_authenticated(
    index: u64,
    task: &Task,
    control: &AtomicU8,
    tx: &mpsc::Sender<Event>,
    credentials: &crate::search::Credentials,
    options: &TransferOptions,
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
        let source = task_source(&options.url);
        let client = reqwest::Client::builder()
            .user_agent(crate::USER_AGENT)
            .build()
            .map_err(|e| e.to_string())?;
        let mut url = download_url(&options.url);
        if source == crate::search::Source::Civitai {
            if let Some(token) = credentials.token(source) {
                url = add_civitai_token(&url, token)?;
            }
        }
        if offset == 0 {
            match segmented(
                &client,
                &url,
                task,
                control,
                index,
                tx,
                source,
                credentials,
                options.speed_limit_kbps,
            )
            .await
            {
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
            .is_some_and(|value| blocks_download_content_type(value, is_json_file(&task.name)))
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
        let mut limiter = RateLimiter::new(options.speed_limit_kbps);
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
            limiter.consume(chunk.len() as u64, control).await;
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
    speed_limit_kbps: u64,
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
    let allow_json = is_json_file(&task.name);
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
                    .is_some_and(|value| blocks_download_content_type(value, allow_json))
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
            let mut limiter = RateLimiter::new(speed_limit_kbps / threads as u64);
            while let Some(chunk) = response.chunk().await.map_err(|_| ())? {
                count += chunk.len() as u64;
                if count > end - start + 1 {
                    return Err(());
                }
                file.write_all(&chunk).map_err(|_| ())?;
                limiter.consume_uninterruptible(chunk.len() as u64).await;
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
    if is_html_file(&part)? || (!is_json_file(&task.name) && is_json_response(&part, length)?) {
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

fn mime_type(content_type: &str) -> String {
    content_type
        .split(';')
        .next()
        .unwrap_or("")
        .trim()
        .to_ascii_lowercase()
}

fn is_html_content_type(content_type: &str) -> bool {
    matches!(
        mime_type(content_type).as_str(),
        "text/html" | "application/xhtml+xml"
    )
}

fn is_json_content_type(content_type: &str) -> bool {
    let mime = mime_type(content_type);
    mime == "application/json" || mime.ends_with("+json")
}

/// JSON 辅助文件允许保存 JSON 响应；HTML 网页无论什么扩展名都拦截。
fn blocks_download_content_type(content_type: &str, allow_json: bool) -> bool {
    is_html_content_type(content_type) || (is_json_content_type(content_type) && !allow_json)
}

fn is_json_file(name: &str) -> bool {
    Path::new(name)
        .extension()
        .is_some_and(|extension| extension.eq_ignore_ascii_case("json"))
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
        assert!(is_json_content_type("Application/JSON; charset=utf-8"));
        assert!(is_html_content_type("text/html"));
        assert!(!is_json_content_type("application/octet-stream"));
        assert!(!is_html_content_type("application/octet-stream"));
        assert!(blocks_download_content_type("application/json", false));
        assert!(!blocks_download_content_type("application/json", true));
        assert!(blocks_download_content_type("text/html", true));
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
    fn json_auxiliary_downloads_are_saved_while_html_is_blocked() {
        let root = temp_root("json-download");
        let body = br#"{"hidden_size": 4096}"#;
        let mut task = test_task(
            "config.json",
            root.join("config.json"),
            State::Downloading,
            None,
        );
        fs::write(partial(&task.target), body).unwrap();
        task.total = Some(body.len() as u64);
        assert_eq!(
            finish_download(&task, &AtomicU8::new(0)).unwrap(),
            State::Complete
        );
        assert_eq!(fs::read(&task.target).unwrap(), body);

        let mut weight = test_task(
            "model.bin",
            root.join("model.bin"),
            State::Downloading,
            None,
        );
        fs::write(partial(&weight.target), body).unwrap();
        weight.total = Some(body.len() as u64);
        let error = finish_download(&weight, &AtomicU8::new(0)).unwrap_err();
        assert!(error.contains("JSON"));
        assert!(!weight.target.exists());

        let page = b"<!DOCTYPE html><html></html>";
        let mut html = test_task(
            "other.json",
            root.join("other.json"),
            State::Downloading,
            None,
        );
        fs::write(partial(&html.target), page).unwrap();
        html.total = Some(page.len() as u64);
        let error = finish_download(&html, &AtomicU8::new(0)).unwrap_err();
        assert!(error.contains("网页"));
        assert!(!html.target.exists());
        fs::remove_dir_all(&root).unwrap();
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
            speed_limit_kbps: 0,
            mirror_fallback: true,
            credentials: crate::search::Credentials::default(),
            columns: crate::settings::TaskColumns::default(),
            history: root.join("tasks.json"),
            controls: HashMap::new(),
            tx,
            rx,
            message: None,
            notice: None,
            queue_dialog: None,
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
    fn deleting_paused_repository_task_removes_empty_repository_folder() {
        let root = temp_root("prune-paused");
        let repo = root.join("Qwen2.5B");
        let nested = repo.join("sub");
        fs::create_dir_all(&nested).unwrap();
        let target = nested.join("model.safetensors");
        ensure_data_dir(&target).unwrap();
        fs::write(partial(&target), b"partial").unwrap();
        fs::write(tag_file(&target), b"tag").unwrap();
        fs::write(segment_manifest(&target), b"{}").unwrap();
        let mut downloads = test_downloads(&root);
        downloads.deleting = false;
        downloads
            .tasks
            .push(test_task("model.safetensors", target, State::Paused, None));
        downloads.delete_task(0, true);
        let event = downloads
            .rx
            .recv_timeout(std::time::Duration::from_secs(5))
            .unwrap();
        downloads.tx.send(event).unwrap();
        downloads.poll(&eframe::egui::Context::default());
        assert!(downloads.tasks.is_empty());
        assert!(
            !repo.exists(),
            "empty repository folder should be removed after deleting paused task"
        );
        assert!(root.exists(), "save root must be preserved");
        fs::remove_dir_all(&root).unwrap();
    }

    #[test]
    fn deleting_completed_repository_file_keeps_non_empty_repository_folder() {
        let root = temp_root("prune-complete");
        let repo = root.join("Qwen2.5B");
        fs::create_dir_all(&repo).unwrap();
        let target = repo.join("config.json");
        fs::write(&target, b"{}").unwrap();
        fs::write(repo.join("model.safetensors"), b"model").unwrap();
        let mut downloads = test_downloads(&root);
        downloads.deleting = false;
        downloads.tasks.push(test_task(
            "config.json",
            target.clone(),
            State::Complete,
            None,
        ));
        downloads.delete_task(0, true);
        let event = downloads
            .rx
            .recv_timeout(std::time::Duration::from_secs(5))
            .unwrap();
        downloads.tx.send(event).unwrap();
        downloads.poll(&eframe::egui::Context::default());
        assert!(!target.exists());
        assert!(
            repo.exists(),
            "repository folder with remaining files must be kept"
        );
        fs::remove_dir_all(&root).unwrap();
    }

    #[test]
    fn deleting_completed_repository_file_removes_empty_repository_folder() {
        let root = temp_root("prune-complete-empty");
        let repo = root.join("Qwen2.5B");
        fs::create_dir_all(&repo).unwrap();
        let target = repo.join("config.json");
        fs::write(&target, b"{}").unwrap();
        let mut downloads = test_downloads(&root);
        downloads.deleting = false;
        downloads.tasks.push(test_task(
            "config.json",
            target.clone(),
            State::Complete,
            None,
        ));
        downloads.delete_task(0, true);
        let event = downloads
            .rx
            .recv_timeout(std::time::Duration::from_secs(5))
            .unwrap();
        downloads.tx.send(event).unwrap();
        downloads.poll(&eframe::egui::Context::default());
        assert!(!target.exists());
        assert!(!repo.exists());
        assert!(root.exists(), "save root must be preserved");
        fs::remove_dir_all(&root).unwrap();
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
            speed_limit_kbps: 0,
            mirror_fallback: true,
            credentials: crate::search::Credentials::default(),
            columns: crate::settings::TaskColumns::default(),
            history: root.join("tasks.json"),
            controls: HashMap::new(),
            tx,
            rx,
            message: None,
            notice: None,
            queue_dialog: None,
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
            speed_limit_kbps: 0,
            mirror_fallback: true,
            credentials: crate::search::Credentials::default(),
            columns: crate::settings::TaskColumns::default(),
            history: root.join("tasks.json"),
            controls: HashMap::from([(2, control.clone())]),
            tx,
            rx,
            message: None,
            notice: None,
            queue_dialog: None,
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
    fn enqueue_places_repository_files_inside_repository_folder() {
        let root = temp_root("repository-folder");
        let mut downloads = test_downloads(&root);
        let mut config = test_model_file("config.json", None);
        config.repository = "lzt987/Qwen2.5B".into();
        config.target_subdir = Some("Qwen2.5B".into());
        let mut nested = test_model_file("sub/model.safetensors", None);
        nested.repository = "lzt987/Qwen2.5B".into();
        nested.target_subdir = Some("Qwen2.5B".into());
        let plain = test_model_file("plain.safetensors", None);
        downloads.enqueue(vec![config, nested, plain]);
        assert_eq!(downloads.tasks.len(), 3);
        assert_eq!(
            downloads.tasks[0].target,
            root.join("Qwen2.5B").join("config.json")
        );
        assert_eq!(
            downloads.tasks[1].target,
            root.join("Qwen2.5B").join("sub").join("model.safetensors")
        );
        assert_eq!(downloads.tasks[2].target, root.join("plain.safetensors"));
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
            target_subdir: None,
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
            speed_limit_kbps: 0,
            mirror_fallback: true,
            credentials: crate::search::Credentials::default(),
            columns: crate::settings::TaskColumns::default(),
            history: root.join("tasks.json"),
            controls: HashMap::new(),
            tx,
            rx,
            message: None,
            notice: None,
            queue_dialog: None,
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
            0,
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

    fn pointer_click(point: eframe::egui::Pos2) -> Vec<eframe::egui::Event> {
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
    }

    fn run_downloads_ui(
        ctx: &eframe::egui::Context,
        downloads: &mut Downloads,
        events: Vec<eframe::egui::Event>,
    ) -> eframe::egui::FullOutput {
        let screen = eframe::egui::Rect::from_min_size(
            eframe::egui::Pos2::ZERO,
            eframe::egui::vec2(1200.0, 800.0),
        );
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
    }

    #[test]
    fn downloads_header_actions_render_in_mock_order_and_pause_all() {
        let ctx = eframe::egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut downloads = Downloads::default();
        downloads.tasks.clear();
        downloads.deleting = false;
        let mut queued = test_task(
            "queued.safetensors",
            PathBuf::from("queued.safetensors"),
            State::Queued,
            None,
        );
        queued.id = 1;
        let mut paused = test_task(
            "paused.safetensors",
            PathBuf::from("paused.safetensors"),
            State::Paused,
            None,
        );
        paused.id = 2;
        let mut complete = test_task(
            "done.safetensors",
            PathBuf::from("done.safetensors"),
            State::Complete,
            None,
        );
        complete.id = 3;
        downloads.tasks.extend([queued, paused, complete]);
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
                    eframe::egui::CentralPanel::default().show(ctx, |ui| {
                        ui.with_layout(
                            eframe::egui::Layout::right_to_left(eframe::egui::Align::Center),
                            |ui| downloads.header_actions(ui),
                        );
                    });
                },
            )
        };
        let output = run(&mut downloads, vec![]);
        let pause = find_download_text_center(&output, "全部暂停").expect("全部暂停 rendered");
        let resume = find_download_text_center(&output, "全部继续").expect("全部继续 rendered");
        let cancel = find_download_text_center(&output, "取消全部").expect("取消全部 rendered");
        let clear = find_download_text_center(&output, "清除已完成").expect("清除已完成 rendered");
        assert!(
            pause.x < resume.x && resume.x < cancel.x && cancel.x < clear.x,
            "header actions should follow the mock order"
        );
        run(
            &mut downloads,
            vec![eframe::egui::Event::PointerMoved(pause)],
        );
        for _ in 0..3 {
            run(&mut downloads, pointer_click(pause));
            if downloads.tasks[0].state == State::Paused {
                break;
            }
        }
        assert_eq!(downloads.tasks[0].state, State::Paused);
    }

    #[test]
    fn download_table_headers_toggle_sort() {
        let ctx = eframe::egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut downloads = Downloads::default();
        downloads.tasks.clear();
        let mut first = test_task("small.bin", PathBuf::from("small.bin"), State::Paused, None);
        first.id = 1;
        first.received = 10;
        first.total = Some(100);
        let mut second = test_task("large.bin", PathBuf::from("large.bin"), State::Paused, None);
        second.id = 2;
        second.received = 90;
        second.total = Some(900);
        downloads.tasks.extend([first, second]);
        let output = run_downloads_ui(&ctx, &mut downloads, vec![]);
        let header = find_download_text_center(&output, "总大小").expect("总大小 header");
        run_downloads_ui(
            &ctx,
            &mut downloads,
            vec![eframe::egui::Event::PointerMoved(header)],
        );
        for _ in 0..3 {
            run_downloads_ui(&ctx, &mut downloads, pointer_click(header));
            if downloads.view.sort == 2 {
                break;
            }
        }
        assert_eq!(downloads.view.sort, 2);
        assert!(!downloads.view.descending);
        assert_eq!(downloads.view.indices(&downloads.tasks), vec![0, 1]);
        for _ in 0..3 {
            run_downloads_ui(&ctx, &mut downloads, pointer_click(header));
            if downloads.view.descending {
                break;
            }
        }
        assert!(downloads.view.descending);
        assert_eq!(downloads.view.indices(&downloads.tasks), vec![1, 0]);
    }

    #[test]
    fn filtered_empty_state_clears_filters() {
        let ctx = eframe::egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut downloads = Downloads::default();
        downloads.tasks.clear();
        let mut task = test_task(
            "model.safetensors",
            PathBuf::from("model.safetensors"),
            State::Paused,
            None,
        );
        task.id = 1;
        downloads.tasks.push(task);
        downloads.view.query = "no-such-file".into();
        let output = run_downloads_ui(&ctx, &mut downloads, vec![]);
        assert!(find_download_text_center(&output, "没有符合条件的下载任务").is_some());
        let clear = find_download_text_center(&output, "清除筛选条件").expect("清除筛选条件");
        run_downloads_ui(
            &ctx,
            &mut downloads,
            vec![eframe::egui::Event::PointerMoved(clear)],
        );
        for _ in 0..3 {
            run_downloads_ui(&ctx, &mut downloads, pointer_click(clear));
            if downloads.view.query.is_empty() {
                break;
            }
        }
        assert!(downloads.view.query.is_empty());
        assert_eq!(downloads.view.filter, 0);
    }

    #[test]
    fn card_view_renders_mock_labels_and_actions() {
        let ctx = eframe::egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut downloads = Downloads::default();
        downloads.tasks.clear();
        downloads.columns.table_view = false;
        let mut task = test_task(
            "card-model.safetensors",
            PathBuf::from("card-model.safetensors"),
            State::Paused,
            None,
        );
        task.id = 1;
        task.received = 10;
        task.total = Some(100);
        downloads.tasks.push(task);
        let output = run_downloads_ui(&ctx, &mut downloads, vec![]);
        for text in [
            "卡片视图",
            "已下载 10 B / 100 B",
            "4 线程",
            "已保留临时文件 · 已下载 10 B",
            "继续",
            "取消",
            "删除",
        ] {
            assert!(
                find_download_text_center(&output, text).is_some(),
                "card view should render {text}"
            );
        }
    }

    #[test]
    fn progress_meta_and_subtitle_match_states() {
        let mut task = test_task(
            "model.safetensors",
            PathBuf::from("model.safetensors"),
            State::Complete,
            None,
        );
        task.url = "https://huggingface.co/org/repo/resolve/main/model.safetensors".into();
        assert_eq!(task_subtitle(&task), "org/repo · Hugging Face");
        assert_eq!(progress_meta(&task), "大小校验通过 · 已原子落盘");
        task.state = State::Queued;
        task.chunk_threads = 4;
        assert_eq!(progress_meta(&task), "等待调度 · 分块线程 4");
        task.state = State::Paused;
        task.received = 10;
        assert_eq!(progress_meta(&task), "已保留临时文件 · 已下载 10 B");
        task.state = State::Retrying(2);
        assert_eq!(progress_meta(&task), "等待自动重试（2/3）");
        task.state = State::Failed;
        task.error = Some("连接被重置".into());
        assert_eq!(progress_meta(&task), "网络连接错误：连接被重置");
        task.state = State::Interrupted;
        task.error = None;
        assert_eq!(progress_meta(&task), "上次退出时未完成，点击继续可断点续传");
        task.state = State::Cancelled;
        assert_eq!(progress_meta(&task), "已取消并清理临时文件");
    }

    #[test]
    fn stat_cards_share_one_row_and_height() {
        let ctx = eframe::egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut downloads = Downloads::default();
        downloads.tasks.clear();
        for (i, state) in [
            State::Downloading,
            State::Queued,
            State::Complete,
            State::Failed,
        ]
        .into_iter()
        .enumerate()
        {
            let mut task = test_task(
                format!("stat-{i}.bin").as_str(),
                PathBuf::from(format!("stat-{i}.bin")),
                state,
                None,
            );
            task.id = i as u64 + 1;
            downloads.tasks.push(task);
        }
        let output = run_downloads_ui(&ctx, &mut downloads, vec![]);
        let labels = ["下载中", "等待中", "已完成", "失败 / 已中断"];
        let centers: Vec<_> = labels
            .iter()
            .map(|label| {
                find_download_text_center(&output, label)
                    .unwrap_or_else(|| panic!("stat label {label} rendered"))
            })
            .collect();
        for pair in centers.windows(2) {
            assert!(
                (pair[0].y - pair[1].y).abs() < 0.5,
                "stat card labels must share one baseline: {:?}",
                centers
            );
            assert!(
                pair[0].x < pair[1].x,
                "stat cards must be laid out left to right: {:?}",
                centers
            );
        }
    }

    #[test]
    fn card_view_wraps_into_rows_and_fits_width() {
        let ctx = eframe::egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut downloads = Downloads::default();
        downloads.tasks.clear();
        downloads.columns.table_view = false;
        for i in 0..4 {
            let mut task = test_task(
                format!("wrap-{i}.safetensors").as_str(),
                PathBuf::from(format!("wrap-{i}.safetensors")),
                State::Paused,
                None,
            );
            task.id = i as u64 + 1;
            task.received = 10;
            task.total = Some(100);
            downloads.tasks.push(task);
        }
        let output = run_downloads_ui(&ctx, &mut downloads, vec![]);
        let names: Vec<_> = (0..4)
            .map(|i| {
                find_download_text_center(&output, &format!("wrap-{i}.safetensors"))
                    .unwrap_or_else(|| panic!("wrap-{i} rendered"))
            })
            .collect();
        let first_y = names[0].y;
        let same_row = names
            .iter()
            .filter(|pos| (pos.y - first_y).abs() < 0.5)
            .count();
        assert_eq!(
            same_row, 3,
            "at 1200px width the four cards should wrap 3 + 1, positions: {:?}",
            names
        );
        assert!(
            names[3].y > first_y + 100.0,
            "fourth card should wrap below"
        );
        assert!(
            (names[3].x - names[0].x).abs() < 0.5,
            "wrapped card should align with the first column"
        );
        for pos in &names {
            assert!(pos.x > 0.0 && pos.x < 1200.0, "card text within window");
            assert!(pos.y < 800.0, "card text within window");
        }
    }

    #[test]
    fn download_table_layout_fits_default_and_keeps_widened_columns() {
        let defaults = crate::settings::TaskColumns::default().download_widths;
        let (widths, total) = download_table_layout(&defaults, 898.0);
        assert!(
            total <= 898.0,
            "default table must fit available width: {total}"
        );
        assert_eq!(total, 897.0);
        assert!(widths[0] > defaults[0] as f32);
        assert_eq!(widths[0], defaults[0] as f32 + 13.0);
        for (index, width) in widths.iter().enumerate().skip(1) {
            assert_eq!(
                *width, defaults[index] as f32,
                "other columns keep their saved width"
            );
        }

        let widened = [700, 200, 200, 200, 300, 150];
        let (widths, total) = download_table_layout(&widened, 898.0);
        assert_eq!(&widths, &[700.0, 200.0, 200.0, 200.0, 300.0, 150.0]);
        assert_eq!(
            total,
            TABLE_CHECK_W + 700.0 + 200.0 + 200.0 + 200.0 + 300.0 + 150.0
        );

        let (narrow, _) = download_table_layout(&[1, 1, 1, 1, 1, 1], 898.0);
        for (index, width) in narrow.iter().enumerate().skip(1) {
            assert_eq!(*width, crate::settings::DOWNLOAD_WIDTHS_MIN[index] as f32);
        }
        assert!(narrow[0] >= crate::settings::DOWNLOAD_WIDTHS_MIN[0] as f32);
    }

    #[test]
    fn header_resize_width_rounds_and_clamps() {
        assert_eq!(resized_column_width(268, 30.0, 140), 298);
        assert_eq!(resized_column_width(268, -30.4, 140), 238);
        assert_eq!(resized_column_width(150, -100.0, 140), 140);
        assert_eq!(resized_column_width(880, 50.0, 140), 900);
    }

    fn run_table_frame(
        ctx: &eframe::egui::Context,
        tasks: &[Task],
        view: &mut TaskView,
        columns: &mut crate::settings::TaskColumns,
        events: Vec<eframe::egui::Event>,
    ) -> Option<(eframe::egui::Rect, f32)> {
        let screen = eframe::egui::Rect::from_min_size(
            eframe::egui::Pos2::ZERO,
            eframe::egui::vec2(1160.0, 760.0),
        );
        let mut header_rect = None;
        let mut row_rects = Vec::new();
        let mut action = None;
        let busy = HashSet::new();
        let visible: Vec<usize> = (0..tasks.len()).collect();
        let mut available = 0.0_f32;
        let _ = ctx.run(
            eframe::egui::RawInput {
                screen_rect: Some(screen),
                events,
                ..Default::default()
            },
            |ctx| {
                eframe::egui::CentralPanel::default().show(ctx, |ui| {
                    available = ui.available_width();
                    show_download_table(
                        ui,
                        tasks,
                        &visible,
                        view,
                        &mut columns.download_widths,
                        false,
                        &busy,
                        &mut row_rects,
                        &mut header_rect,
                        &mut action,
                    );
                });
            },
        );
        header_rect.map(|rect| (rect, available))
    }

    #[test]
    fn table_headers_resize_by_dragging_grip() {
        let ctx = eframe::egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut task = test_task("a.bin", PathBuf::from("a.bin"), State::Paused, None);
        task.id = 1;
        let tasks = [task];
        let mut view = TaskView::default();
        let mut columns = crate::settings::TaskColumns::default();
        let (header, available) = run_table_frame(&ctx, &tasks, &mut view, &mut columns, vec![])
            .expect("table header rendered");
        let sort_before = (view.sort, view.descending);
        let grip = |columns: &crate::settings::TaskColumns| {
            let name_width = download_table_layout(&columns.download_widths, available).0[0];
            eframe::egui::pos2(
                header.left() + TABLE_CHECK_W + name_width - 4.0,
                header.center().y,
            )
        };
        let start = grip(&columns);
        let button = |pos, pressed| eframe::egui::Event::PointerButton {
            pos,
            button: eframe::egui::PointerButton::Primary,
            pressed,
            modifiers: eframe::egui::Modifiers::default(),
        };
        run_table_frame(
            &ctx,
            &tasks,
            &mut view,
            &mut columns,
            vec![eframe::egui::Event::PointerMoved(start)],
        );
        run_table_frame(
            &ctx,
            &tasks,
            &mut view,
            &mut columns,
            vec![button(start, true)],
        );
        for step in [30.0_f32, 60.0] {
            let pos = start + eframe::egui::vec2(step, 0.0);
            run_table_frame(
                &ctx,
                &tasks,
                &mut view,
                &mut columns,
                vec![eframe::egui::Event::PointerMoved(pos)],
            );
        }
        let end = start + eframe::egui::vec2(60.0, 0.0);
        run_table_frame(
            &ctx,
            &tasks,
            &mut view,
            &mut columns,
            vec![button(end, false)],
        );
        assert!(
            columns.download_widths[0] > 280,
            "dragging right should widen 文件名, got {}",
            columns.download_widths[0]
        );
        assert_eq!(
            (view.sort, view.descending),
            sort_before,
            "dragging the grip must not trigger sorting"
        );

        // 向左大幅拖动应被限制在最小宽度。
        let start = grip(&columns);
        run_table_frame(
            &ctx,
            &tasks,
            &mut view,
            &mut columns,
            vec![eframe::egui::Event::PointerMoved(start)],
        );
        run_table_frame(
            &ctx,
            &tasks,
            &mut view,
            &mut columns,
            vec![button(start, true)],
        );
        let left = start + eframe::egui::vec2(-600.0, 0.0);
        run_table_frame(
            &ctx,
            &tasks,
            &mut view,
            &mut columns,
            vec![eframe::egui::Event::PointerMoved(left)],
        );
        run_table_frame(
            &ctx,
            &tasks,
            &mut view,
            &mut columns,
            vec![button(left, false)],
        );
        assert_eq!(
            columns.download_widths[0],
            crate::settings::DOWNLOAD_WIDTHS_MIN[0]
        );
    }

    #[test]
    fn download_table_uses_saved_column_widths() {
        let ctx = eframe::egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut downloads = Downloads::default();
        downloads.tasks.clear();
        let mut task = test_task("a.bin", PathBuf::from("a.bin"), State::Paused, None);
        task.id = 1;
        downloads.tasks.push(task);
        // 让列宽总和超过可用宽度，避免文件名列的弹性吸收干扰断言。
        downloads.columns.download_widths = [700, 86, 86, 104, 196, 104];
        let output = run_downloads_ui(&ctx, &mut downloads, vec![]);
        let progress_a = find_download_text_center(&output, "进度")
            .expect("进度 header")
            .x;
        let received_a = find_download_text_center(&output, "已下载")
            .expect("已下载 header")
            .x;

        downloads.columns.download_widths[3] = 154;
        let output = run_downloads_ui(&ctx, &mut downloads, vec![]);
        let progress_b = find_download_text_center(&output, "进度")
            .expect("进度 header")
            .x;
        assert!(
            ((progress_b - progress_a) - 50.0).abs() < 2.0,
            "saved 状态 width should shift later columns: {progress_a} -> {progress_b}"
        );

        downloads.columns.download_widths[0] = 900;
        let output = run_downloads_ui(&ctx, &mut downloads, vec![]);
        let received_c = find_download_text_center(&output, "已下载")
            .expect("已下载 header")
            .x;
        assert!(
            ((received_c - received_a) - 200.0).abs() < 2.0,
            "saved 文件名 width should shift later columns: {received_a} -> {received_c}"
        );
    }

    #[test]
    fn download_table_header_stays_fixed_while_rows_scroll() {
        let ctx = eframe::egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut downloads = Downloads::default();
        downloads.tasks.clear();
        downloads.deleting = false;
        for i in 0..40 {
            let name = format!("row-{i:02}.bin");
            let mut task = test_task(&name, PathBuf::from(&name), State::Paused, None);
            task.id = i as u64 + 1;
            downloads.tasks.push(task);
        }
        let row_y = |output: &eframe::egui::FullOutput, name: &str| {
            output.shapes.iter().find_map(|clipped| {
                if let eframe::egui::epaint::Shape::Text(shape) = &clipped.shape {
                    (shape.galley.text() == name).then_some(shape.pos.y)
                } else {
                    None
                }
            })
        };
        let output = run_downloads_ui(&ctx, &mut downloads, vec![]);
        let header_before = find_download_text_center(&output, "文件名").expect("header rendered");
        let row_before = row_y(&output, "row-05.bin").expect("row rendered");
        let pointer = eframe::egui::pos2(600.0, 420.0);
        let mut output = output;
        for _ in 0..4 {
            output = run_downloads_ui(
                &ctx,
                &mut downloads,
                vec![
                    eframe::egui::Event::PointerMoved(pointer),
                    eframe::egui::Event::MouseWheel {
                        unit: eframe::egui::MouseWheelUnit::Point,
                        delta: eframe::egui::vec2(0.0, -400.0),
                        modifiers: eframe::egui::Modifiers::default(),
                    },
                ],
            );
        }
        let header_after =
            find_download_text_center(&output, "文件名").expect("sticky header still rendered");
        let row_after = row_y(&output, "row-05.bin");
        assert!(
            (header_after.y - header_before.y).abs() < 0.5,
            "table header should stay fixed while scrolling: {header_before:?} -> {header_after:?}"
        );
        assert!(
            row_after.is_none_or(|y| y < row_before - 20.0),
            "rows should scroll under the fixed header: {row_before} -> {row_after:?}"
        );
    }

    #[test]
    fn default_table_width_fits_default_window_without_horizontal_scroll() {
        let ctx = eframe::egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut task = test_task("a.bin", PathBuf::from("a.bin"), State::Paused, None);
        task.id = 1;
        let tasks = [task];
        let mut view = TaskView::default();
        let mut columns = crate::settings::TaskColumns::default();
        let screen = eframe::egui::Rect::from_min_size(
            eframe::egui::Pos2::ZERO,
            eframe::egui::vec2(1160.0, 760.0),
        );
        let mut observed = (0.0_f32, 0.0_f32);
        let mut header_rect = None;
        let mut row_rects = Vec::new();
        let mut action = None;
        let busy = HashSet::new();
        let _ = ctx.run(
            eframe::egui::RawInput {
                screen_rect: Some(screen),
                events: vec![],
                ..Default::default()
            },
            |ctx| {
                eframe::egui::CentralPanel::default().show(ctx, |ui| {
                    let available = ui.available_width();
                    show_download_table(
                        ui,
                        &tasks,
                        &[0],
                        &mut view,
                        &mut columns.download_widths,
                        false,
                        &busy,
                        &mut row_rects,
                        &mut header_rect,
                        &mut action,
                    );
                    observed = (available, header_rect.map_or(0.0, |rect| rect.width()));
                });
            },
        );
        assert!(
            observed.1 <= observed.0,
            "default table width {} must not exceed available width {}",
            observed.1,
            observed.0
        );
        assert_eq!(row_rects.len(), 1);
        assert!(row_rects[0].1.right() <= header_rect.unwrap().right() + 0.5);
    }

    #[test]
    fn resume_interrupted_requeues_only_interrupted_tasks() {
        let root = temp_root("resume-interrupted");
        let mut downloads = test_downloads(&root);
        let mut interrupted = test_task(
            "interrupted.safetensors",
            root.join("interrupted.safetensors"),
            State::Interrupted,
            None,
        );
        interrupted.id = 1;
        interrupted.url = "https://example.com/interrupted.safetensors".into();
        interrupted.error = Some("上次退出时未完成".into());
        let mut paused = test_task(
            "paused.safetensors",
            root.join("paused.safetensors"),
            State::Paused,
            None,
        );
        paused.id = 2;
        let mut complete = test_task(
            "done.safetensors",
            root.join("done.safetensors"),
            State::Complete,
            None,
        );
        complete.id = 3;
        downloads.tasks.extend([interrupted, paused, complete]);
        downloads.concurrency = 1;
        downloads.deleting = true;
        assert_eq!(downloads.resume_interrupted(), 1);
        assert!(downloads.tasks[0].error.is_none());
        assert_eq!(downloads.tasks[0].state, State::Queued);
        assert_eq!(downloads.tasks[1].state, State::Paused);
        assert_eq!(downloads.tasks[2].state, State::Complete);
        assert_eq!(downloads.resume_interrupted(), 0);
        fs::remove_dir_all(&root).unwrap();
    }

    #[test]
    fn resume_interrupted_skips_tasks_without_valid_source() {
        let root = temp_root("resume-invalid");
        let mut downloads = test_downloads(&root);
        let mut invalid = test_task(
            "invalid.safetensors",
            root.join("invalid.safetensors"),
            State::Interrupted,
            None,
        );
        invalid.id = 1;
        downloads.tasks.push(invalid);
        downloads.deleting = true;
        assert_eq!(downloads.resume_interrupted(), 0);
        assert_eq!(downloads.tasks[0].state, State::Interrupted);
        fs::remove_dir_all(&root).unwrap();
    }

    #[test]
    fn default_downloads_in_tests_use_isolated_history() {
        let downloads = Downloads::default();
        let history = downloads.history.to_string_lossy().to_ascii_lowercase();
        assert!(history.contains("aicraft-test-history"), "{history}");
        let real = std::env::var_os("LOCALAPPDATA")
            .map(|path| PathBuf::from(path).join("AICraft").join("tasks.json"));
        assert_ne!(Some(downloads.history.clone()), real);
    }

    #[test]
    fn same_source_url_prompts_even_with_different_target() {
        let root = temp_root("conflict-source");
        let mut downloads = test_downloads(&root);
        let mut existing = test_task(
            "anima.safetensors",
            root.join("anima.safetensors"),
            State::Paused,
            None,
        );
        existing.id = 1;
        existing.url = "https://example.com/renamed.safetensors".into();
        downloads.tasks.push(existing);
        downloads.enqueue(vec![test_model_file("renamed.safetensors", None)]);
        assert_eq!(downloads.tasks.len(), 1);
        assert_eq!(downloads.conflicts.len(), 1);
        assert_eq!(downloads.conflicts[0].kind, ConflictKind::SameSource);
        downloads.resolve_conflict(1);
        assert_eq!(downloads.tasks.len(), 1, "覆盖选项不适用于重复来源任务");
        assert_eq!(downloads.conflicts.len(), 1);
        downloads.resolve_conflict(0);
        assert!(downloads.conflicts.is_empty());
        fs::remove_dir_all(&root).unwrap();
    }

    #[test]
    fn queue_export_and_import_roundtrip_skips_duplicates() {
        let root = temp_root("queue-export");
        let mut source = test_downloads(&root);
        let mut queued = test_task(
            "queued.safetensors",
            root.join("queued.safetensors"),
            State::Queued,
            None,
        );
        queued.id = 1;
        queued.url = "https://example.com/queued.safetensors".into();
        queued.total = Some(1024);
        let mut paused = test_task(
            "paused.safetensors",
            root.join("paused.safetensors"),
            State::Paused,
            None,
        );
        paused.id = 2;
        paused.url = "https://example.com/paused.safetensors".into();
        let mut complete = test_task(
            "done.safetensors",
            root.join("done.safetensors"),
            State::Complete,
            None,
        );
        complete.id = 3;
        complete.url = "https://example.com/done.safetensors".into();
        source.tasks.extend([queued, paused, complete]);
        let exported = source.export_queue().unwrap();
        let value: serde_json::Value = serde_json::from_str(&exported).unwrap();
        assert_eq!(value["version"], 1);
        assert_eq!(value["tasks"].as_array().unwrap().len(), 2);
        let file = root.join("queue.json");
        assert_eq!(source.export_queue_to(&file).unwrap(), 2);

        let mut all_complete = test_downloads(&root);
        all_complete.tasks.push(test_task(
            "done.safetensors",
            root.join("done.safetensors"),
            State::Complete,
            None,
        ));
        assert!(all_complete.export_queue().is_err());

        let target_root = temp_root("queue-import");
        let mut target = test_downloads(&target_root);
        target.deleting = true;
        let mut existing = test_task(
            "queued.safetensors",
            target_root.join("queued.safetensors"),
            State::Paused,
            None,
        );
        existing.id = 1;
        existing.url = "https://example.com/queued.safetensors".into();
        target.tasks.push(existing);
        let summary = target.import_queue_from(&file).unwrap();
        assert_eq!(summary.added, 1);
        assert_eq!(summary.duplicates, 1);
        assert_eq!(summary.invalid, 0);
        assert_eq!(target.tasks.len(), 2);
        assert_eq!(target.tasks[1].name, "paused.safetensors");
        assert_eq!(
            target.tasks[1].url,
            "https://example.com/paused.safetensors"
        );
        assert_eq!(target.tasks[1].state, State::Queued);

        let content = serde_json::json!({
            "version": 1,
            "tasks": [
                {
                    "name": "fresh.safetensors",
                    "url": "https://example.com/fresh.safetensors",
                    "target": target_root.join("fresh.safetensors"),
                    "total": 2048,
                    "sha256": " abc "
                },
                {
                    "name": "bad.safetensors",
                    "url": "ftp://example.com/bad.safetensors",
                    "target": target_root.join("bad.safetensors")
                },
                {
                    "name": "rel.safetensors",
                    "url": "https://example.com/rel.safetensors",
                    "target": "rel.safetensors"
                },
                {
                    "name": "dup.safetensors",
                    "url": "https://example.com/queued.safetensors",
                    "target": target_root.join("dup.safetensors")
                },
                {
                    "name": "fresh-again.safetensors",
                    "url": "https://example.com/fresh.safetensors",
                    "target": target_root.join("fresh-again.safetensors")
                }
            ]
        });
        let summary = target.import_queue(&content.to_string()).unwrap();
        assert_eq!(summary.added, 1);
        assert_eq!(summary.duplicates, 2);
        assert_eq!(summary.invalid, 2);
        assert_eq!(target.tasks.len(), 3);
        let fresh = &target.tasks[2];
        assert_eq!(fresh.name, "fresh.safetensors");
        assert_eq!(fresh.sha256.as_deref(), Some("abc"));
        assert_eq!(fresh.total, Some(2048));
        assert_eq!(fresh.chunk_threads, 4);
        assert!(target.import_queue("   ").is_err());
        assert!(target.import_queue("{bad json").is_err());
        fs::remove_dir_all(&root).unwrap();
        fs::remove_dir_all(&target_root).unwrap();
    }

    #[test]
    fn rate_limiter_computes_expected_delay() {
        let limiter = RateLimiter::new(0);
        assert_eq!(limiter.delay_for(1024), std::time::Duration::ZERO);
        let limiter = RateLimiter::new(1024);
        let delay = limiter.delay_for(1024 * 1024);
        assert!(
            delay >= std::time::Duration::from_millis(900),
            "1 MB at 1024 KB/s should wait about 1s, got {delay:?}"
        );
    }

    #[test]
    fn alternate_mirror_switches_only_huggingface_hosts() {
        assert_eq!(
            alternate_mirror_url("https://huggingface.co/org/repo/resolve/main/model.safetensors"),
            Some("https://hf-mirror.com/org/repo/resolve/main/model.safetensors".into())
        );
        assert_eq!(
            alternate_mirror_url("https://hf-mirror.com/org/repo/resolve/main/model.safetensors"),
            Some("https://huggingface.co/org/repo/resolve/main/model.safetensors".into())
        );
        assert_eq!(
            alternate_mirror_url("https://example.com/model.safetensors"),
            None
        );
        assert_eq!(
            alternate_mirror_url("http://huggingface.co/org/repo/resolve/main/model.safetensors"),
            None
        );
    }

    #[test]
    fn classify_failure_maps_messages_to_categories() {
        assert_eq!(classify_failure("HTTP 401 Unauthorized"), FailureKind::Auth);
        assert_eq!(
            classify_failure("HTTP 404 Not Found"),
            FailureKind::NotFound
        );
        assert_eq!(
            classify_failure("HTTP 429 Too Many Requests"),
            FailureKind::RateLimited
        );
        assert_eq!(
            classify_failure("HTTP 503 Service Unavailable"),
            FailureKind::Server
        );
        assert_eq!(classify_failure("请求超时"), FailureKind::Timeout);
        assert_eq!(
            classify_failure("SHA-256 校验失败"),
            FailureKind::Validation
        );
        assert_eq!(classify_failure("磁盘空间不足"), FailureKind::Disk);
        assert_eq!(
            classify_failure("内容是网页而不是模型文件"),
            FailureKind::Content
        );
        assert_eq!(classify_failure("连接被重置"), FailureKind::Network);
        assert_eq!(classify_failure("未知错误"), FailureKind::Other);
    }
}
