use eframe::egui;

pub mod credentials;
pub mod download;
pub mod plugins;
pub mod search;
mod search_ui;
pub mod settings;
mod theme;
pub mod window;

pub const ICON_PNG: &[u8] = include_bytes!("../aiji.png");

/// 部分 CDN（如魔塔 LFS）会拒绝 reqwest 的默认 UA，统一使用常见浏览器标识。
pub(crate) const USER_AGENT: &str = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/126.0.0.0 Safari/537.36";

pub(crate) fn resizable_table_header(
    ui: &mut egui::Ui,
    title: &str,
    width: &mut f32,
    id: impl std::hash::Hash,
    height: f32,
) -> egui::Response {
    use egui::{Align2, Sense, Stroke};
    let dark = ui.visuals().dark_mode;
    let (rect, response) = ui.allocate_exact_size(egui::vec2(*width, height), Sense::click());
    ui.painter()
        .rect_filled(rect, 0.0, crate::theme::table_header(dark));
    ui.painter().text(
        rect.center(),
        Align2::CENTER_CENTER,
        title,
        egui::FontId::proportional(13.5),
        crate::theme::table_header_text(dark),
    );
    ui.painter().line_segment(
        [rect.right_top(), rect.right_bottom()],
        Stroke::new(1.0_f32, crate::theme::row_divider(dark)),
    );
    let grip = egui::Rect::from_min_max(
        egui::pos2(rect.right() - 6.0, rect.top()),
        rect.right_bottom(),
    );
    let resize = ui.interact(grip, ui.id().with(("resize_header", id)), Sense::drag());
    if resize.hovered() || resize.dragged() {
        ui.ctx().set_cursor_icon(egui::CursorIcon::ResizeColumn);
    }
    if resize.dragged() {
        let delta = ui.input(|input| input.pointer.delta().x);
        *width = (*width + delta).clamp(64.0, 1000.0);
    }
    response
}

fn theme_toggle_label(dark: bool) -> &'static str {
    if dark {
        "切换到浅色主题"
    } else {
        "切换到深色主题"
    }
}

fn toggle_theme(dark: &mut bool) {
    *dark = !*dark;
}

fn theme_setting_row(ui: &mut egui::Ui, dark: &mut bool) {
    ui.horizontal(|ui| {
        ui.vertical(|ui| {
            ui.label(egui::RichText::new("颜色主题").strong());
            ui.label(
                egui::RichText::new(if *dark {
                    "当前使用深色主题"
                } else {
                    "当前使用浅色主题"
                })
                .weak(),
            );
        });
        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
            if ui
                .add_sized([172.0, 40.0], egui::Button::new(theme_toggle_label(*dark)))
                .clicked()
            {
                toggle_theme(dark);
            }
        });
    });
}

fn credential_input(
    ui: &mut egui::Ui,
    value: &mut String,
    revealed: &mut bool,
    _id: impl std::hash::Hash,
) -> bool {
    use egui::{Sense, Stroke};
    let width = ui.available_width();
    let frame = egui::Frame::new()
        .fill(ui.visuals().extreme_bg_color)
        .stroke(egui::Stroke::new(
            1.2_f32,
            ui.visuals().widgets.noninteractive.bg_stroke.color,
        ))
        .corner_radius(8.0)
        .inner_margin(egui::Margin::symmetric(9, 1))
        .show(ui, |ui| {
            ui.set_width((width - 2.0 * (9.0 + 1.2)).max(120.0));
            ui.horizontal(|ui| {
                ui.spacing_mut().item_spacing.x = 2.0;
                let field_width = (ui.available_width() - 36.0).max(80.0);
                let changed = ui
                    .add_sized(
                        [field_width, 34.0],
                        egui::TextEdit::singleline(value)
                            .password(!*revealed)
                            .frame(false)
                            .vertical_align(egui::Align::Center)
                            .hint_text("粘贴访问凭据"),
                    )
                    .changed();
                let (eye, response) =
                    ui.allocate_exact_size(egui::vec2(34.0, 34.0), Sense::click());
                if response.hovered() || response.has_focus() {
                    ui.painter().rect_filled(
                        eye.shrink(3.0),
                        5.0,
                        ui.visuals().widgets.hovered.bg_fill,
                    );
                }
                let color = if response.hovered() {
                    crate::theme::accent_for(ui.visuals().dark_mode)
                } else {
                    ui.visuals().weak_text_color()
                };
                let center = eye.center();
                let left = center + egui::vec2(-7.0, 0.0);
                let top = center + egui::vec2(0.0, -5.0);
                let right = center + egui::vec2(7.0, 0.0);
                let bottom = center + egui::vec2(0.0, 5.0);
                ui.painter().add(egui::Shape::line(
                    vec![left, top, right, bottom, left],
                    Stroke::new(1.5_f32, color),
                ));
                if *revealed {
                    ui.painter().circle_filled(center, 2.1, color);
                } else {
                    ui.painter().line_segment(
                        [
                            center + egui::vec2(-9.0, 8.0),
                            center + egui::vec2(9.0, -8.0),
                        ],
                        Stroke::new(1.7_f32, color),
                    );
                }
                if response.clicked() {
                    *revealed = !*revealed;
                }
                response.on_hover_text(if *revealed {
                    "隐藏凭据"
                } else {
                    "显示凭据"
                });
                changed
            })
            .inner
        });
    frame.inner
}

const SETTINGS_CARD_MARGIN: f32 = 18.0;
const SETTINGS_CARD_STROKE: f32 = 1.25;

fn settings_card<R>(
    ui: &mut egui::Ui,
    title: &str,
    description: &str,
    add_contents: impl FnOnce(&mut egui::Ui) -> R,
) -> R {
    // 单列卡片：标题、说明、分隔线都在卡片内部，宽度始终贴合内容区。
    let dark = ui.visuals().dark_mode;
    let card_outer_width = ui.available_width();
    let card_chrome = 2.0 * (SETTINGS_CARD_MARGIN + SETTINGS_CARD_STROKE);
    let card_inner_width = (card_outer_width - card_chrome).max(120.0);
    let mut result = None;
    egui::Frame::new()
        .fill(theme::surface(dark))
        .stroke(egui::Stroke::new(SETTINGS_CARD_STROKE, theme::border(dark)))
        .corner_radius(12.0)
        .inner_margin(egui::Margin::same(SETTINGS_CARD_MARGIN as i8))
        .show(ui, |ui| {
            ui.set_min_width(card_inner_width);
            ui.set_max_width(card_inner_width);
            ui.label(
                egui::RichText::new(title)
                    .size(14.5)
                    .strong()
                    .color(theme::text(dark)),
            );
            ui.add_space(2.0);
            ui.label(
                egui::RichText::new(description)
                    .size(12.0)
                    .color(theme::text3(dark)),
            );
            ui.add_space(8.0);
            let (line, _) =
                ui.allocate_exact_size(egui::vec2(ui.available_width(), 1.0), egui::Sense::hover());
            ui.painter().rect_filled(line, 0.0, theme::border(dark));
            ui.add_space(10.0);
            result = Some(
                ui.with_layout(egui::Layout::top_down(egui::Align::Min), add_contents)
                    .inner,
            );
        });
    result.expect("settings content is rendered")
}

fn settings_path_input(
    ui: &mut egui::Ui,
    label: &str,
    value: &mut String,
    button: &str,
    button_enabled: bool,
) -> bool {
    let narrow = ui.available_width() < 540.0;
    let mut clicked = false;
    if narrow {
        ui.label(egui::RichText::new(label).strong());
        ui.add_sized(
            [ui.available_width(), 38.0],
            egui::TextEdit::singleline(value).vertical_align(egui::Align::Center),
        );
        clicked = ui
            .add_enabled(
                button_enabled,
                egui::Button::new(button).min_size(egui::vec2(118.0, 38.0)),
            )
            .clicked();
    } else {
        ui.horizontal(|ui| {
            ui.allocate_ui_with_layout(
                egui::vec2(142.0, 38.0),
                egui::Layout::left_to_right(egui::Align::Center),
                |ui| {
                    ui.set_min_width(142.0);
                    ui.label(egui::RichText::new(label).strong());
                },
            );
            let button_width = 118.0;
            let input_width = (ui.available_width() - button_width - 8.0).max(120.0);
            ui.add_sized(
                [input_width, 38.0],
                egui::TextEdit::singleline(value).vertical_align(egui::Align::Center),
            );
            clicked = ui
                .add_enabled(
                    button_enabled,
                    egui::Button::new(button).min_size(egui::vec2(button_width, 38.0)),
                )
                .clicked();
        });
    }
    clicked
}

const CHUNK_THREAD_OPTIONS: [usize; 6] = [1, 2, 4, 8, 16, 32];

fn parse_concurrency_input(input: &str) -> Option<usize> {
    let text = input.trim();
    if text.is_empty() || !text.bytes().all(|byte| byte.is_ascii_digit()) {
        return None;
    }
    text.parse::<usize>()
        .ok()
        .filter(|value| (1..=8).contains(value))
}

/// 同时下载文件数：下拉列表逐个列出 1 到 8，也可以直接输入数字。
fn settings_concurrency_combo(ui: &mut egui::Ui, value: &mut usize) -> bool {
    let width = ui.available_width().max(120.0);
    let height = 42.0;
    let popup_id = ui.make_persistent_id("settings_concurrency_popup");
    let open = ui.memory(|m| m.is_popup_open(popup_id));
    let (rect, _) = ui.allocate_exact_size(egui::vec2(width, height), egui::Sense::hover());
    let arrow_width = 32.0;
    let arrow_rect =
        egui::Rect::from_min_max(egui::pos2(rect.max.x - arrow_width, rect.min.y), rect.max);
    let edit_rect = egui::Rect::from_min_max(rect.min, egui::pos2(arrow_rect.min.x, rect.max.y));
    let arrow_response = ui.interact(arrow_rect, popup_id.with("arrow"), egui::Sense::click());
    if arrow_response.hovered() {
        ui.ctx().set_cursor_icon(egui::CursorIcon::PointingHand);
    }
    let visuals = if open {
        ui.visuals().widgets.open
    } else if arrow_response.hovered() {
        ui.visuals().widgets.hovered
    } else {
        ui.visuals().widgets.inactive
    };
    ui.painter().rect(
        rect,
        visuals.corner_radius,
        visuals.weak_bg_fill,
        visuals.bg_stroke,
        egui::StrokeKind::Inside,
    );
    let arrow_center = arrow_rect.center();
    ui.painter().add(egui::Shape::convex_polygon(
        vec![
            egui::pos2(arrow_center.x - 5.0, arrow_center.y - 3.0),
            egui::pos2(arrow_center.x + 5.0, arrow_center.y - 3.0),
            egui::pos2(arrow_center.x, arrow_center.y + 3.0),
        ],
        visuals.fg_stroke.color,
        egui::Stroke::NONE,
    ));
    let mut changed = false;
    let buffer_id = popup_id.with("edit_buffer");
    let mut text = ui
        .memory(|m| m.data.get_temp::<String>(buffer_id))
        .unwrap_or_else(|| value.to_string());
    let text_color = visuals.fg_stroke.color;
    let mut finished_editing = false;
    ui.scope_builder(
        egui::UiBuilder::new().max_rect(edit_rect.shrink2(egui::vec2(6.0, 5.0))),
        |ui| {
            let response = ui.add_sized(
                ui.available_size(),
                egui::TextEdit::singleline(&mut text)
                    .frame(false)
                    .horizontal_align(egui::Align::Center)
                    .vertical_align(egui::Align::Center)
                    .char_limit(1)
                    .text_color(text_color),
            );
            if response.gained_focus() {
                // 聚焦时清空旧值，直接输入新数字即可覆盖。
                text.clear();
                ui.memory_mut(|m| {
                    m.data.insert_temp(buffer_id, String::new());
                });
            }
            if response.changed() {
                ui.memory_mut(|m| m.data.insert_temp(buffer_id, text.clone()));
                if let Some(parsed) = parse_concurrency_input(&text) {
                    if parsed != *value {
                        *value = parsed;
                        changed = true;
                    }
                }
            }
            if response.has_focus() && ui.input(|i| i.key_pressed(egui::Key::Enter)) {
                response.surrender_focus();
                finished_editing = true;
            } else if response.lost_focus() {
                finished_editing = true;
            }
        },
    );
    if finished_editing {
        ui.memory_mut(|m| m.data.remove::<String>(buffer_id));
    }
    if arrow_response.clicked() {
        ui.memory_mut(|m| m.toggle_popup(popup_id));
    }
    let anchor = ui.interact(rect, popup_id.with("anchor"), egui::Sense::hover());
    egui::popup::popup_below_widget(
        ui,
        popup_id,
        &anchor,
        egui::popup::PopupCloseBehavior::CloseOnClickOutside,
        |ui| {
            for option in 1..=8 {
                if ui
                    .selectable_label(*value == option, option.to_string())
                    .clicked()
                {
                    if *value != option {
                        *value = option;
                        changed = true;
                    }
                    ui.memory_mut(|m| {
                        m.data.remove::<String>(buffer_id);
                        m.close_popup();
                    });
                }
            }
        },
    );
    changed
}

/// 单文件分块线程数：仅提供 1、2、4、8、16、32 六档。
fn settings_chunk_threads_combo(ui: &mut egui::Ui, value: &mut usize) {
    let width = ui.available_width().max(120.0);
    ui.scope(|ui| {
        ui.spacing_mut().interact_size.y = 42.0;
        egui::ComboBox::from_id_salt("settings_chunk_threads")
            .width(width)
            .selected_text(value.to_string())
            .show_ui(ui, |ui| {
                for option in CHUNK_THREAD_OPTIONS {
                    ui.selectable_value(value, option, option.to_string());
                }
            });
    });
}

fn search_priority_combo(ui: &mut egui::Ui, priority: &mut usize) {
    const PLATFORMS: [&str; 3] = ["Hugging Face", "魔塔", "Civitai"];
    egui::ComboBox::from_id_salt("settings_search_priority")
        .width(180.0)
        .selected_text(PLATFORMS[(*priority).min(2)])
        .show_ui(ui, |ui| {
            for (index, label) in PLATFORMS.iter().enumerate() {
                ui.selectable_value(priority, index, *label);
            }
        });
}

fn settings_search_priority(ui: &mut egui::Ui, priority: &mut usize) {
    let label = egui::RichText::new("优先显示").strong();
    if ui.available_width() < 540.0 {
        ui.label(label);
        search_priority_combo(ui, priority);
    } else {
        ui.horizontal(|ui| {
            ui.allocate_ui_with_layout(
                egui::vec2(142.0, 38.0),
                egui::Layout::left_to_right(egui::Align::Center),
                |ui| {
                    ui.set_min_width(142.0);
                    ui.label(label);
                },
            );
            search_priority_combo(ui, priority);
        });
    }
}

fn display_path(path: &str) -> String {
    let trimmed = path.trim();
    if trimmed.is_empty() {
        return "未设置".to_owned();
    }
    let count = trimmed.chars().count();
    if count <= 38 {
        trimmed.to_owned()
    } else {
        let tail: String = trimmed.chars().skip(count - 37).collect();
        format!("…{tail}")
    }
}

fn hairline(ui: &mut egui::Ui) {
    let dark = ui.visuals().dark_mode;
    let (line, _) =
        ui.allocate_exact_size(egui::vec2(ui.available_width(), 1.0), egui::Sense::hover());
    ui.painter().rect_filled(line, 0.0, theme::border(dark));
}

fn page_heading(ui: &mut egui::Ui, page: Page, settings: &settings::Settings) {
    page_heading_with(ui, page, settings, None);
}

/// 页头；`actions` 在右侧布局中按“从右到左”的顺序添加控件。
fn page_heading_with(
    ui: &mut egui::Ui,
    page: Page,
    settings: &settings::Settings,
    actions: Option<&mut dyn FnMut(&mut egui::Ui)>,
) {
    let dark = ui.visuals().dark_mode;
    ui.add_space(2.0);
    ui.horizontal(|ui| {
        ui.vertical(|ui| {
            ui.spacing_mut().item_spacing.y = 2.0;
            ui.label(
                egui::RichText::new(page.title())
                    .size(20.0)
                    .strong()
                    .color(theme::text(dark)),
            );
            ui.label(
                egui::RichText::new(page.description())
                    .size(12.5)
                    .color(theme::text3(dark)),
            );
        });
        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
            if let Some(actions) = actions {
                actions(ui);
                return;
            }
            let hint = match page {
                Page::Models => format!("保存到 {}", display_path(&settings.directory)),
                Page::Plugins => format!("节点目录 {}", display_path(&settings.comfy_root)),
                Page::Settings => "配置保存在本机".to_owned(),
                Page::Downloads => String::new(),
            };
            egui::Frame::new()
                .fill(theme::surface(dark))
                .stroke(egui::Stroke::new(1.0_f32, theme::border(dark)))
                .corner_radius(8.0)
                .inner_margin(egui::Margin::symmetric(10, 6))
                .show(ui, |ui| {
                    ui.add(
                        egui::Label::new(
                            egui::RichText::new(hint)
                                .size(11.5)
                                .color(theme::text2(dark)),
                        )
                        .truncate(),
                    );
                });
        });
    });
    ui.add_space(12.0);
    hairline(ui);
    ui.add_space(14.0);
}

/// 下划线式标签页按钮（模式切换、插件页签共用）。
fn underline_tab(ui: &mut egui::Ui, label: &str, selected: bool) -> egui::Response {
    let dark = ui.visuals().dark_mode;
    let color = if selected {
        theme::accent_for(dark)
    } else {
        theme::text2(dark)
    };
    let response = ui.add(
        egui::Button::new(egui::RichText::new(label).size(13.0).strong().color(color))
            .frame(false)
            .min_size(egui::vec2(0.0, 32.0)),
    );
    if response.hovered() {
        ui.ctx().set_cursor_icon(egui::CursorIcon::PointingHand);
    }
    if selected {
        let width = (response.rect.width() - 12.0).max(8.0);
        let rect = egui::Rect::from_min_size(
            egui::pos2(
                response.rect.center().x - width / 2.0,
                response.rect.bottom() - 1.5,
            ),
            egui::vec2(width, 2.0),
        );
        ui.painter().rect_filled(rect, 1.0, theme::accent_for(dark));
    }
    response
}

/// 平台开关胶囊，替代普通复选框，保持模拟稿的筛选条外观。
pub(crate) fn platform_chip(ui: &mut egui::Ui, label: &str, selected: &mut bool) {
    let dark = ui.visuals().dark_mode;
    let fill = if *selected {
        theme::accent_soft(dark)
    } else {
        theme::surface(dark)
    };
    let stroke = if *selected {
        theme::accent_border(dark)
    } else {
        theme::border(dark)
    };
    let text_color = if *selected {
        theme::text(dark)
    } else {
        theme::text2(dark)
    };
    let response = egui::Frame::new()
        .fill(fill)
        .stroke(egui::Stroke::new(1.0_f32, stroke))
        .corner_radius(8.0)
        .inner_margin(egui::Margin::symmetric(10, 5))
        .show(ui, |ui| {
            ui.label(egui::RichText::new(label).size(12.0).color(text_color));
        })
        .response
        .interact(egui::Sense::click());
    if response.hovered() {
        ui.ctx().set_cursor_icon(egui::CursorIcon::PointingHand);
    }
    if response.clicked() {
        *selected = !*selected;
    }
}

fn status_sep(ui: &mut egui::Ui, dark: bool) {
    let (rect, _) = ui.allocate_exact_size(egui::vec2(1.0, 12.0), egui::Sense::hover());
    ui.painter()
        .rect_filled(rect, 0.0, theme::border_strong(dark));
}

fn status_link(ui: &mut egui::Ui, label: &str, dark: bool) -> bool {
    let response = ui.add(
        egui::Button::new(
            egui::RichText::new(label)
                .size(11.5)
                .color(theme::text2(dark)),
        )
        .frame(false)
        .min_size(egui::vec2(0.0, 20.0)),
    );
    if response.hovered() {
        ui.ctx().set_cursor_icon(egui::CursorIcon::PointingHand);
    }
    response.clicked()
}

fn format_modified_time(time: std::time::SystemTime) -> String {
    let Ok(duration) = time.duration_since(std::time::UNIX_EPOCH) else {
        return "—".into();
    };
    let days = (duration.as_secs() / 86_400) as i64;
    let seconds = duration.as_secs() % 86_400;
    let z = days + 719_468;
    let era = if z >= 0 { z } else { z - 146_096 } / 146_097;
    let day_of_era = z - era * 146_097;
    let year_of_era =
        (day_of_era - day_of_era / 1_460 + day_of_era / 36_524 - day_of_era / 146_096) / 365;
    let mut year = year_of_era + era * 400;
    let day_of_year = day_of_era - (365 * year_of_era + year_of_era / 4 - year_of_era / 100);
    let month_prime = (5 * day_of_year + 2) / 153;
    let day = day_of_year - (153 * month_prime + 2) / 5 + 1;
    let month = month_prime + if month_prime < 10 { 3 } else { -9 };
    year += i64::from(month <= 2);
    format!(
        "{year:04}-{month:02}-{day:02} {:02}:{:02}:{:02}",
        seconds / 3_600,
        seconds / 60 % 60,
        seconds % 60
    )
}

fn plugin_empty_state(ui: &mut egui::Ui) {
    let dark = ui.visuals().dark_mode;
    egui::Frame::new()
        .fill(theme::surface(dark))
        .stroke(egui::Stroke::new(1.0_f32, theme::border(dark)))
        .corner_radius(12.0)
        .inner_margin(egui::Margin::symmetric(16, 0))
        .show(ui, |ui| {
            ui.set_width(ui.available_width());
            ui.add_space(28.0);
            ui.vertical_centered(|ui| {
                let (rect, _) =
                    ui.allocate_exact_size(egui::vec2(22.0, 22.0), egui::Sense::hover());
                navigation_icon(ui.painter(), rect, Page::Plugins, theme::accent_for(dark));
                ui.add_space(8.0);
                ui.label(
                    egui::RichText::new("未发现已安装节点")
                        .size(15.0)
                        .strong()
                        .color(theme::text(dark)),
                );
                ui.add_space(2.0);
                ui.label(
                    egui::RichText::new("搜索仓库以安装自定义节点")
                        .size(12.0)
                        .color(theme::text3(dark)),
                );
            });
            ui.add_space(28.0);
        });
}

/// 仓库行的操作结果：安装插件或在浏览器打开仓库链接。
#[derive(Clone, Debug, Default, PartialEq, Eq)]
struct PluginSearchAction {
    install: Option<String>,
    open_link: Option<String>,
}

/// 只允许在浏览器中打开 HTTP(S) 链接。
fn open_external_url(ctx: &egui::Context, url: &str) {
    if url.starts_with("https://") || url.starts_with("http://") {
        ctx.open_url(egui::OpenUrl::new_tab(url.to_owned()));
    }
}

fn plugin_repository_row(
    ui: &mut egui::Ui,
    repo: &plugins::Repository,
    install_enabled: bool,
    alternate: bool,
) -> PluginSearchAction {
    let mut action = PluginSearchAction::default();
    let dark = ui.visuals().dark_mode;
    let fill = if alternate {
        theme::surface2(dark)
    } else {
        theme::surface(dark)
    };
    let border = theme::border(dark);
    let host = if repo.url.contains("gitlab.com") {
        "GitLab"
    } else {
        "GitHub"
    };

    egui::Frame::new()
        .fill(fill)
        .stroke(egui::Stroke::new(1.0_f32, border))
        .corner_radius(10.0)
        .inner_margin(egui::Margin::symmetric(14, 9))
        .show(ui, |ui| {
            let content_width = (ui.available_width() - 230.0).max(0.0);
            ui.horizontal(|ui| {
                ui.allocate_ui_with_layout(
                    egui::vec2(content_width, 62.0),
                    egui::Layout::top_down(egui::Align::Min),
                    |ui| {
                        ui.set_min_width(content_width);
                        ui.spacing_mut().item_spacing.y = 2.0;
                        ui.horizontal(|ui| {
                            egui::Frame::new()
                                .fill(theme::accent_for(dark))
                                .corner_radius(5.0)
                                .inner_margin(egui::Margin::symmetric(7, 2))
                                .show(ui, |ui| {
                                    ui.label(
                                        egui::RichText::new(host)
                                            .size(10.5)
                                            .strong()
                                            .color(egui::Color32::WHITE),
                                    );
                                });
                            ui.add(
                                egui::Label::new(
                                    egui::RichText::new(&repo.name)
                                        .strong()
                                        .size(14.5)
                                        .color(theme::text(dark)),
                                )
                                .truncate(),
                            );
                        });
                        if !repo.description.trim().is_empty() {
                            ui.add(
                                egui::Label::new(
                                    egui::RichText::new(repo.description.trim())
                                        .size(12.5)
                                        .color(theme::text2(dark)),
                                )
                                .truncate(),
                            );
                        }
                        ui.add(
                            egui::Label::new(
                                egui::RichText::new(&repo.url)
                                    .size(11.5)
                                    .color(theme::text3(dark)),
                            )
                            .truncate(),
                        );
                    },
                );
                ui.allocate_ui_with_layout(
                    egui::vec2(206.0, 62.0),
                    egui::Layout::left_to_right(egui::Align::Center),
                    |ui| {
                        if ui
                            .add_enabled(
                                install_enabled,
                                egui::Button::new(
                                    egui::RichText::new("安装插件").color(egui::Color32::WHITE),
                                )
                                .fill(theme::accent_for(dark))
                                .min_size(egui::vec2(96.0, 34.0)),
                            )
                            .clicked()
                        {
                            action.install = Some(repo.url.clone());
                        }
                        if ui
                            .add(egui::Button::new("打开链接").min_size(egui::vec2(86.0, 34.0)))
                            .on_hover_text("在浏览器中打开仓库页面")
                            .clicked()
                        {
                            action.open_link = Some(repo.url.clone());
                        }
                    },
                );
            });
        });
    action
}

fn plugin_search_border() -> egui::Stroke {
    egui::Stroke::new(1.75_f32, crate::theme::accent())
}

fn plugin_search_field(ui: &mut egui::Ui, query: &mut String) -> (egui::Response, egui::Rect) {
    let width = (ui.available_width() - 114.0).max(220.0);
    let dark = ui.visuals().dark_mode;
    let field = egui::Frame::new()
        .fill(theme::input_bg(dark))
        .stroke(plugin_search_border())
        .corner_radius(8.0)
        .inner_margin(egui::Margin::symmetric(12, 0))
        .show(ui, |ui| {
            ui.add_sized(
                [width - 22.0, 42.0],
                egui::TextEdit::singleline(query)
                    .hint_text("关键词或 GitHub / GitLab 仓库地址")
                    .vertical_align(egui::Align::Center)
                    .text_color(theme::text(dark))
                    .frame(false)
                    .margin(egui::Vec2::ZERO),
            )
        });
    (field.inner, field.response.rect)
}

fn plugin_search_results_heading(ui: &mut egui::Ui, count: usize) -> egui::Rect {
    let dark = ui.visuals().dark_mode;
    egui::Frame::new()
        .inner_margin(egui::Margin::symmetric(2, 4))
        .show(ui, |ui| {
            ui.horizontal(|ui| {
                ui.label(
                    egui::RichText::new("搜索结果")
                        .strong()
                        .size(14.0)
                        .color(theme::text(dark)),
                );
                egui::Frame::new()
                    .fill(theme::surface3(dark))
                    .corner_radius(8.0)
                    .inner_margin(egui::Margin::symmetric(8, 3))
                    .show(ui, |ui| {
                        ui.label(
                            egui::RichText::new(format!("{count} 个仓库"))
                                .size(11.5)
                                .color(theme::text2(dark)),
                        );
                    });
            });
        })
        .response
        .rect
}

fn is_plugin_search_summary(message: &str) -> bool {
    message.starts_with("找到 ") && message.ends_with(" 个仓库")
}

fn is_plugin_search_status(message: &str) -> bool {
    message == "正在搜索插件…" || is_plugin_search_summary(message)
}

/// 搜索结果列表：填满剩余高度，避免结果下方留出一大片空白背景。
fn plugin_search_results_list(
    ui: &mut egui::Ui,
    results: &[plugins::Repository],
    enabled: bool,
) -> PluginSearchAction {
    let mut action = PluginSearchAction::default();
    plugin_search_results_heading(ui, results.len());
    egui::ScrollArea::vertical()
        .id_salt("plugin_search_results")
        .auto_shrink([false, false])
        .show(ui, |ui| {
            for (index, repo) in results.iter().enumerate() {
                let row = plugin_repository_row(ui, repo, enabled, index % 2 == 1);
                if row.install.is_some() {
                    action.install = row.install;
                }
                if row.open_link.is_some() {
                    action.open_link = row.open_link;
                }
                ui.add_space(6.0);
            }
        });
    action
}

/// 底部日志区显示的状态文字：搜索进行中与搜索摘要不显示，插件操作的成功和失败原因都保留。
fn plugin_status_message(manager: &plugins::Manager) -> Option<&str> {
    let message = manager.message.as_deref()?;
    (!is_plugin_search_status(message)).then_some(message)
}

/// 搜索过程中不显示底部任务日志；安装、更新、卸载等操作或已有日志/结果时才显示。
fn plugin_activity_visible(manager: &plugins::Manager) -> bool {
    !manager.output.is_empty()
        || manager.outcome.is_some()
        || plugin_status_message(manager).is_some()
        || (manager.busy && !manager.searching)
}

/// 插件页底部的任务日志面板：进度条、成功/失败提示和 Git / Python 日志。
fn plugin_activity_panel(ui: &mut egui::Ui, manager: &mut plugins::Manager) {
    let dark = ui.visuals().dark_mode;
    ui.horizontal(|ui| {
        ui.label(
            egui::RichText::new("插件任务日志")
                .strong()
                .size(13.5)
                .color(theme::text(dark)),
        );
        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
            if manager.busy && manager.can_cancel() && ui.button("取消操作").clicked() {
                manager.cancel_git();
            }
        });
    });
    if manager.busy {
        let status = plugin_status_message(manager)
            .unwrap_or("正在处理…")
            .to_owned();
        ui.horizontal(|ui| {
            ui.spinner();
            ui.vertical(|ui| {
                ui.label(egui::RichText::new(status).strong());
                if let Some(progress) = &manager.progress {
                    ui.label(egui::RichText::new(progress).weak());
                    if let Some(percent) = plugins::progress_percent(progress) {
                        ui.add(
                            egui::ProgressBar::new(percent as f32 / 100.0)
                                .fill(theme::accent_for(dark))
                                .show_percentage(),
                        );
                    }
                }
            });
        });
    } else if let Some(outcome) = &manager.outcome {
        let (text, color) = match outcome.kind {
            plugins::OutcomeKind::Success => (
                format!("成功：{}", outcome.message),
                crate::theme::success(dark),
            ),
            plugins::OutcomeKind::Failed => (
                format!("失败：{}", outcome.message),
                crate::theme::danger(dark),
            ),
            plugins::OutcomeKind::Cancelled => ("已取消".to_owned(), crate::theme::warning(dark)),
        };
        ui.label(egui::RichText::new(text).strong().color(color));
    } else if let Some(status) = plugin_status_message(manager) {
        ui.label(
            egui::RichText::new(format!("失败：{status}"))
                .strong()
                .color(crate::theme::danger(dark)),
        );
    }
    if !manager.output.is_empty() {
        ui.add_space(4.0);
        egui::CollapsingHeader::new("安装输出")
            .default_open(true)
            .id_salt("plugin_output_header")
            .show(ui, |ui| {
                egui::ScrollArea::vertical()
                    .id_salt("plugin_output")
                    .max_height(160.0)
                    .stick_to_bottom(true)
                    .show(ui, |ui| {
                        for line in &manager.output {
                            ui.add(
                                egui::Label::new(
                                    egui::RichText::new(line)
                                        .monospace()
                                        .size(12.0)
                                        .color(theme::plugin_log_text(dark)),
                                )
                                .wrap(),
                            );
                        }
                    });
            });
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum PluginActionKind {
    Update,
    Dependencies,
    Uninstall,
}

impl PluginActionKind {
    fn label(self) -> &'static str {
        match self {
            Self::Update => "更新",
            Self::Dependencies => "依赖安装",
            Self::Uninstall => "卸载",
        }
    }
}

#[derive(Clone, Debug, PartialEq, Eq)]
struct PendingPluginAction {
    kind: PluginActionKind,
    plugin: String,
}

#[derive(Clone, Debug, PartialEq, Eq)]
struct PluginNotice {
    title: String,
    plugin: String,
    message: String,
    kind: plugins::OutcomeKind,
}

impl PluginNotice {
    fn new(action: PendingPluginAction, outcome: plugins::OperationOutcome) -> Self {
        let (suffix, detail) = match outcome.kind {
            plugins::OutcomeKind::Success => {
                let detail = match action.kind {
                    PluginActionKind::Update => "插件已更新到最新版本。".to_owned(),
                    PluginActionKind::Uninstall => "插件目录及其文件已删除。".to_owned(),
                    PluginActionKind::Dependencies => outcome.message.clone(),
                };
                ("成功", detail)
            }
            plugins::OutcomeKind::Failed => ("失败", outcome.message.clone()),
            plugins::OutcomeKind::Cancelled => ("已取消", "操作已取消。".to_owned()),
        };
        Self {
            title: format!("{}{suffix}", action.kind.label()),
            plugin: action.plugin,
            message: detail,
            kind: outcome.kind,
        }
    }
}

/// 已安装插件操作结束后：如果操作没有真正启动（同步校验失败），也生成失败弹窗。
fn settle_plugin_action(
    pending: &mut Option<PendingPluginAction>,
    manager: &plugins::Manager,
    notice: &mut Option<PluginNotice>,
) {
    if manager.busy {
        return;
    }
    let Some(action) = pending.take() else {
        return;
    };
    let outcome = manager
        .outcome
        .clone()
        .unwrap_or_else(|| plugins::OperationOutcome {
            kind: plugins::OutcomeKind::Failed,
            message: manager
                .message
                .clone()
                .unwrap_or_else(|| "操作未能开始".into()),
        });
    *notice = Some(PluginNotice::new(action, outcome));
}

/// 显示更新、依赖安装、卸载的结果弹窗；返回 true 表示用户关闭了弹窗。
fn plugin_notice_modal(ctx: &egui::Context, notice: &PluginNotice) -> bool {
    let dark = ctx.style().visuals.dark_mode;
    let mut dismissed = false;
    let modal = egui::Modal::new(egui::Id::new("plugin_notice_modal"))
        .frame(
            egui::Frame::popup(&ctx.style())
                .inner_margin(egui::Margin::same(20))
                .corner_radius(12.0)
                .stroke(egui::Stroke::new(
                    1.0_f32,
                    ctx.style().visuals.widgets.noninteractive.bg_stroke.color,
                )),
        )
        .show(ctx, |ui| {
            ui.set_min_width(380.0);
            ui.horizontal(|ui| {
                let (icon, _) =
                    ui.allocate_exact_size(egui::vec2(40.0, 40.0), egui::Sense::hover());
                let center = icon.center();
                match notice.kind {
                    plugins::OutcomeKind::Success => {
                        ui.painter()
                            .circle_filled(center, 18.0, crate::theme::success(dark));
                        let stroke = egui::Stroke::new(2.5_f32, egui::Color32::WHITE);
                        ui.painter().line_segment(
                            [
                                center + egui::vec2(-8.0, 0.0),
                                center + egui::vec2(-2.5, 5.5),
                            ],
                            stroke,
                        );
                        ui.painter().line_segment(
                            [
                                center + egui::vec2(-2.5, 5.5),
                                center + egui::vec2(8.0, -5.5),
                            ],
                            stroke,
                        );
                    }
                    plugins::OutcomeKind::Failed => {
                        ui.painter().circle_filled(
                            center,
                            18.0,
                            egui::Color32::from_rgb(190, 66, 55),
                        );
                        ui.painter().text(
                            center,
                            egui::Align2::CENTER_CENTER,
                            "!",
                            egui::FontId::proportional(22.0),
                            egui::Color32::WHITE,
                        );
                    }
                    plugins::OutcomeKind::Cancelled => {
                        ui.painter()
                            .circle_filled(center, 18.0, crate::theme::warning(dark));
                        ui.painter().text(
                            center,
                            egui::Align2::CENTER_CENTER,
                            "!",
                            egui::FontId::proportional(22.0),
                            egui::Color32::WHITE,
                        );
                    }
                }
                ui.add_space(8.0);
                ui.vertical(|ui| {
                    ui.heading(&notice.title);
                    ui.add_space(3.0);
                    ui.label(egui::RichText::new(&notice.plugin).strong());
                    ui.add_space(4.0);
                    ui.label(&notice.message);
                });
            });
            ui.add_space(18.0);
            ui.separator();
            ui.add_space(10.0);
            ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                if ui.button("确定").clicked() {
                    dismissed = true;
                }
            });
        });
    dismissed || modal.should_close()
}

// Visual polish adapted from unslop by Damir Sokolovsky, CC BY 4.0.
fn navigation_icon(painter: &egui::Painter, rect: egui::Rect, page: Page, color: egui::Color32) {
    let p = |x: f32, y: f32| rect.min + egui::vec2(x, y);
    let stroke = egui::Stroke::new(1.5_f32, color);
    match page {
        Page::Models => {
            painter.circle_stroke(p(8.0, 8.0), 5.0, stroke);
            painter.line_segment([p(12.0, 12.0), p(17.0, 17.0)], stroke);
        }
        Page::Downloads => {
            painter.line_segment([p(10.0, 3.0), p(10.0, 13.0)], stroke);
            painter.add(egui::Shape::line(
                vec![p(5.0, 9.0), p(10.0, 14.0), p(15.0, 9.0)],
                stroke,
            ));
            painter.add(egui::Shape::line(
                vec![p(3.0, 14.0), p(3.0, 17.0), p(17.0, 17.0), p(17.0, 14.0)],
                stroke,
            ));
        }
        Page::Plugins => {
            for (x, y) in [(3.0, 3.0), (11.0, 3.0), (3.0, 11.0), (11.0, 11.0)] {
                painter.rect_stroke(
                    egui::Rect::from_min_size(p(x, y), egui::vec2(6.0, 6.0)),
                    1.0,
                    stroke,
                    egui::StrokeKind::Inside,
                );
            }
        }
        Page::Settings => {
            painter.circle_stroke(p(10.0, 10.0), 6.0, stroke);
            painter.circle_stroke(p(10.0, 10.0), 2.0, stroke);
            for (a, b) in [
                (p(10.0, 1.0), p(10.0, 4.0)),
                (p(10.0, 16.0), p(10.0, 19.0)),
                (p(1.0, 10.0), p(4.0, 10.0)),
                (p(16.0, 10.0), p(19.0, 10.0)),
            ] {
                painter.line_segment([a, b], stroke);
            }
        }
    }
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub enum Page {
    #[default]
    Models,
    Downloads,
    Plugins,
    Settings,
}

impl Page {
    pub const ALL: [Self; 4] = [Self::Models, Self::Downloads, Self::Plugins, Self::Settings];

    pub fn title(self) -> &'static str {
        match self {
            Self::Models => "模型解析",
            Self::Downloads => "下载任务",
            Self::Plugins => "ComfyUI 插件",
            Self::Settings => "设置",
        }
    }

    pub fn description(self) -> &'static str {
        match self {
            Self::Models => "解析模型链接，或按关键词搜索多平台仓库",
            Self::Downloads => "查看、筛选、排序、暂停或继续下载任务",
            Self::Plugins => "搜索、安装、更新和卸载 ComfyUI 自定义节点",
            Self::Settings => "保存目录、搜索平台、ComfyUI 环境、并发、访问凭据与界面外观",
        }
    }
}

pub fn application_icon() -> Result<egui::IconData, image::ImageError> {
    let image = image::load_from_memory(ICON_PNG)?.into_rgba8();
    let (width, height) = image.dimensions();
    Ok(egui::IconData {
        rgba: image.into_raw(),
        width,
        height,
    })
}

fn sync_theme(ctx: &egui::Context, dark: bool, initialized: &mut bool) {
    if !*initialized || ctx.style().visuals.dark_mode != dark {
        ctx.set_style(theme::style(ctx, dark));
        *initialized = true;
    }
}

pub struct App {
    page: Page,
    search: search_ui::SearchUi,
    downloads: download::Downloads,
    initialized: bool,
    settings: settings::Settings,
    session_credentials: search::Credentials,
    credential_status: [credentials::CredentialStatus; 3],
    credential_validation: Option<std::sync::mpsc::Receiver<[credentials::CredentialStatus; 3]>>,
    show_credential: [bool; 3],
    credential_message: Option<String>,
    settings_message: Option<String>,
    log_view: Option<Result<String, String>>,
    plugin_list: Option<Result<Vec<plugins::Plugin>, String>>,
    plugin_manager: plugins::Manager,
    plugin_tab: PluginTab,
    installed_sort: InstalledSort,
    installed_widths: [f32; 3],
    pending_uninstall: Option<std::path::PathBuf>,
    plugin_pending_action: Option<PendingPluginAction>,
    plugin_notice: Option<PluginNotice>,
    path_picker: Option<PathPicker>,
    status_log_open: bool,
}

type PathPicker = (
    settings::PathField,
    std::sync::mpsc::Receiver<Result<Option<String>, String>>,
);

#[derive(Clone, Copy, Default, PartialEq, Eq)]
enum PluginTab {
    #[default]
    Search,
    Installed,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum PluginSortColumn {
    Name,
    Modified,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
struct InstalledSort {
    column: PluginSortColumn,
    descending: bool,
}

impl InstalledSort {
    fn click(&mut self, column: PluginSortColumn) {
        if self.column == column {
            self.descending = !self.descending;
        } else {
            self.column = column;
            self.descending = true;
        }
    }

    fn label(self, column: PluginSortColumn, title: &str) -> String {
        if self.column != column {
            return title.to_owned();
        }
        format!("{title} {}", if self.descending { "▼" } else { "▲" })
    }
}

fn sort_installed_plugins(plugins: &mut [&plugins::Plugin], sort: InstalledSort) {
    plugins.sort_by(|left, right| {
        let ordering = match sort.column {
            PluginSortColumn::Name => left.name.to_lowercase().cmp(&right.name.to_lowercase()),
            PluginSortColumn::Modified => left.modified.cmp(&right.modified),
        };
        if sort.descending {
            ordering.reverse()
        } else {
            ordering
        }
    });
}

const INSTALLED_CELL_MARGIN_X: f32 = 14.0;
const INSTALLED_CELL_MARGIN_Y: f32 = 6.0;
const INSTALLED_CELL_STROKE: f32 = 0.5;
const INSTALLED_HEADER_HEIGHT: f32 = 40.0;
const INSTALLED_CELL_HEIGHT: f32 = 36.0;

fn installed_cell_chrome() -> f32 {
    2.0 * (INSTALLED_CELL_MARGIN_X + INSTALLED_CELL_STROKE)
}

fn installed_cell_content_width(column_width: f32) -> f32 {
    (column_width - installed_cell_chrome()).max(40.0)
}

fn installed_widths_setting(widths: [f32; 3]) -> [u16; 3] {
    widths.map(|width| width.round().clamp(64.0, 1000.0) as u16)
}

enum InstalledTableAction {
    None,
    Update(plugins::Plugin),
    InstallDependencies(plugins::Plugin),
    RequestUninstall(std::path::PathBuf),
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum UninstallDialogChoice {
    None,
    Confirm,
    Cancel,
}

/// 卸载插件的确认弹窗。返回用户在本帧做出的选择。
fn uninstall_confirm_modal(ctx: &egui::Context, name: &str, busy: bool) -> UninstallDialogChoice {
    let mut choice = UninstallDialogChoice::None;
    egui::Modal::new(egui::Id::new("uninstall_plugin_modal"))
        .frame(
            egui::Frame::popup(&ctx.style())
                .inner_margin(egui::Margin::same(20))
                .corner_radius(12.0)
                .stroke(egui::Stroke::new(
                    1.0_f32,
                    ctx.style().visuals.widgets.noninteractive.bg_stroke.color,
                )),
        )
        .show(ctx, |ui| {
            ui.set_min_width(380.0);
            ui.horizontal(|ui| {
                let (icon, _) =
                    ui.allocate_exact_size(egui::vec2(40.0, 40.0), egui::Sense::hover());
                ui.painter().circle_filled(
                    icon.center(),
                    18.0,
                    egui::Color32::from_rgb(190, 66, 55),
                );
                ui.painter().text(
                    icon.center(),
                    egui::Align2::CENTER_CENTER,
                    "!",
                    egui::FontId::proportional(22.0),
                    egui::Color32::WHITE,
                );
                ui.add_space(8.0);
                ui.vertical(|ui| {
                    ui.heading("卸载插件？");
                    ui.add_space(3.0);
                    ui.label(egui::RichText::new(name).strong());
                    ui.add_space(4.0);
                    ui.label(egui::RichText::new("将永久删除此插件目录及其中的文件。").weak());
                });
            });
            ui.add_space(18.0);
            ui.separator();
            ui.add_space(10.0);
            ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                if ui
                    .add_enabled(
                        !busy,
                        egui::Button::new(
                            egui::RichText::new("确认卸载").color(egui::Color32::WHITE),
                        )
                        .fill(egui::Color32::from_rgb(183, 57, 49)),
                    )
                    .clicked()
                {
                    choice = UninstallDialogChoice::Confirm;
                }
                if ui.button("取消").clicked() {
                    choice = UninstallDialogChoice::Cancel;
                }
            });
        });
    choice
}

/// Renders the installed plugin table. Cell widths are derived from the column
/// widths minus each cell's margins and stroke, so the header and body line up
/// and the row background stays uniform (no zebra stripes).
fn installed_plugins_table(
    ui: &mut egui::Ui,
    list: &[plugins::Plugin],
    sort: &mut InstalledSort,
    column_widths: &mut [f32; 3],
    busy: bool,
) -> InstalledTableAction {
    let mut ordered_plugins: Vec<_> = list.iter().collect();
    sort_installed_plugins(&mut ordered_plugins, *sort);
    let border = ui.visuals().widgets.noninteractive.bg_stroke.color;
    let mut action = InstalledTableAction::None;

    egui::ScrollArea::both()
        .id_salt("installed_plugins_table_scroll")
        .auto_shrink([false, false])
        .show(ui, |ui| {
            ui.set_min_width(column_widths.iter().sum::<f32>());
            egui::Grid::new("installed_plugins_table")
                .spacing(egui::vec2(0.0, 0.0))
                .show(ui, |ui| {
                    for (index, (column, title)) in [
                        (Some(PluginSortColumn::Name), "名称"),
                        (Some(PluginSortColumn::Modified), "修改时间"),
                        (None, "操作"),
                    ]
                    .into_iter()
                    .enumerate()
                    {
                        let response = if let Some(column) = column {
                            let label = sort.label(column, title);
                            crate::resizable_table_header(
                                ui,
                                &label,
                                &mut column_widths[index],
                                ("installed", index),
                                INSTALLED_HEADER_HEIGHT,
                            )
                        } else {
                            crate::resizable_table_header(
                                ui,
                                title,
                                &mut column_widths[index],
                                ("installed", index),
                                INSTALLED_HEADER_HEIGHT,
                            )
                        };
                        if let Some(column) = column {
                            if response.clicked() {
                                sort.click(column);
                            }
                        }
                    }
                    ui.end_row();

                    for plugin in ordered_plugins {
                        let name_width = installed_cell_content_width(column_widths[0]);
                        egui::Frame::new()
                            .stroke(egui::Stroke::new(INSTALLED_CELL_STROKE, border))
                            .inner_margin(egui::Margin::symmetric(
                                INSTALLED_CELL_MARGIN_X as i8,
                                INSTALLED_CELL_MARGIN_Y as i8,
                            ))
                            .show(ui, |ui| {
                                ui.set_width(name_width);
                                ui.set_min_height(INSTALLED_CELL_HEIGHT);
                                ui.with_layout(
                                    egui::Layout::left_to_right(egui::Align::Center),
                                    |ui| {
                                        ui.add(
                                            egui::Label::new(
                                                egui::RichText::new(&plugin.name).strong(),
                                            )
                                            .truncate(),
                                        );
                                    },
                                );
                            });
                        let modified_width = installed_cell_content_width(column_widths[1]);
                        egui::Frame::new()
                            .stroke(egui::Stroke::new(INSTALLED_CELL_STROKE, border))
                            .inner_margin(egui::Margin::symmetric(
                                INSTALLED_CELL_MARGIN_X as i8,
                                INSTALLED_CELL_MARGIN_Y as i8,
                            ))
                            .show(ui, |ui| {
                                ui.set_width(modified_width);
                                ui.set_min_height(INSTALLED_CELL_HEIGHT);
                                let (cell_rect, _) = ui.allocate_exact_size(
                                    egui::vec2(modified_width, INSTALLED_CELL_HEIGHT),
                                    egui::Sense::hover(),
                                );
                                ui.painter().text(
                                    cell_rect.center(),
                                    egui::Align2::CENTER_CENTER,
                                    plugin
                                        .modified
                                        .map(format_modified_time)
                                        .unwrap_or_else(|| "—".into()),
                                    egui::TextStyle::Body.resolve(ui.style()),
                                    ui.visuals().text_color(),
                                );
                            });
                        let action_width = installed_cell_content_width(column_widths[2]);
                        egui::Frame::new()
                            .stroke(egui::Stroke::new(INSTALLED_CELL_STROKE, border))
                            .inner_margin(egui::Margin::symmetric(
                                INSTALLED_CELL_MARGIN_X as i8,
                                INSTALLED_CELL_MARGIN_Y as i8,
                            ))
                            .show(ui, |ui| {
                                ui.set_width(action_width);
                                ui.set_min_height(INSTALLED_CELL_HEIGHT);
                                ui.spacing_mut().interact_size.y = 30.0;
                                ui.spacing_mut().button_padding.y = 4.0;
                                ui.horizontal_centered(|ui| {
                                    if ui.button("打开目录").clicked() {
                                        let _ = std::process::Command::new("explorer.exe")
                                            .arg(&plugin.path)
                                            .spawn();
                                    }
                                    if ui
                                        .add_enabled(!busy && plugin.git, egui::Button::new("更新"))
                                        .clicked()
                                    {
                                        action = InstalledTableAction::Update((*plugin).clone());
                                    }
                                    let has_requirements = plugin.requirements.iter().any(|path| {
                                        path.file_name()
                                            .is_some_and(|name| name == "requirements.txt")
                                    });
                                    if ui
                                        .add_enabled(
                                            !busy && has_requirements,
                                            egui::Button::new("依赖"),
                                        )
                                        .clicked()
                                    {
                                        action = InstalledTableAction::InstallDependencies(
                                            (*plugin).clone(),
                                        );
                                    }
                                    if ui
                                        .add_enabled(
                                            !busy,
                                            egui::Button::new(
                                                egui::RichText::new("卸载")
                                                    .color(egui::Color32::from_rgb(180, 67, 67)),
                                            ),
                                        )
                                        .clicked()
                                    {
                                        action = InstalledTableAction::RequestUninstall(
                                            plugin.path.clone(),
                                        );
                                    }
                                });
                            });
                        ui.end_row();
                    }
                });
        });
    action
}

impl Default for App {
    fn default() -> Self {
        let mut settings = settings::Settings::load();
        settings.task_columns.table_view = true;
        let mut downloads = download::Downloads::default();
        downloads.directory = settings.directory.clone();
        downloads.concurrency = settings.concurrency;
        downloads.chunk_threads = settings.chunk_threads;
        downloads.hf_mirror = settings.hf_mirror;
        downloads.credentials = search::Credentials::default();
        downloads.columns = settings.task_columns.clone();
        downloads.restore_sort();
        let legacy_git_proxy = settings.git_proxy.trim().to_owned();
        let (mut stored_secrets, load_error) = match credentials::load_secrets() {
            Ok(secrets) => (secrets, None),
            Err(error) => (credentials::StoredSecrets::default(), Some(error)),
        };
        let load_failed = load_error.is_some();
        let mut credential_message = load_error;
        if !load_failed
            && credentials::merge_legacy_git_proxy(&mut stored_secrets, &legacy_git_proxy)
        {
            match credentials::save_secrets(&stored_secrets) {
                Ok(()) => {
                    if let Err(error) = settings.save() {
                        credential_message =
                            Some(format!("移除设置中的明文 Git 代理失败：{error}"));
                    }
                }
                Err(error) => {
                    credential_message = Some(format!("加密保存 Git 代理失败：{error}"));
                }
            }
        }
        if !load_failed {
            settings.git_proxy = stored_secrets.git_proxy.clone();
        }
        let session_credentials = stored_secrets.credentials;
        let credential_status = [
            if session_credentials.huggingface.is_empty() {
                credentials::CredentialStatus::NotSet
            } else {
                credentials::CredentialStatus::Checking
            },
            if session_credentials.modelscope.is_empty() {
                credentials::CredentialStatus::NotSet
            } else {
                credentials::CredentialStatus::Checking
            },
            if session_credentials.civitai.is_empty() {
                credentials::CredentialStatus::NotSet
            } else {
                credentials::CredentialStatus::Checking
            },
        ];
        let credential_validation =
            if credential_status.contains(&credentials::CredentialStatus::Checking) {
                Some(credentials::start_validation(session_credentials.clone()))
            } else {
                None
            };
        let installed_widths = settings.installed_widths.map(f32::from);
        Self {
            page: Page::default(),
            search: search_ui::SearchUi::default(),
            downloads,
            initialized: false,
            settings,
            session_credentials,
            credential_status,
            credential_validation,
            show_credential: [false; 3],
            credential_message,
            settings_message: None,
            log_view: None,
            plugin_list: None,
            plugin_manager: plugins::Manager::default(),
            plugin_tab: PluginTab::default(),
            installed_sort: InstalledSort {
                column: PluginSortColumn::Name,
                descending: false,
            },
            installed_widths,
            pending_uninstall: None,
            plugin_pending_action: None,
            plugin_notice: None,
            path_picker: None,
            status_log_open: false,
        }
    }
}

impl eframe::App for App {
    fn on_exit(&mut self, _gl: Option<&eframe::glow::Context>) {
        self.downloads.shutdown();
    }

    fn update(&mut self, ctx: &egui::Context, _frame: &mut eframe::Frame) {
        self.downloads.credentials = self.session_credentials.clone();
        self.plugin_manager.git_proxy = self
            .settings
            .git_proxy_enabled
            .then(|| self.settings.git_proxy.trim().to_owned())
            .filter(|proxy| !proxy.is_empty());
        if let Some(receiver) = &self.credential_validation {
            match receiver.try_recv() {
                Ok(statuses) => {
                    self.credential_status = statuses;
                    self.credential_validation = None;
                }
                Err(std::sync::mpsc::TryRecvError::Disconnected) => {
                    self.credential_status = [credentials::CredentialStatus::Unavailable; 3];
                    self.credential_validation = None;
                }
                Err(std::sync::mpsc::TryRecvError::Empty) => {
                    ctx.request_repaint_after(std::time::Duration::from_millis(200));
                }
            }
        }
        if let Some((field, receiver)) = &self.path_picker {
            match receiver.try_recv() {
                Ok(result) => {
                    match result {
                        Ok(Some(path)) => match field {
                            settings::PathField::Downloads => self.settings.directory = path,
                            settings::PathField::ComfyRoot => self.settings.comfy_root = path,
                            settings::PathField::Python => self.settings.comfy_python = path,
                        },
                        Ok(None) => {}
                        Err(error) => {
                            self.settings_message = Some(format!("选择路径失败：{error}"))
                        }
                    }
                    self.path_picker = None;
                }
                Err(std::sync::mpsc::TryRecvError::Disconnected) => self.path_picker = None,
                Err(std::sync::mpsc::TryRecvError::Empty) => {
                    ctx.request_repaint_after(std::time::Duration::from_millis(200))
                }
            }
        }
        self.downloads.poll(ctx);
        if self.plugin_manager.poll(ctx) {
            self.plugin_list = None;
            settle_plugin_action(
                &mut self.plugin_pending_action,
                &self.plugin_manager,
                &mut self.plugin_notice,
            );
        }
        sync_theme(ctx, self.settings.dark, &mut self.initialized);
        let dark = self.settings.dark;
        if self.plugin_list.is_none() {
            self.plugin_list = Some(plugins::installed(std::path::Path::new(
                &self.settings.comfy_root,
            )));
        }
        let active_downloads = self
            .downloads
            .tasks
            .iter()
            .filter(|t| t.state == download::State::Downloading)
            .count();
        let queued_downloads = self
            .downloads
            .tasks
            .iter()
            .filter(|t| {
                matches!(
                    t.state,
                    download::State::Queued | download::State::Retrying(_)
                )
            })
            .count();
        let installed_count = match &self.plugin_list {
            Some(Ok(list)) => list.len(),
            _ => 0,
        };
        egui::SidePanel::left("navigation")
            .exact_width(212.0)
            .show_separator_line(false)
            .frame(
                egui::Frame::new()
                    .fill(theme::sidebar(dark))
                    .inner_margin(egui::Margin {
                        left: 12,
                        right: 12,
                        top: 14,
                        bottom: 12,
                    }),
            )
            .show(ctx, |ui| {
                ui.horizontal(|ui| {
                    let (logo, _) =
                        ui.allocate_exact_size(egui::vec2(34.0, 34.0), egui::Sense::hover());
                    ui.painter().rect_filled(logo, 9.0, theme::accent_for(dark));
                    ui.painter().text(
                        logo.center(),
                        egui::Align2::CENTER_CENTER,
                        "A",
                        egui::FontId::proportional(18.0),
                        egui::Color32::WHITE,
                    );
                    ui.add_space(4.0);
                    ui.vertical(|ui| {
                        ui.spacing_mut().item_spacing.y = 1.0;
                        ui.label(
                            egui::RichText::new("AICraft")
                                .size(16.0)
                                .strong()
                                .color(theme::text(dark)),
                        );
                        ui.label(
                            egui::RichText::new("本地模型工具箱")
                                .size(11.5)
                                .color(theme::text3(dark)),
                        );
                    });
                });
                ui.add_space(18.0);
                ui.label(
                    egui::RichText::new("工作台")
                        .size(11.0)
                        .color(theme::text3(dark)),
                );
                ui.add_space(6.0);
                for page in Page::ALL {
                    let selected = self.page == page;
                    let (rect, response) = ui.allocate_exact_size(
                        egui::vec2(ui.available_width(), 40.0),
                        egui::Sense::click(),
                    );
                    if selected {
                        ui.painter()
                            .rect_filled(rect, 8.0, theme::accent_soft(dark));
                        let bar = egui::Rect::from_min_size(
                            rect.min + egui::vec2(0.0, 9.0),
                            egui::vec2(3.0, rect.height() - 18.0),
                        );
                        ui.painter().rect_filled(bar, 2.0, theme::accent_for(dark));
                    } else if response.hovered() {
                        ui.painter().rect_filled(rect, 8.0, theme::surface(dark));
                    }
                    let icon_color = if selected {
                        theme::accent_for(dark)
                    } else {
                        theme::text2(dark)
                    };
                    let label_color = if selected {
                        theme::text(dark)
                    } else {
                        theme::text2(dark)
                    };
                    let icon_rect = egui::Rect::from_center_size(
                        egui::pos2(rect.left() + 22.0, rect.center().y),
                        egui::vec2(18.0, 18.0),
                    );
                    navigation_icon(ui.painter(), icon_rect, page, icon_color);
                    ui.painter().text(
                        egui::pos2(rect.left() + 40.0, rect.center().y),
                        egui::Align2::LEFT_CENTER,
                        page.title(),
                        egui::FontId::proportional(13.5),
                        label_color,
                    );
                    let (badge_count, subtle) = match page {
                        Page::Downloads => (active_downloads, false),
                        Page::Plugins => (installed_count, true),
                        _ => (0, false),
                    };
                    if badge_count > 0 {
                        let text = badge_count.to_string();
                        let font = egui::FontId::proportional(11.0);
                        let text_width = ui
                            .painter()
                            .layout_no_wrap(text.clone(), font.clone(), label_color)
                            .size()
                            .x;
                        let size = egui::vec2((text_width + 12.0).max(20.0), 18.0);
                        let badge_rect = egui::Rect::from_center_size(
                            egui::pos2(rect.right() - 10.0 - size.x / 2.0, rect.center().y),
                            size,
                        );
                        let (fill, color) = if subtle {
                            if selected {
                                (theme::accent_border(dark), theme::text(dark))
                            } else {
                                (theme::surface3(dark), theme::text2(dark))
                            }
                        } else if selected {
                            (theme::accent_for(dark), egui::Color32::WHITE)
                        } else {
                            (theme::surface3(dark), theme::text2(dark))
                        };
                        ui.painter().rect_filled(badge_rect, 9.0, fill);
                        ui.painter().text(
                            badge_rect.center(),
                            egui::Align2::CENTER_CENTER,
                            text,
                            font,
                            color,
                        );
                    }
                    if response.hovered() {
                        ui.ctx().set_cursor_icon(egui::CursorIcon::PointingHand);
                    }
                    if response.clicked() {
                        self.page = page;
                    }
                    ui.add_space(4.0);
                }
                ui.with_layout(egui::Layout::bottom_up(egui::Align::Min), |ui| {
                    ui.add_space(2.0);
                    ui.horizontal(|ui| {
                        let (dot, _) =
                            ui.allocate_exact_size(egui::vec2(8.0, 16.0), egui::Sense::hover());
                        ui.painter()
                            .circle_filled(dot.center(), 3.0, theme::success(dark));
                        ui.label(
                            egui::RichText::new("v0.1.0")
                                .size(11.0)
                                .color(theme::text3(dark)),
                        );
                        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                            egui::Frame::new()
                                .fill(theme::surface3(dark))
                                .corner_radius(5.0)
                                .inner_margin(egui::Margin::symmetric(6, 1))
                                .show(ui, |ui| {
                                    ui.label(
                                        egui::RichText::new("Windows")
                                            .size(10.5)
                                            .color(theme::text2(dark)),
                                    );
                                });
                        });
                    });
                    ui.add_space(10.0);
                    egui::Frame::new()
                        .fill(theme::surface(dark))
                        .stroke(egui::Stroke::new(1.0_f32, theme::border(dark)))
                        .corner_radius(10.0)
                        .inner_margin(egui::Margin::symmetric(10, 10))
                        .show(ui, |ui| {
                            ui.set_width(ui.available_width());
                            ui.horizontal(|ui| {
                                let (icon, _) = ui.allocate_exact_size(
                                    egui::vec2(14.0, 14.0),
                                    egui::Sense::hover(),
                                );
                                let c = icon.center();
                                let stroke = egui::Stroke::new(1.3_f32, theme::success(dark));
                                ui.painter().add(egui::Shape::line(
                                    vec![
                                        c + egui::vec2(0.0, -6.0),
                                        c + egui::vec2(5.5, -3.5),
                                        c + egui::vec2(5.0, 2.0),
                                        c + egui::vec2(0.0, 6.0),
                                        c + egui::vec2(-5.0, 2.0),
                                        c + egui::vec2(-5.5, -3.5),
                                        c + egui::vec2(0.0, -6.0),
                                    ],
                                    stroke,
                                ));
                                ui.label(
                                    egui::RichText::new("本地数据")
                                        .size(12.0)
                                        .strong()
                                        .color(theme::text(dark)),
                                );
                            });
                            ui.add_space(2.0);
                            ui.label(
                                egui::RichText::new("凭据经 Windows DPAPI 加密保存，仅存于本机。")
                                    .size(11.0)
                                    .color(theme::text3(dark)),
                            );
                        });
                });
            });
        egui::TopBottomPanel::bottom("status")
            .exact_height(28.0)
            .show_separator_line(false)
            .frame(
                egui::Frame::new()
                    .fill(theme::canvas_deep(dark))
                    .inner_margin(egui::Margin::symmetric(14, 0)),
            )
            .show(ctx, |ui| {
                ui.horizontal_centered(|ui| {
                    let plugin_busy = self.plugin_manager.busy;
                    let busy = plugin_busy || active_downloads > 0;
                    let (dot, _) =
                        ui.allocate_exact_size(egui::vec2(8.0, 14.0), egui::Sense::hover());
                    ui.painter().circle_filled(
                        dot.center(),
                        3.0,
                        if busy {
                            theme::accent_for(dark)
                        } else {
                            theme::success(dark)
                        },
                    );
                    let status_text = if plugin_busy {
                        "插件任务进行中".to_owned()
                    } else if active_downloads > 0 {
                        format!("下载中 {active_downloads}")
                    } else {
                        "就绪".to_owned()
                    };
                    ui.label(
                        egui::RichText::new(status_text)
                            .size(11.5)
                            .color(theme::text2(dark)),
                    );
                    status_sep(ui, dark);
                    ui.label(
                        egui::RichText::new(format!(
                            "下载队列 {active_downloads} 进行中 · {queued_downloads} 等待中"
                        ))
                        .size(11.5)
                        .color(theme::text2(dark)),
                    );
                    if plugin_busy && active_downloads > 0 {
                        status_sep(ui, dark);
                        ui.label(
                            egui::RichText::new("插件任务进行中")
                                .size(11.5)
                                .color(theme::accent_for(dark)),
                        );
                    }
                    ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                        if status_link(ui, "日志", dark) {
                            self.status_log_open = !self.status_log_open;
                            if self.status_log_open {
                                self.log_view = Some(settings::recent_log());
                            }
                        }
                        status_sep(ui, dark);
                        let network = if self.settings.git_proxy_enabled
                            && !self.settings.git_proxy.trim().is_empty()
                        {
                            "网络：Git 代理"
                        } else {
                            "网络：直连"
                        };
                        ui.label(
                            egui::RichText::new(network)
                                .size(11.5)
                                .color(theme::text3(dark)),
                        );
                    });
                });
            });
        egui::CentralPanel::default()
            .frame(egui::Frame::central_panel(&ctx.style()).inner_margin(24))
            .show(ctx, |ui| {
                if self.page == Page::Downloads {
                    page_heading_with(ui, self.page, &self.settings, Some(&mut |ui| {
                        self.downloads.header_actions(ui);
                    }));
                } else {
                    page_heading(ui, self.page, &self.settings);
                }
                if self.page == Page::Models {
                    let old_platforms = (
                        self.settings.search_huggingface,
                        self.settings.search_modelscope,
                        self.settings.search_civitai,
                        self.settings.search_priority,
                    );
                    if let Some(files) =
                        self.search
                            .show(ui, &mut self.settings, &self.session_credentials)
                    {
                        self.downloads.credentials = self.session_credentials.clone();
                        self.downloads.enqueue(files);
                        self.page = Page::Downloads;
                    }
                    let new_platforms = (
                        self.settings.search_huggingface,
                        self.settings.search_modelscope,
                        self.settings.search_civitai,
                        self.settings.search_priority,
                    );
                    if old_platforms != new_platforms {
                        if let Err(error) = self.settings.save() {
                            self.settings_message = Some(format!("保存平台偏好失败：{error}"));
                        }
                    }
                } else if self.page == Page::Downloads {
                    self.downloads.show(ui);
                    let (sort, descending) = self.downloads.sort_preferences();
                    if (sort, descending)
                        != (
                            self.settings.task_columns.sort,
                            self.settings.task_columns.descending,
                        )
                    {
                        self.settings.task_columns.sort = sort;
                        self.settings.task_columns.descending = descending;
                        if let Err(error) = self.settings.save() {
                            self.downloads.message = Some(format!("保存排序设置失败：{error}"));
                        }
                    }
                    let (main_widths, widths) = self.downloads.column_width_preferences();
                    if (main_widths, widths)
                        != (
                            self.settings.task_columns.main_widths,
                            self.settings.task_columns.widths,
                        )
                    {
                        self.settings.task_columns.main_widths = main_widths;
                        self.settings.task_columns.widths = widths;
                        if let Err(error) = self.settings.save() {
                            self.downloads.message = Some(format!("保存表格列宽失败：{error}"));
                        }
                    }
                    let download_widths = self.downloads.columns.download_widths;
                    if download_widths != self.settings.task_columns.download_widths
                        && !ui.ctx().input(|input| input.pointer.any_down())
                    {
                        self.settings.task_columns.download_widths = download_widths;
                        if let Err(error) = self.settings.save() {
                            self.downloads.message = Some(format!("保存表格列宽失败：{error}"));
                        }
                    }
                } else if self.page == Page::Plugins {
                    ui.horizontal(|ui| {
                        ui.spacing_mut().item_spacing.x = 2.0;
                        for (tab, label, count) in [
                            (PluginTab::Search, "搜索插件", None),
                            (PluginTab::Installed, "已安装插件", Some(installed_count)),
                        ] {
                            let selected = self.plugin_tab == tab;
                            let text = match count {
                                Some(n) => format!("{label}  {n}"),
                                None => label.to_owned(),
                            };
                            if underline_tab(ui, &text, selected).clicked() {
                                self.plugin_tab = tab;
                            }
                        }
                    });
                    hairline(ui);
                    ui.add_space(10.0);
                    ui.label(
                        egui::RichText::new(if self.plugin_tab == PluginTab::Search {
                            "按名称查找仓库，或直接输入 GitHub / GitLab 地址。"
                        } else {
                            "管理已发现的自定义节点、依赖和更新。"
                        })
                        .size(12.0)
                        .color(theme::text3(dark)),
                    );
                    ui.add_space(10.0);
                    if plugin_activity_visible(&self.plugin_manager) {
                        let dark = ui.visuals().dark_mode;
                        egui::TopBottomPanel::bottom("plugin_activity_panel")
                            .show_separator_line(false)
                            .frame(
                                egui::Frame::new()
                                    .fill(crate::theme::plugin_log_bg(dark))
                                    .stroke(egui::Stroke::new(
                                        1.0_f32,
                                        crate::theme::plugin_log_border(dark),
                                    ))
                                    .corner_radius(10.0)
                                    .inner_margin(egui::Margin::symmetric(14, 10)),
                            )
                            .default_height(260.0)
                            .show_inside(ui, |ui| {
                                plugin_activity_panel(ui, &mut self.plugin_manager);
                            });
                    }
                    if self.plugin_tab == PluginTab::Search {
                        egui::Frame::new()
                            .fill(theme::surface(dark))
                            .stroke(egui::Stroke::new(1.0_f32, theme::border(dark)))
                            .corner_radius(10.0)
                            .inner_margin(egui::Margin::symmetric(12, 12))
                            .show(ui, |ui| {
                                ui.horizontal(|ui| {
                                    plugin_search_field(ui, &mut self.plugin_manager.query);
                                    if ui
                                        .add_enabled(
                                            !self.plugin_manager.busy,
                                            egui::Button::new(
                                                egui::RichText::new("搜索仓库")
                                                    .color(egui::Color32::WHITE),
                                            )
                                            .fill(theme::accent_for(dark))
                                            .min_size(egui::vec2(104.0, 42.0)),
                                        )
                                        .clicked()
                                    {
                                        self.plugin_manager.search();
                                    }
                                });
                                ui.add_space(6.0);
                                ui.label(
                                    egui::RichText::new(
                                        "仅支持 https 的 GitHub / GitLab 仓库；安装依赖使用 python -m pip install -r requirements.txt。",
                                    )
                                    .size(11.5)
                                    .color(theme::text3(dark)),
                                );
                            });
                        if self.plugin_manager.searching {
                            ui.add_space(8.0);
                            ui.horizontal(|ui| {
                                ui.spinner();
                                ui.label(egui::RichText::new("正在搜索插件…").weak());
                            });
                        }
                        let mut install = None;
                        if !self.plugin_manager.results.is_empty() {
                            let action = plugin_search_results_list(
                                ui,
                                &self.plugin_manager.results,
                                !self.plugin_manager.busy,
                            );
                            if let Some(url) = action.open_link {
                                open_external_url(ui.ctx(), &url);
                            }
                            install = action.install;
                        } else if !self.plugin_manager.busy
                            && !self.plugin_manager.query.trim().is_empty()
                            && self
                                .plugin_manager
                                .message
                                .as_deref()
                                .is_none_or(is_plugin_search_summary)
                        {
                            egui::Frame::new()
                                .fill(theme::surface(dark))
                                .stroke(egui::Stroke::new(1.0_f32, theme::border(dark)))
                                .corner_radius(10.0)
                                .inner_margin(egui::Margin::symmetric(16, 12))
                                .show(ui, |ui| {
                                    ui.set_width(ui.available_width());
                                    ui.vertical_centered(|ui| {
                                        ui.label(
                                            egui::RichText::new("没有找到插件仓库")
                                                .strong()
                                                .color(theme::text(dark)),
                                        );
                                        ui.label(
                                            egui::RichText::new(
                                                "试试更短的关键词，或粘贴仓库地址。",
                                            )
                                            .size(12.0)
                                            .color(theme::text3(dark)),
                                        );
                                    });
                                });
                        }
                        if let Some(url) = install {
                            self.plugin_manager.install(
                                std::path::Path::new(&self.settings.comfy_root),
                                &url,
                                self.settings
                                    .auto_install_comfy_dependencies
                                    .then(|| std::path::Path::new(&self.settings.comfy_python)),
                            );
                        }
                    }
                    if self.plugin_tab == PluginTab::Installed {
                        ui.horizontal(|ui| {
                            ui.label(
                                egui::RichText::new("已安装的自定义节点")
                                    .strong()
                                    .size(15.0)
                                    .color(theme::text(dark)),
                            );
                            ui.with_layout(
                                egui::Layout::right_to_left(egui::Align::Center),
                                |ui| {
                                    if ui.button("刷新列表").clicked() {
                                        self.plugin_list = None;
                                    }
                                },
                            );
                        });
                        ui.add_space(10.0);
                        if self.plugin_list.is_none() {
                            self.plugin_list = Some(plugins::installed(std::path::Path::new(
                                &self.settings.comfy_root,
                            )));
                        }
                        match self.plugin_list.as_ref().unwrap() {
                            Err(error) => {
                                ui.label(error);
                                if ui.button("前往设置").clicked() {
                                    self.page = Page::Settings;
                                }
                            }
                            Ok(list) if list.is_empty() => {
                                plugin_empty_state(ui);
                            }
                            Ok(list) => {
                                let action = installed_plugins_table(
                                    ui,
                                    list,
                                    &mut self.installed_sort,
                                    &mut self.installed_widths,
                                    self.plugin_manager.busy,
                                );
                                match action {
                                    InstalledTableAction::None => {}
                                    InstalledTableAction::Update(plugin) => {
                                        self.plugin_pending_action = Some(PendingPluginAction {
                                            kind: PluginActionKind::Update,
                                            plugin: plugin.name.clone(),
                                        });
                                        self.plugin_manager.update(&plugin);
                                        settle_plugin_action(
                                            &mut self.plugin_pending_action,
                                            &self.plugin_manager,
                                            &mut self.plugin_notice,
                                        );
                                    }
                                    InstalledTableAction::InstallDependencies(plugin) => {
                                        self.plugin_pending_action = Some(PendingPluginAction {
                                            kind: PluginActionKind::Dependencies,
                                            plugin: plugin.name.clone(),
                                        });
                                        self.plugin_manager.install_dependencies(
                                            std::path::Path::new(&self.settings.comfy_python),
                                            &plugin,
                                        );
                                        settle_plugin_action(
                                            &mut self.plugin_pending_action,
                                            &self.plugin_manager,
                                            &mut self.plugin_notice,
                                        );
                                    }
                                    InstalledTableAction::RequestUninstall(path) => {
                                        self.pending_uninstall = Some(path);
                                    }
                                }
                                if let Some(path) = self.pending_uninstall.clone() {
                                    let name = list
                                        .iter()
                                        .find(|plugin| plugin.path == path)
                                        .map(|plugin| plugin.name.clone());
                                    match name {
                                        None => self.pending_uninstall = None,
                                        Some(name) => match uninstall_confirm_modal(
                                            ui.ctx(),
                                            &name,
                                            self.plugin_manager.busy,
                                        ) {
                                            UninstallDialogChoice::None => {}
                                            UninstallDialogChoice::Cancel => {
                                                self.pending_uninstall = None;
                                            }
                                            UninstallDialogChoice::Confirm => {
                                                self.pending_uninstall = None;
                                                self.plugin_pending_action =
                                                    Some(PendingPluginAction {
                                                        kind: PluginActionKind::Uninstall,
                                                        plugin: name.clone(),
                                                    });
                                                self.plugin_manager.uninstall(
                                                    std::path::Path::new(
                                                        &self.settings.comfy_root,
                                                    ),
                                                    &path,
                                                );
                                                settle_plugin_action(
                                                    &mut self.plugin_pending_action,
                                                    &self.plugin_manager,
                                                    &mut self.plugin_notice,
                                                );
                                            }
                                        },
                                    }
                                }
                                let widths = installed_widths_setting(self.installed_widths);
                                if widths != self.settings.installed_widths {
                                    self.settings.installed_widths = widths;
                                    if let Err(error) = self.settings.save() {
                                        settings::log(&format!(
                                            "保存插件表格列宽失败：{error}"
                                        ));
                                    }
                                }
                            }
                        }
                    }
                } else if self.page == Page::Settings {
                    self.plugin_manager.git_proxy = self.settings.git_proxy_enabled
                        .then(|| self.settings.git_proxy.trim().to_owned())
                        .filter(|proxy| !proxy.is_empty());
                    egui::ScrollArea::vertical()
                        .id_salt("settings_content")
                        .auto_shrink([false, true])
                        .max_height(ui.available_height() - 48.0)
                        .show(ui, |ui| {
                            settings_card(
                                ui,
                                "文件保存与来源",
                                "设置模型文件默认保存位置，并选择 Hugging Face 官方站点或镜像。",
                                |ui| {
                                    let can_choose = self.path_picker.is_none();
                                    if settings_path_input(
                                        ui,
                                        "默认保存目录",
                                        &mut self.settings.directory,
                                        "选择目录…",
                                        can_choose,
                                    ) {
                                        let field = settings::PathField::Downloads;
                                        self.path_picker = Some((field, settings::choose_path(field)));
                                    }
                                    ui.add_space(12.0);
                                    if ui.available_width() < 420.0 {
                                        ui.label(egui::RichText::new("Hugging Face 下载源").strong());
                                    }
                                    ui.horizontal(|ui| {
                                        if ui.available_width() >= 420.0 {
                                            ui.allocate_ui_with_layout(
                                                egui::vec2(142.0, 38.0),
                                                egui::Layout::left_to_right(egui::Align::Center),
                                                |ui| {
                                                    ui.set_min_width(142.0);
                                                    ui.label(
                                                        egui::RichText::new("Hugging Face 下载源")
                                                            .strong(),
                                                    );
                                                },
                                            );
                                        }
                                        egui::ComboBox::from_id_salt("settings_hf_source")
                                            .selected_text(if self.settings.hf_mirror { "Hugging Face 镜像" } else { "Hugging Face 官网" })
                                            .show_ui(ui, |ui| {
                                                ui.selectable_value(&mut self.settings.hf_mirror, false, "Hugging Face 官网");
                                                ui.selectable_value(&mut self.settings.hf_mirror, true, "Hugging Face 镜像");
                                            });
                                    });
                                },
                            );
                            ui.add_space(12.0);
                            settings_card(
                                ui,
                                "模型搜索平台",
                                "选择参与搜索的平台，并设置结果优先级。",
                                |ui| {
                                    ui.horizontal_wrapped(|ui| {
                                        platform_chip(
                                            ui,
                                            "Hugging Face",
                                            &mut self.settings.search_huggingface,
                                        );
                                        platform_chip(
                                            ui,
                                            "魔塔",
                                            &mut self.settings.search_modelscope,
                                        );
                                        platform_chip(
                                            ui,
                                            "Civitai",
                                            &mut self.settings.search_civitai,
                                        );
                                    });
                                    ui.add_space(8.0);
                                    settings_search_priority(
                                        ui,
                                        &mut self.settings.search_priority,
                                    );
                                },
                            );
                            ui.add_space(12.0);
                            settings_card(
                                ui,
                                "ComfyUI 环境",
                                "设置插件安装目录和用于依赖安装的 Python。",
                                |ui| {
                                    let can_choose = self.path_picker.is_none();
                                    if settings_path_input(
                                        ui,
                                        "ComfyUI 根目录",
                                        &mut self.settings.comfy_root,
                                        "选择目录…",
                                        can_choose,
                                    ) {
                                        let field = settings::PathField::ComfyRoot;
                                        self.path_picker = Some((field, settings::choose_path(field)));
                                    }
                                    ui.add_space(8.0);
                                    if settings_path_input(
                                        ui,
                                        "ComfyUI Python 路径",
                                        &mut self.settings.comfy_python,
                                        "选择 Python…",
                                        can_choose,
                                    ) {
                                        let field = settings::PathField::Python;
                                        self.path_picker = Some((field, settings::choose_path(field)));
                                    }
                                    ui.add_space(8.0);
                                    ui.checkbox(
                                        &mut self.settings.auto_install_comfy_dependencies,
                                        "安装插件后自动安装 requirements.txt",
                                    );
                                    ui.separator();
                                    ui.checkbox(&mut self.settings.git_proxy_enabled, "Git 操作使用代理");
                                    ui.add_enabled_ui(self.settings.git_proxy_enabled, |ui| {
                                        ui.label("代理地址");
                                        ui.add(egui::TextEdit::singleline(&mut self.settings.git_proxy)
                                            .hint_text("http://127.0.0.1:7897")
                                            .desired_width(f32::INFINITY));
                                        ui.label(
                                            egui::RichText::new(
                                                "代理地址可能包含账号密码，将使用 Windows DPAPI 加密保存，不写入 settings.json。",
                                            )
                                            .weak(),
                                        );
                                    });
                                },
                            );
                            ui.add_space(12.0);
                            settings_card(
                                ui,
                                "下载并发",
                                "平衡下载速度与电脑响应。大文件可分块并行传输。",
                                |ui| {
                                    ui.columns(2, |columns| {
                                        columns[0].label(egui::RichText::new("同时下载文件数").strong());
                                        let _ = settings_concurrency_combo(
                                            &mut columns[0],
                                            &mut self.settings.concurrency,
                                        );
                                        columns[0].label("控制并行下载的文件数量。");
                                        columns[1].label(egui::RichText::new("单文件分块线程数").strong());
                                        settings_chunk_threads_combo(
                                            &mut columns[1],
                                            &mut self.settings.chunk_threads,
                                        );
                                        columns[1].label("仅对支持 Range 的大文件生效。");
                                    });
                                    ui.add_space(8.0);
                                    ui.label(egui::RichText::new("达到 16 MB 且支持 Range 与 ETag 的文件会按单文件分块线程数并行下载，最多 32 个连接。分段写入带缓冲，下载完成后多线程合并，界面保持响应。").weak());
                                },
                            );
                            ui.add_space(12.0);
                            settings_card(
                                ui,
                                "访问凭据",
                                "凭据与 Git 代理账号密码以 Windows 当前用户 DPAPI 加密后保存在本机。启动时自动加载并检查有效性。",
                                |ui| {
                                    ui.columns(2, |columns| {
                                        columns[0].label(egui::RichText::new("Hugging Face Token").strong());
                                        let changed = credential_input(&mut columns[0], &mut self.session_credentials.huggingface, &mut self.show_credential[0], "hf_token");
                                        if changed { self.credential_status[0] = if self.session_credentials.huggingface.is_empty() { credentials::CredentialStatus::NotSet } else { credentials::CredentialStatus::NeedsValidation }; }
                                        columns[0].horizontal(|ui| {
                                            ui.colored_label(self.credential_status[0].color(), self.credential_status[0].label());
                                            ui.label(egui::RichText::new("私有仓库访问").weak());
                                        });
                                        columns[1].label(egui::RichText::new("ModelScope Access Token").strong());
                                        let changed = credential_input(&mut columns[1], &mut self.session_credentials.modelscope, &mut self.show_credential[1], "modelscope_token");
                                        if changed { self.credential_status[1] = if self.session_credentials.modelscope.is_empty() { credentials::CredentialStatus::NotSet } else { credentials::CredentialStatus::NeedsValidation }; }
                                        columns[1].horizontal(|ui| {
                                            ui.colored_label(self.credential_status[1].color(), self.credential_status[1].label());
                                            ui.label(egui::RichText::new("受限仓库访问").weak());
                                        });
                                    });
                                    ui.add_space(8.0);
                                    ui.label(egui::RichText::new("Civitai API Key").strong());
                                    let changed = credential_input(ui, &mut self.session_credentials.civitai, &mut self.show_credential[2], "civitai_token");
                                    if changed { self.credential_status[2] = if self.session_credentials.civitai.is_empty() { credentials::CredentialStatus::NotSet } else { credentials::CredentialStatus::NeedsValidation }; }
                                    ui.colored_label(self.credential_status[2].color(), self.credential_status[2].label());
                                    ui.add_space(10.0);
                                    ui.horizontal_wrapped(|ui| {
                                        if ui.button("保存凭据").clicked() {
                                            let secrets = credentials::StoredSecrets {
                                                credentials: self.session_credentials.clone(),
                                                git_proxy: self.settings.git_proxy.trim().to_owned(),
                                            };
                                            match credentials::save_secrets(&secrets) {
                                                Ok(()) => {
                                                    self.credential_message = Some(if secrets.is_empty() { "凭据已清除".into() } else { "凭据已加密保存".into() });
                                                    self.credential_status = [
                                                        if self.session_credentials.huggingface.is_empty() { credentials::CredentialStatus::NotSet } else { credentials::CredentialStatus::Checking },
                                                        if self.session_credentials.modelscope.is_empty() { credentials::CredentialStatus::NotSet } else { credentials::CredentialStatus::Checking },
                                                        if self.session_credentials.civitai.is_empty() { credentials::CredentialStatus::NotSet } else { credentials::CredentialStatus::Checking },
                                                    ];
                                                    self.credential_validation = Some(credentials::start_validation(self.session_credentials.clone()));
                                                }
                                                Err(error) => self.credential_message = Some(error),
                                            }
                                        }
                                        if ui.button("重新验证").clicked() {
                                            self.credential_status = [
                                                if self.session_credentials.huggingface.is_empty() { credentials::CredentialStatus::NotSet } else { credentials::CredentialStatus::Checking },
                                                if self.session_credentials.modelscope.is_empty() { credentials::CredentialStatus::NotSet } else { credentials::CredentialStatus::Checking },
                                                if self.session_credentials.civitai.is_empty() { credentials::CredentialStatus::NotSet } else { credentials::CredentialStatus::Checking },
                                            ];
                                            self.credential_validation = Some(credentials::start_validation(self.session_credentials.clone()));
                                        }
                                    });
                                    if let Some(message) = &self.credential_message {
                                        ui.label(message);
                                    }
                                },
                            );
                            ui.add_space(12.0);
                            settings_card(
                                ui,
                                "界面外观",
                                "切换应用的浅色或深色主题。",
                                |ui| {
                                    theme_setting_row(ui, &mut self.settings.dark);
                                },
                            );
                            ui.add_space(12.0);
                            settings_card(
                                ui,
                                "日志",
                                "查看最近的应用操作记录，或打开日志文件夹。",
                                |ui| {
                                    ui.add(
                                        egui::Label::new(
                                            egui::RichText::new(settings::log_file().display().to_string())
                                                .weak(),
                                        )
                                        .truncate(),
                                    );
                                    ui.add_space(6.0);
                                    ui.horizontal_wrapped(|ui| {
                                        if ui.button("打开日志目录").clicked() {
                                            if let Err(error) = settings::open_log_directory() {
                                                self.settings_message =
                                                    Some(format!("打开日志目录失败：{error}"));
                                            }
                                        }
                                        if ui.button("查看最近日志").clicked() {
                                            self.log_view = Some(settings::recent_log());
                                        }
                                    });
                                    if let Some(log) = &self.log_view {
                                        ui.add_space(8.0);
                                        match log {
                                            Ok(text) if text.is_empty() => {
                                                ui.label("暂无日志");
                                            }
                                            Ok(text) => {
                                                egui::ScrollArea::vertical()
                                                    .id_salt("recent_log")
                                                    .auto_shrink([false, true])
                                                    .max_height(200.0)
                                                    .stick_to_bottom(true)
                                                    .show(ui, |ui| {
                                                        ui.add(
                                                            egui::Label::new(
                                                                egui::RichText::new(text)
                                                                    .monospace(),
                                                            )
                                                            .wrap(),
                                                        );
                                                    });
                                            }
                                            Err(error) => {
                                                ui.colored_label(
                                                    theme::danger(ui.visuals().dark_mode),
                                                    format!("读取日志失败：{error}"),
                                                );
                                            }
                                        }
                                        if ui.button("关闭日志预览").clicked() {
                                            self.log_view = None;
                                        }
                                    }
                                },
                            );
                        });
                    ui.horizontal_wrapped(|ui| {
                        if ui.button("恢复默认设置").clicked() {
                            self.settings = settings::Settings::default();
                            self.settings_message = Some("已恢复默认值，请应用并保存以生效".into());
                        }
                        if ui
                            .add(
                                egui::Button::new(
                                    egui::RichText::new("应用并保存").color(egui::Color32::WHITE),
                                )
                                .fill(theme::accent_for(ui.visuals().dark_mode))
                                .min_size(egui::vec2(132.0, 38.0)),
                            )
                            .clicked()
                        {
                            match self.settings.validated() {
                                Err(error) => self.settings_message = Some(error),
                                Ok(settings) => match settings.save() {
                                    Ok(()) => {
                                        let mut message = "设置已保存".to_owned();
                                        let secrets = credentials::StoredSecrets {
                                            credentials: self.session_credentials.clone(),
                                            git_proxy: settings.git_proxy.trim().to_owned(),
                                        };
                                        if let Err(error) = credentials::save_secrets(&secrets) {
                                            message = format!(
                                                "设置已保存，但 Git 代理凭据保存失败：{error}"
                                            );
                                        }
                                        settings::log("设置已保存");
                                        self.settings = settings;
                                        self.installed_widths =
                                            self.settings.installed_widths.map(f32::from);
                                        self.plugin_list = None;
                                        self.downloads.directory =
                                            self.settings.directory.trim().into();
                                        self.downloads.set_concurrency(self.settings.concurrency);
                                        self.downloads.chunk_threads = self.settings.chunk_threads;
                                        self.downloads.hf_mirror = self.settings.hf_mirror;
                                        self.downloads.columns = self.settings.task_columns.clone();
                                        self.initialized = false;
                                        self.settings_message = Some(message);
                                    }
                                    Err(error) => {
                                        self.settings_message = Some(format!("保存失败：{error}"))
                                    }
                                },
                            }
                        }
                    });
                    if let Some(message) = &self.settings_message {
                        ui.label(message);
                    }
                } else {
                    ui.heading(self.page.title());
                    ui.label(self.page.description());
                    ui.separator();
                    ui.label("此页面功能待实现");
                }
            });
        if let Some(notice) = self.plugin_notice.clone() {
            if plugin_notice_modal(ctx, &notice) {
                self.plugin_notice = None;
            }
        }
        if self.status_log_open {
            let mut open = true;
            egui::Window::new("日志")
                .open(&mut open)
                .collapsible(false)
                .resizable(true)
                .default_width(760.0)
                .anchor(egui::Align2::CENTER_CENTER, [0.0, 0.0])
                .show(ctx, |ui| {
                    let dark = ui.visuals().dark_mode;
                    ui.horizontal(|ui| {
                        ui.add(
                            egui::Label::new(
                                egui::RichText::new(settings::log_file().display().to_string())
                                    .size(11.5)
                                    .color(theme::text3(dark)),
                            )
                            .truncate(),
                        );
                        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                            if ui.button("关闭").clicked() {
                                self.status_log_open = false;
                            }
                            if ui.button("刷新").clicked() {
                                self.log_view = Some(settings::recent_log());
                            }
                            if ui.button("打开日志目录").clicked() {
                                if let Err(error) = settings::open_log_directory() {
                                    self.settings_message =
                                        Some(format!("打开日志目录失败：{error}"));
                                }
                            }
                        });
                    });
                    ui.add_space(8.0);
                    egui::Frame::new()
                        .fill(theme::plugin_log_bg(dark))
                        .stroke(egui::Stroke::new(1.0_f32, theme::plugin_log_border(dark)))
                        .corner_radius(8.0)
                        .inner_margin(egui::Margin::same(10))
                        .show(ui, |ui| {
                            ui.set_min_width(700.0);
                            egui::ScrollArea::vertical()
                                .id_salt("status_log_modal")
                                .auto_shrink([false, true])
                                .max_height(420.0)
                                .stick_to_bottom(true)
                                .show(ui, |ui| match &self.log_view {
                                    Some(Ok(text)) if text.is_empty() => {
                                        ui.label(
                                            egui::RichText::new("暂无日志")
                                                .color(theme::text3(dark)),
                                        );
                                    }
                                    Some(Ok(text)) => {
                                        ui.add(
                                            egui::Label::new(
                                                egui::RichText::new(text.as_str())
                                                    .monospace()
                                                    .size(12.0)
                                                    .color(theme::plugin_log_text(dark)),
                                            )
                                            .wrap(),
                                        );
                                    }
                                    Some(Err(error)) => {
                                        ui.colored_label(
                                            theme::danger(dark),
                                            format!("读取日志失败：{error}"),
                                        );
                                    }
                                    None => {}
                                });
                        });
                });
            if !open {
                self.status_log_open = false;
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn navigation_has_four_distinct_pages() {
        assert_eq!(Page::default(), Page::Models);
        let titles: std::collections::HashSet<_> =
            Page::ALL.iter().map(|page| page.title()).collect();
        assert_eq!(titles.len(), 4);
        assert!(Page::ALL.iter().all(|page| !page.description().is_empty()));
    }

    #[test]
    fn plugin_tabs_are_exclusive() {
        let mut tab = PluginTab::default();
        assert!(tab == PluginTab::Search);
        tab = PluginTab::Installed;
        assert!(tab != PluginTab::Search);
        assert!(tab == PluginTab::Installed);
    }

    #[test]
    fn icon_decodes_to_rgba() {
        let icon = application_icon().unwrap();
        assert!(icon.width > 0 && icon.height > 0);
        assert_eq!(icon.rgba.len(), (icon.width * icon.height * 4) as usize);
    }

    #[test]
    fn navigation_icon_stays_inside_row() {
        let row = egui::Rect::from_min_size(egui::pos2(20.0, 40.0), egui::vec2(180.0, 40.0));
        let icon = egui::Rect::from_center_size(
            egui::pos2(row.left() + 22.0, row.center().y),
            egui::vec2(20.0, 20.0),
        );
        assert!(row.contains_rect(icon));
        assert_eq!(icon.center().y, row.center().y);
    }

    #[test]
    fn settings_card_renders_group_heading_description_and_content() {
        let ctx = egui::Context::default();
        let mut first_y = 0.0;
        let mut second_y = 0.0;
        let mut first_column_x = 0.0;
        let mut second_column_x = 0.0;
        let output = ctx.run(
            egui::RawInput {
                screen_rect: Some(egui::Rect::from_min_size(
                    egui::Pos2::ZERO,
                    egui::vec2(1200.0, 900.0),
                )),
                ..Default::default()
            },
            |ctx| {
                egui::CentralPanel::default().show(ctx, |ui| {
                    settings_card(
                        ui,
                        "文件保存",
                        "设置模型文件的默认保存位置。",
                        |ui| {
                            let first = ui.label("第一行设置");
                            first_y = first.rect.center().y;
                            first_column_x = first.rect.left();
                            second_y = ui.label("第二行设置").rect.center().y;
                        },
                    );
                    settings_card(ui, "界面外观", "切换应用主题。", |ui| {
                        second_column_x = ui.label("颜色主题").rect.left();
                        let _ = ui.button("切换到深色主题");
                    });
                });
            },
        );
        assert!(!output.shapes.is_empty());
        assert!(
            second_y > first_y,
            "settings card controls must stack vertically"
        );
        assert_eq!(
            first_column_x, second_column_x,
            "settings cards must share a left edge"
        );
    }

    #[test]
    fn resizable_table_header_renders_and_keeps_its_column_width() {
        let ctx = egui::Context::default();
        let mut width = 180.0;
        let output = ctx.run(egui::RawInput::default(), |ctx| {
            egui::CentralPanel::default().show(ctx, |ui| {
                resizable_table_header(ui, "文件名", &mut width, "file-name", 36.0);
            });
        });
        assert!(!output.shapes.is_empty());
        assert_eq!(width, 180.0);
    }

    #[test]
    fn credential_input_renders_eye_toggle_in_both_states() {
        let ctx = egui::Context::default();
        let mut secret = "sample credential".to_owned();
        let mut revealed = false;
        let output = ctx.run(egui::RawInput::default(), |ctx| {
            egui::CentralPanel::default().show(ctx, |ui| {
                assert!(!credential_input(
                    ui,
                    &mut secret,
                    &mut revealed,
                    "credential"
                ));
                revealed = true;
                assert!(!credential_input(
                    ui,
                    &mut secret,
                    &mut revealed,
                    "credential"
                ));
            });
        });
        assert!(!output.shapes.is_empty());
    }

    #[test]
    fn theme_toggle_button_label_and_state_switch_both_directions() {
        let mut dark = false;
        assert_eq!(theme_toggle_label(dark), "切换到深色主题");
        toggle_theme(&mut dark);
        assert!(dark);
        assert_eq!(theme_toggle_label(dark), "切换到浅色主题");
        toggle_theme(&mut dark);
        assert!(!dark);
    }

    #[test]
    fn plugin_empty_state_renders() {
        let ctx = egui::Context::default();
        let output = ctx.run(egui::RawInput::default(), |ctx| {
            egui::CentralPanel::default().show(ctx, plugin_empty_state);
        });
        assert!(!output.shapes.is_empty());
    }

    #[test]
    fn plugin_repository_row_renders_repository_details_and_action() {
        let ctx = egui::Context::default();
        let repo = plugins::Repository {
            name: "sample/custom-node".into(),
            url: "https://github.com/sample/custom-node".into(),
            description: "A ComfyUI custom node repository".into(),
        };
        let output = ctx.run(egui::RawInput::default(), |ctx| {
            egui::CentralPanel::default().show(ctx, |ui| {
                let heading = plugin_search_results_heading(ui, 1);
                assert!(heading.height() < 48.0);
                let row_top = ui.cursor().top();
                let action = plugin_repository_row(ui, &repo, true, false);
                assert_eq!(action, PluginSearchAction::default());
                assert!(ui.cursor().top() - row_top < 100.0);
            });
        });
        let text = rendered_text(&output);
        assert!(text.contains("安装插件"), "install button missing");
        assert!(text.contains("打开链接"), "open link button missing");
    }

    #[test]
    fn plugin_repository_row_opens_link_and_returns_install_url() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let repo = plugins::Repository {
            name: "sample/custom-node".into(),
            url: "https://github.com/sample/custom-node".into(),
            description: "A ComfyUI custom node repository".into(),
        };
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(900.0, 600.0));
        let render = |events: Vec<egui::Event>, action: &mut Option<PluginSearchAction>| {
            ctx.run(
                egui::RawInput {
                    screen_rect: Some(screen),
                    events,
                    ..Default::default()
                },
                |ctx| {
                    egui::CentralPanel::default().show(ctx, |ui| {
                        let result = plugin_repository_row(ui, &repo, true, false);
                        if let Some(url) = &result.open_link {
                            open_external_url(ui.ctx(), url);
                        }
                        *action = Some(result);
                    });
                },
            )
        };
        let mut action = None;
        let _ = render(Vec::new(), &mut action);
        let output = render(Vec::new(), &mut action);
        let install_pos = text_center(&output, "安装插件").expect("install button rendered");
        let open_pos = text_center(&output, "打开链接").expect("open link button rendered");
        assert!(
            open_pos.x > install_pos.x,
            "open link should sit beside install"
        );

        let mut last = None;
        for events in pointer_click_events(open_pos) {
            let output = render(events, &mut action);
            last = Some(output);
        }
        let output = last.unwrap();
        assert!(
            output
                .platform_output
                .commands
                .iter()
                .any(|command| matches!(
                    command,
                    egui::OutputCommand::OpenUrl(open)
                        if open.url == repo.url && open.new_tab
                )),
            "clicking open link should request the repository URL: {:?}",
            output.platform_output.commands
        );
        assert_eq!(
            action.as_ref().unwrap().open_link.as_deref(),
            Some(repo.url.as_str())
        );
        assert!(action.as_ref().unwrap().install.is_none());

        let mut install_action = None;
        for events in pointer_click_events(install_pos) {
            let _ = render(events, &mut install_action);
        }
        let action = install_action.unwrap();
        assert_eq!(action.install.as_deref(), Some(repo.url.as_str()));
        assert!(action.open_link.is_none());

        // 非 HTTP(S) 链接不会被打开
        let ctx = egui::Context::default();
        let output = ctx.run(egui::RawInput::default(), |ctx| {
            open_external_url(ctx, "file:///C:/Windows/System32/calc.exe");
            open_external_url(ctx, "javascript:alert(1)");
        });
        assert!(
            !output
                .platform_output
                .commands
                .iter()
                .any(|command| matches!(command, egui::OutputCommand::OpenUrl(_))),
            "non-http links must not be opened"
        );
    }

    #[test]
    fn plugin_search_results_fill_remaining_height() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(900.0, 600.0));
        let results: Vec<plugins::Repository> = (0..8)
            .map(|index| plugins::Repository {
                name: format!("sample/repo-{index}"),
                url: format!("https://github.com/sample/repo-{index}"),
                description: "A ComfyUI custom node repository".into(),
            })
            .collect();
        let mut output = None;
        for _ in 0..2 {
            output = Some(ctx.run(
                egui::RawInput {
                    screen_rect: Some(screen),
                    ..Default::default()
                },
                |ctx| {
                    egui::CentralPanel::default().show(ctx, |ui| {
                        ui.add_space(4.0);
                        let action = plugin_search_results_list(ui, &results, true);
                        assert_eq!(action, PluginSearchAction::default());
                    });
                },
            ));
        }
        let output = output.unwrap();
        let text = rendered_text(&output);
        assert!(text.contains("搜索结果"), "heading missing: {text:?}");
        assert!(text.contains("8 个仓库"), "count missing: {text:?}");
        let lowest_clip = output
            .shapes
            .iter()
            .map(|clipped| clipped.clip_rect.max.y)
            .fold(0.0_f32, f32::max);
        assert!(
            lowest_clip > 540.0,
            "results list should extend to the bottom of the panel, got clip bottom {lowest_clip}"
        );
    }

    #[test]
    fn plugin_search_field_keeps_text_inside_visible_outer_border() {
        let ctx = egui::Context::default();
        let mut query = "repository".to_owned();
        let output = ctx.run(egui::RawInput::default(), |ctx| {
            egui::CentralPanel::default().show(ctx, |ui| {
                let (field, frame) = plugin_search_field(ui, &mut query);
                assert!(field.rect.left() - frame.left() >= 10.0);
                assert!(frame.contains_rect(field.rect));
            });
        });
        assert!(!output.shapes.is_empty());
        let border = plugin_search_border();
        assert_eq!(border.color, crate::theme::accent());
        assert!(border.width >= 1.5);
    }

    #[test]
    fn plugin_status_messages_keep_results_and_errors() {
        let mut manager = plugins::Manager::default();
        manager.message = Some("找到 3 个仓库".into());
        assert_eq!(plugin_status_message(&manager), None);
        assert!(!plugin_activity_visible(&manager));
        manager.busy = true;
        manager.searching = true;
        manager.message = Some("正在搜索插件…".into());
        assert_eq!(plugin_status_message(&manager), None);
        assert!(
            !plugin_activity_visible(&manager),
            "searching should not show the task log panel"
        );
        manager.message = Some("正在执行 Git 操作…".into());
        assert_eq!(plugin_status_message(&manager), Some("正在执行 Git 操作…"));
        assert!(
            plugin_activity_visible(&manager),
            "searching flag without operation should not hide install tasks"
        );
        manager.searching = false;
        assert!(plugin_activity_visible(&manager));
        manager.busy = false;
        manager.message = Some("插件已卸载".into());
        assert_eq!(plugin_status_message(&manager), Some("插件已卸载"));
        assert!(plugin_activity_visible(&manager));
        manager.message = Some("操作失败：权限不足".into());
        assert_eq!(plugin_status_message(&manager), Some("操作失败：权限不足"));
        manager.message = None;
        manager.outcome = Some(plugins::OperationOutcome {
            kind: plugins::OutcomeKind::Success,
            message: "插件下载成功".into(),
        });
        assert!(plugin_activity_visible(&manager));
        let mut empty = plugins::Manager::default();
        assert!(!plugin_activity_visible(&empty));
        empty.output.push_back("Cloning into 'demo'...".into());
        assert!(plugin_activity_visible(&empty));
    }

    #[test]
    fn plugin_activity_panel_shows_success_and_failure_results() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(900.0, 600.0));
        let mut manager = plugins::Manager::default();
        manager.outcome = Some(plugins::OperationOutcome {
            kind: plugins::OutcomeKind::Success,
            message: "插件下载成功".into(),
        });
        let mut output = None;
        for _ in 0..2 {
            output = Some(ctx.run(
                egui::RawInput {
                    screen_rect: Some(screen),
                    ..Default::default()
                },
                |ctx| {
                    egui::CentralPanel::default().show(ctx, |ui| {
                        plugin_activity_panel(ui, &mut manager);
                    });
                },
            ));
        }
        let text = rendered_text(output.as_ref().unwrap());
        assert!(
            text.contains("插件任务日志"),
            "panel heading missing: {text:?}"
        );
        assert!(
            text.contains("成功：插件下载成功"),
            "successful install result missing: {text:?}"
        );

        manager.outcome = Some(plugins::OperationOutcome {
            kind: plugins::OutcomeKind::Failed,
            message: "无法连接仓库服务器，请检查网络".into(),
        });
        let output = ctx.run(
            egui::RawInput {
                screen_rect: Some(screen),
                ..Default::default()
            },
            |ctx| {
                egui::CentralPanel::default().show(ctx, |ui| {
                    plugin_activity_panel(ui, &mut manager);
                });
            },
        );
        let text = rendered_text(&output);
        assert!(
            text.contains("失败：无法连接仓库服务器，请检查网络"),
            "failure reason missing: {text:?}"
        );
    }

    #[test]
    fn plugin_notices_describe_installed_plugin_actions() {
        let action = |kind| PendingPluginAction {
            kind,
            plugin: "demo-plugin".into(),
        };
        let outcome = |kind, message: &str| plugins::OperationOutcome {
            kind,
            message: message.into(),
        };
        let update_ok = PluginNotice::new(
            action(PluginActionKind::Update),
            outcome(plugins::OutcomeKind::Success, "插件更新成功"),
        );
        assert_eq!(update_ok.title, "更新成功");
        assert_eq!(update_ok.plugin, "demo-plugin");
        assert_eq!(update_ok.message, "插件已更新到最新版本。");
        assert_eq!(update_ok.kind, plugins::OutcomeKind::Success);

        let deps_ok = PluginNotice::new(
            action(PluginActionKind::Dependencies),
            outcome(plugins::OutcomeKind::Success, "Python 依赖安装完成：numpy"),
        );
        assert_eq!(deps_ok.title, "依赖安装成功");
        assert_eq!(deps_ok.message, "Python 依赖安装完成：numpy");

        let deps_fail = PluginNotice::new(
            action(PluginActionKind::Dependencies),
            outcome(plugins::OutcomeKind::Failed, "依赖下载连接失败"),
        );
        assert_eq!(deps_fail.title, "依赖安装失败");
        assert_eq!(deps_fail.message, "依赖下载连接失败");
        assert_eq!(deps_fail.kind, plugins::OutcomeKind::Failed);

        let uninstall_ok = PluginNotice::new(
            action(PluginActionKind::Uninstall),
            outcome(plugins::OutcomeKind::Success, "插件已卸载"),
        );
        assert_eq!(uninstall_ok.title, "卸载成功");
        assert_eq!(uninstall_ok.message, "插件目录及其文件已删除。");

        let uninstall_fail = PluginNotice::new(
            action(PluginActionKind::Uninstall),
            outcome(plugins::OutcomeKind::Failed, "目录被占用"),
        );
        assert_eq!(uninstall_fail.title, "卸载失败");
        assert_eq!(uninstall_fail.message, "目录被占用");

        let cancelled = PluginNotice::new(
            action(PluginActionKind::Update),
            outcome(plugins::OutcomeKind::Cancelled, "已取消"),
        );
        assert_eq!(cancelled.title, "更新已取消");
        assert_eq!(cancelled.message, "操作已取消。");
        assert_eq!(cancelled.kind, plugins::OutcomeKind::Cancelled);
    }

    #[test]
    fn settle_plugin_action_reports_immediate_failures_and_waits_while_busy() {
        let mut manager = plugins::Manager::default();
        manager.message = Some("未找到 requirements.txt".into());
        let mut pending = Some(PendingPluginAction {
            kind: PluginActionKind::Dependencies,
            plugin: "demo-plugin".into(),
        });
        let mut notice = None;
        settle_plugin_action(&mut pending, &manager, &mut notice);
        let notice = notice.expect("synchronous failure should still notify");
        assert_eq!(notice.title, "依赖安装失败");
        assert_eq!(notice.message, "未找到 requirements.txt");
        assert!(pending.is_none());

        let mut manager = plugins::Manager::default();
        manager.busy = true;
        let mut pending = Some(PendingPluginAction {
            kind: PluginActionKind::Update,
            plugin: "demo-plugin".into(),
        });
        let mut notice = None;
        settle_plugin_action(&mut pending, &manager, &mut notice);
        assert!(notice.is_none(), "running operations wait for completion");
        assert!(pending.is_some());
    }

    #[test]
    fn plugin_notice_modal_renders_and_dismisses() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let notice = PluginNotice::new(
            PendingPluginAction {
                kind: PluginActionKind::Update,
                plugin: "demo-plugin".into(),
            },
            plugins::OperationOutcome {
                kind: plugins::OutcomeKind::Failed,
                message: "无法连接仓库服务器，请检查网络".into(),
            },
        );
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(900.0, 600.0));
        let run = |events: Vec<egui::Event>| -> (egui::FullOutput, bool) {
            let mut dismissed = false;
            let output = ctx.run(
                egui::RawInput {
                    screen_rect: Some(screen),
                    events,
                    ..Default::default()
                },
                |ctx| {
                    dismissed = plugin_notice_modal(ctx, &notice);
                },
            );
            (output, dismissed)
        };
        let _ = run(Vec::new());
        let (output, dismissed) = run(Vec::new());
        assert!(!dismissed);
        let text = rendered_text(&output);
        assert!(text.contains("更新失败"), "title missing: {text:?}");
        assert!(text.contains("demo-plugin"), "plugin name missing");
        assert!(
            text.contains("无法连接仓库服务器，请检查网络"),
            "failure reason missing"
        );
        let confirm = text_center(&output, "确定").expect("confirm button rendered");
        let mut last = false;
        for events in pointer_click_events(confirm) {
            last = run(events).1;
        }
        assert!(last, "confirm button should dismiss the notice");
    }

    #[test]
    fn plugin_activity_panel_renders_progress_log_and_cancel() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut manager = plugins::Manager::default();
        manager.busy = true;
        manager.message = Some("正在执行 Git 操作…".into());
        manager.progress = Some("Receiving objects: 45% (9/20)".into());
        manager.output.push_back("Cloning into 'demo'...".into());
        manager.output.push_back("Receiving objects: 45%".into());
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(900.0, 600.0));
        let mut output = None;
        for _ in 0..2 {
            output = Some(ctx.run(
                egui::RawInput {
                    screen_rect: Some(screen),
                    ..Default::default()
                },
                |ctx| {
                    egui::CentralPanel::default().show(ctx, |ui| {
                        plugin_activity_panel(ui, &mut manager);
                    });
                },
            ));
        }
        let output = output.unwrap();
        let text = rendered_text(&output);
        for needle in [
            "正在执行 Git 操作…",
            "Receiving objects: 45% (9/20)",
            "安装输出",
            "Cloning into 'demo'...",
        ] {
            assert!(text.contains(needle), "missing {needle:?} in {text:?}");
        }
        let status = text_center(&output, "正在执行 Git 操作…").expect("status line rendered");
        let log = text_center(&output, "Cloning into 'demo'...").expect("log line rendered");
        assert!(
            log.y > status.y,
            "log should render below the status and progress area"
        );
    }

    #[test]
    fn plugin_search_summary_is_not_a_persistent_status_message() {
        assert!(is_plugin_search_summary("找到 1 个仓库"));
        assert!(is_plugin_search_summary("找到 0 个仓库"));
        assert!(!is_plugin_search_summary("插件安装完成"));
        assert!(!is_plugin_search_summary("正在搜索插件…"));
    }

    #[test]
    fn modified_time_uses_readable_timestamp() {
        assert_eq!(
            format_modified_time(std::time::UNIX_EPOCH),
            "1970-01-01 00:00:00"
        );
    }

    #[test]
    fn installed_sort_clicks_descending_then_ascending() {
        let mut sort = InstalledSort {
            column: PluginSortColumn::Name,
            descending: false,
        };
        sort.click(PluginSortColumn::Name);
        assert!(sort.descending);
        sort.click(PluginSortColumn::Name);
        assert!(!sort.descending);

        sort.click(PluginSortColumn::Modified);
        assert_eq!(sort.column, PluginSortColumn::Modified);
        assert!(sort.descending);
        sort.click(PluginSortColumn::Modified);
        assert!(!sort.descending);
    }

    #[test]
    fn installed_plugins_sort_by_name_and_modified_time() {
        let plugin = |name: &str, modified_seconds| plugins::Plugin {
            name: name.into(),
            path: std::path::PathBuf::from(name),
            modified: Some(
                std::time::UNIX_EPOCH + std::time::Duration::from_secs(modified_seconds),
            ),
            git: false,
            requirements: Vec::new(),
        };
        let plugins = [plugin("beta", 20), plugin("Alpha", 10)];
        let mut ordered: Vec<_> = plugins.iter().collect();
        sort_installed_plugins(
            &mut ordered,
            InstalledSort {
                column: PluginSortColumn::Name,
                descending: false,
            },
        );
        assert_eq!(ordered[0].name, "Alpha");
        sort_installed_plugins(
            &mut ordered,
            InstalledSort {
                column: PluginSortColumn::Modified,
                descending: true,
            },
        );
        assert_eq!(ordered[0].name, "beta");
    }

    #[test]
    fn search_priority_label_is_aligned_with_combo() {
        let ctx = egui::Context::default();
        let mut priority = 0usize;
        let positions = |width: f32, priority: &mut usize| {
            let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(width, 500.0));
            let output = ctx.run(
                egui::RawInput {
                    screen_rect: Some(screen),
                    ..Default::default()
                },
                |ctx| {
                    egui::CentralPanel::default().show(ctx, |ui| {
                        settings_search_priority(ui, priority);
                    });
                },
            );
            let mut label = None;
            let mut combo = None;
            for clipped in &output.shapes {
                if let egui::epaint::Shape::Text(shape) = &clipped.shape {
                    match shape.galley.text() {
                        "优先显示" => label = Some(shape.pos),
                        "Hugging Face" => combo = Some(shape.pos),
                        _ => {}
                    }
                }
            }
            (
                label.expect("priority label rendered"),
                combo.expect("priority combo rendered"),
            )
        };

        let (label, combo) = positions(900.0, &mut priority);
        assert!(
            label.x < combo.x,
            "wide layout puts label left of the combo"
        );
        assert!(
            (label.y - combo.y).abs() < 12.0,
            "wide layout aligns label and combo on one row"
        );

        let (label, combo) = positions(400.0, &mut priority);
        assert!(
            label.y < combo.y,
            "narrow layout stacks label above the combo"
        );
    }

    fn card_border_rects(output: &egui::FullOutput) -> Vec<egui::Rect> {
        output
            .shapes
            .iter()
            .filter_map(|clipped| match &clipped.shape {
                egui::epaint::Shape::Rect(rect)
                    if (rect.stroke.width - SETTINGS_CARD_STROKE).abs() < 0.01 =>
                {
                    Some(rect.rect)
                }
                _ => None,
            })
            .collect()
    }

    #[test]
    fn theme_switch_updates_egui_style_immediately() {
        let ctx = egui::Context::default();
        let mut initialized = false;
        sync_theme(&ctx, false, &mut initialized);
        assert!(!ctx.style().visuals.dark_mode);
        sync_theme(&ctx, true, &mut initialized);
        assert!(
            ctx.style().visuals.dark_mode,
            "switching to dark must update the whole app style, not only the sidebar"
        );
        assert_eq!(
            ctx.style().visuals.panel_fill,
            theme::style(&ctx, true).visuals.panel_fill
        );
        sync_theme(&ctx, false, &mut initialized);
        assert!(!ctx.style().visuals.dark_mode);
    }

    #[test]
    fn concurrency_input_accepts_only_one_to_eight() {
        for value in 1..=8 {
            assert_eq!(parse_concurrency_input(&value.to_string()), Some(value));
        }
        for invalid in ["", " ", "0", "9", "10", "a", "-1", "4.0"] {
            assert_eq!(parse_concurrency_input(invalid), None, "{invalid:?}");
        }
    }

    #[test]
    fn chunk_thread_options_offer_six_choices() {
        assert_eq!(CHUNK_THREAD_OPTIONS, [1, 2, 4, 8, 16, 32]);
    }

    fn concurrency_combo_harness(
        ctx: &egui::Context,
        value: &mut usize,
        events: Vec<egui::Event>,
    ) -> egui::FullOutput {
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(320.0, 360.0));
        ctx.run(
            egui::RawInput {
                screen_rect: Some(screen),
                events,
                ..Default::default()
            },
            |ctx| {
                egui::CentralPanel::default().show(ctx, |ui| {
                    let rect =
                        egui::Rect::from_min_size(egui::pos2(20.0, 20.0), egui::vec2(200.0, 42.0));
                    ui.scope_builder(egui::UiBuilder::new().max_rect(rect), |ui| {
                        let _ = settings_concurrency_combo(ui, value);
                    });
                });
            },
        )
    }

    #[test]
    fn concurrency_combo_lists_one_to_eight_and_selects_clicked_value() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut value = 4usize;
        concurrency_combo_harness(&ctx, &mut value, Vec::new());
        let arrow = egui::pos2(20.0 + 200.0 - 16.0, 20.0 + 21.0);
        for events in pointer_click_events(arrow) {
            concurrency_combo_harness(&ctx, &mut value, events);
        }
        let opened = concurrency_combo_harness(&ctx, &mut value, Vec::new());
        for option in 1..=8 {
            assert!(
                text_center(&opened, &option.to_string()).is_some(),
                "dropdown should list {option}"
            );
        }
        let eight = text_center(&opened, "8").expect("dropdown should list 8");
        for events in pointer_click_events(eight) {
            concurrency_combo_harness(&ctx, &mut value, events);
        }
        assert_eq!(value, 8);
    }

    #[test]
    fn concurrency_combo_accepts_typed_value_after_focus() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut value = 4usize;
        concurrency_combo_harness(&ctx, &mut value, Vec::new());
        let edit = egui::pos2(100.0, 41.0);
        for events in pointer_click_events(edit) {
            concurrency_combo_harness(&ctx, &mut value, events);
        }
        concurrency_combo_harness(&ctx, &mut value, vec![egui::Event::Text("6".into())]);
        assert_eq!(value, 6);
    }

    #[test]
    fn settings_cards_keep_one_width_and_do_not_overflow() {
        for width in [1100.0_f32, 700.0] {
            let ctx = egui::Context::default();
            ctx.set_style(crate::theme::style(&ctx, false));
            let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(width, 900.0));
            let mut directory = "D:\\ksn\\Downloads".to_owned();
            let mut priority = 0usize;
            let mut hf_mirror = false;
            let mut concurrency = 4usize;
            let mut chunk_threads = 4usize;
            let mut secret = String::new();
            let mut revealed = false;
            let mut dark = false;
            let mut rights = Vec::new();
            for _ in 0..6 {
                let output = ctx.run(
                    egui::RawInput {
                        screen_rect: Some(screen),
                        ..Default::default()
                    },
                    |ctx| {
                        egui::CentralPanel::default()
                            .frame(
                                egui::Frame::central_panel(&ctx.style()).inner_margin(24),
                            )
                            .show(ctx, |ui| {
                                egui::ScrollArea::vertical()
                                    .id_salt("settings_content")
                                    .auto_shrink([false, true])
                                    .max_height(ui.available_height() - 48.0)
                                    .show(ui, |ui| {
                                        settings_card(
                                            ui,
                                            "文件保存与来源",
                                            "设置模型文件默认保存位置，并选择 Hugging Face 官方站点或镜像。",
                                            |ui| {
                                                settings_path_input(
                                                    ui,
                                                    "默认保存目录",
                                                    &mut directory,
                                                    "选择目录…",
                                                    true,
                                                );
                                                ui.add_space(12.0);
                                                ui.horizontal(|ui| {
                                                    ui.allocate_ui_with_layout(
                                                        egui::vec2(142.0, 38.0),
                                                        egui::Layout::left_to_right(
                                                            egui::Align::Center,
                                                        ),
                                                        |ui| {
                                                            ui.set_min_width(142.0);
                                                            ui.label(
                                                                egui::RichText::new(
                                                                    "Hugging Face 下载源",
                                                                )
                                                                .strong(),
                                                            );
                                                        },
                                                    );
                                                    egui::ComboBox::from_id_salt(
                                                        "settings_hf_source",
                                                    )
                                                    .selected_text("Hugging Face 官网")
                                                    .show_ui(ui, |ui| {
                                                        ui.selectable_value(
                                                            &mut hf_mirror,
                                                            false,
                                                            "Hugging Face 官网",
                                                        );
                                                    });
                                                });
                                                settings_search_priority(ui, &mut priority);
                                            },
                                        );
                                        ui.add_space(12.0);
                                        settings_card(
                                            ui,
                                            "下载并发",
                                            "平衡下载速度与电脑响应。大文件可分块并行传输。",
                                            |ui| {
                                                ui.columns(2, |columns| {
                                                    columns[0].label(
                                                        egui::RichText::new("同时下载文件数")
                                                            .strong(),
                                                    );
                                                    let _ = settings_concurrency_combo(
                                                        &mut columns[0],
                                                        &mut concurrency,
                                                    );
                                                    columns[1].label(
                                                        egui::RichText::new("单文件分块线程数")
                                                            .strong(),
                                                    );
                                                    settings_chunk_threads_combo(
                                                        &mut columns[1],
                                                        &mut chunk_threads,
                                                    );
                                                });
                                            },
                                        );
                                        ui.add_space(12.0);
                                        settings_card(
                                            ui,
                                            "访问凭据",
                                            "凭据以 Windows 当前用户加密后保存在本机。",
                                            |ui| {
                                                ui.columns(2, |columns| {
                                                    columns[0].label(
                                                        egui::RichText::new("Hugging Face Token")
                                                            .strong(),
                                                    );
                                                    let _ = credential_input(
                                                        &mut columns[0],
                                                        &mut secret,
                                                        &mut revealed,
                                                        "hf_token",
                                                    );
                                                    columns[1].label(
                                                        egui::RichText::new(
                                                            "ModelScope Access Token",
                                                        )
                                                        .strong(),
                                                    );
                                                    let _ = credential_input(
                                                        &mut columns[1],
                                                        &mut secret,
                                                        &mut revealed,
                                                        "modelscope_token",
                                                    );
                                                });
                                                ui.label("Civitai API Key");
                                                let _ = credential_input(
                                                    ui,
                                                    &mut secret,
                                                    &mut revealed,
                                                    "civitai_token",
                                                );
                                            },
                                        );
                                        ui.add_space(12.0);
                                        settings_card(
                                            ui,
                                            "界面外观",
                                            "切换应用的浅色或深色主题。",
                                            |ui| {
                                                theme_setting_row(ui, &mut dark);
                                            },
                                        );
                                    });
                            });
                    },
                );
                let rects = card_border_rects(&output);
                assert_eq!(
                    rects.len(),
                    4,
                    "expected four settings cards at width {width}"
                );
                let first = rects[0];
                for rect in &rects {
                    assert!(
                        (rect.left() - first.left()).abs() < 0.5,
                        "cards must share a left edge at width {width}: {rects:?}"
                    );
                    assert!(
                        (rect.right() - first.right()).abs() < 0.5,
                        "cards must share one right edge at width {width}: {rects:?}"
                    );
                    assert!(
                        rect.right() <= width - 24.0 + 0.6,
                        "card overflows the panel at width {width}: right {}",
                        rect.right()
                    );
                }
                rights.push(first.right());
            }
            assert!(
                rights
                    .windows(2)
                    .all(|pair| (pair[0] - pair[1]).abs() < 0.5),
                "cards must not drift wider across frames at width {width}: {rights:?}"
            );
            assert!(
                (rights[0] - (width - 24.0)).abs() <= 1.0,
                "cards should end at the panel edge at width {width}: {rights:?}"
            );
        }
    }

    fn text_center(output: &egui::FullOutput, text: &str) -> Option<egui::Pos2> {
        output.shapes.iter().find_map(|clipped| {
            if let egui::epaint::Shape::Text(shape) = &clipped.shape {
                (shape.galley.text() == text).then(|| shape.pos + shape.galley.size() / 2.0)
            } else {
                None
            }
        })
    }

    fn rendered_text(output: &egui::FullOutput) -> String {
        output
            .shapes
            .iter()
            .filter_map(|clipped| match &clipped.shape {
                egui::epaint::Shape::Text(shape) => Some(shape.galley.text().to_owned()),
                _ => None,
            })
            .collect::<Vec<_>>()
            .join("\n")
    }

    fn pointer_click_events(pos: egui::Pos2) -> Vec<Vec<egui::Event>> {
        let button = |pressed| egui::Event::PointerButton {
            pos,
            button: egui::PointerButton::Primary,
            pressed,
            modifiers: egui::Modifiers::default(),
        };
        vec![
            vec![egui::Event::PointerMoved(pos)],
            vec![button(true)],
            vec![button(false)],
        ]
    }

    #[test]
    fn installed_plugin_uninstall_button_opens_confirmation_instead_of_uninstalling() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let path = std::path::PathBuf::from("demo-plugin");
        let list = vec![plugins::Plugin {
            name: "demo-plugin".into(),
            path: path.clone(),
            modified: Some(std::time::UNIX_EPOCH),
            git: true,
            requirements: Vec::new(),
        }];
        let mut sort = InstalledSort {
            column: PluginSortColumn::Name,
            descending: false,
        };
        let mut widths = [340.0_f32, 190.0, 480.0];
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(1200.0, 600.0));
        let mut run = |events: Vec<egui::Event>| -> (egui::FullOutput, InstalledTableAction) {
            let mut action = InstalledTableAction::None;
            let output = ctx.run(
                egui::RawInput {
                    screen_rect: Some(screen),
                    events,
                    ..Default::default()
                },
                |ctx| {
                    egui::CentralPanel::default().show(ctx, |ui| {
                        action = installed_plugins_table(ui, &list, &mut sort, &mut widths, false);
                    });
                },
            );
            (output, action)
        };
        let (output, _) = run(Vec::new());
        let button = text_center(&output, "卸载").expect("uninstall button rendered");
        let mut action = None;
        for events in pointer_click_events(button) {
            action = Some(run(events).1);
        }
        assert!(
            matches!(action, Some(InstalledTableAction::RequestUninstall(ref p)) if *p == path),
            "clicking uninstall should only request confirmation"
        );
        let (output, _) = run(Vec::new());
        let text = rendered_text(&output);
        assert!(!text.contains("确认卸载"), "no inline confirmation row");
        assert!(!text.contains("将永久删除"), "warning belongs in the modal");
    }

    #[test]
    fn uninstall_confirmation_modal_renders_details_and_returns_choice() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(900.0, 600.0));
        let run =
            |events: Vec<egui::Event>, busy: bool| -> (egui::FullOutput, UninstallDialogChoice) {
                let mut choice = UninstallDialogChoice::None;
                let output = ctx.run(
                    egui::RawInput {
                        screen_rect: Some(screen),
                        events,
                        ..Default::default()
                    },
                    |ctx| {
                        choice = uninstall_confirm_modal(ctx, "demo-plugin", busy);
                    },
                );
                (output, choice)
            };
        let _ = run(Vec::new(), false);
        let (output, choice) = run(Vec::new(), false);
        assert_eq!(choice, UninstallDialogChoice::None);
        let text = rendered_text(&output);
        assert!(text.contains("卸载插件？"), "modal heading shown: {text}");
        assert!(text.contains("demo-plugin"), "plugin name shown");
        assert!(
            text.contains("将永久删除此插件目录及其中的文件。"),
            "warning shown"
        );
        let cancel = text_center(&output, "取消").expect("cancel button rendered");
        let confirm = text_center(&output, "确认卸载").expect("confirm button rendered");

        let click = |pos: egui::Pos2, busy: bool| -> UninstallDialogChoice {
            let mut last = run(Vec::new(), busy).1;
            for events in pointer_click_events(pos) {
                last = run(events, busy).1;
            }
            last
        };
        assert_eq!(
            click(confirm, true),
            UninstallDialogChoice::None,
            "confirm is disabled while a plugin operation is running"
        );
        assert_eq!(click(cancel, false), UninstallDialogChoice::Cancel);
        assert_eq!(click(confirm, false), UninstallDialogChoice::Confirm);
    }

    #[test]
    fn installed_plugin_table_aligns_columns_without_zebra_stripes() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let plugin = |name: &str, requirements: bool| plugins::Plugin {
            name: name.into(),
            path: std::path::PathBuf::from(name),
            modified: Some(std::time::UNIX_EPOCH),
            git: true,
            requirements: if requirements {
                vec![std::path::PathBuf::from("requirements.txt")]
            } else {
                Vec::new()
            },
        };
        let list = vec![
            plugin("short", false),
            plugin(
                "a-very-long-plugin-name-that-should-not-expand-the-column",
                true,
            ),
        ];
        let mut sort = InstalledSort {
            column: PluginSortColumn::Name,
            descending: false,
        };
        let mut widths = [340.0_f32, 190.0, 480.0];
        let output = ctx.run(
            egui::RawInput {
                screen_rect: Some(egui::Rect::from_min_size(
                    egui::Pos2::ZERO,
                    egui::vec2(1200.0, 500.0),
                )),
                ..Default::default()
            },
            |ctx| {
                egui::CentralPanel::default().show(ctx, |ui| {
                    let action = installed_plugins_table(ui, &list, &mut sort, &mut widths, false);
                    assert!(matches!(action, InstalledTableAction::None));
                });
            },
        );

        let stripe = crate::theme::table_stripe(false);
        assert!(
            !output.shapes.iter().any(|clipped| matches!(
                &clipped.shape,
                egui::epaint::Shape::Rect(rect) if rect.fill == stripe
            )),
            "installed plugin rows should share one background instead of zebra stripes"
        );

        let mut header = Vec::new();
        let mut body = Vec::new();
        for clipped in &output.shapes {
            if let egui::epaint::Shape::Rect(rect) = &clipped.shape {
                if rect.fill == crate::theme::table_header(false) && rect.stroke.width == 0.0 {
                    header.push(rect.rect);
                } else if (rect.stroke.width - INSTALLED_CELL_STROKE).abs() < 0.01
                    && rect.fill == egui::Color32::TRANSPARENT
                {
                    body.push(rect.rect);
                }
            }
        }
        assert_eq!(header.len(), 3, "three header cells should render");
        for cell in &header {
            assert!(
                (cell.height() - INSTALLED_HEADER_HEIGHT).abs() < 0.6,
                "header background should fill the full header cell height: {cell:?}"
            );
        }
        assert_eq!(body.len(), 3 * list.len(), "one cell per column per row");
        header.sort_by(|a, b| a.left().total_cmp(&b.left()));
        body.sort_by(|a, b| {
            a.top()
                .total_cmp(&b.top())
                .then(a.left().total_cmp(&b.left()))
        });

        for pair in header.windows(2) {
            assert!(
                (pair[0].right() - pair[1].left()).abs() < 0.6,
                "header cells should touch without gaps: {header:?}"
            );
        }
        let total = widths.iter().sum::<f32>();
        assert!(
            ((header[2].right() - header[0].left()) - total).abs() < 0.6,
            "header width should match the column widths: {header:?}"
        );
        for row in body.chunks(3) {
            for (column, cell) in row.iter().enumerate() {
                assert!(
                    (cell.left() - header[column].left()).abs() < 0.6
                        && (cell.right() - header[column].right()).abs() < 0.6,
                    "body cell should align with its header: cell {cell:?}, header {:?}",
                    header[column]
                );
            }
        }
    }

    #[test]
    fn installed_widths_round_to_saved_setting_values() {
        assert_eq!(
            installed_widths_setting([340.4, 190.6, 479.5]),
            [340, 191, 480]
        );
        assert_eq!(
            installed_widths_setting([10.0, 500.0, 1400.0]),
            [64, 500, 1000]
        );
    }
}
