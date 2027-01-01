use eframe::egui;

pub mod credentials;
pub mod download;
pub mod plugins;
pub mod search;
mod search_ui;
pub mod settings;
mod theme;
mod update;
pub mod window;
mod workflow;

pub const ICON_PNG: &[u8] = include_bytes!("../aiji.png");

/// 部分 CDN（如魔塔 LFS）会拒绝 reqwest 的默认 UA，统一使用常见浏览器标识。
pub(crate) const USER_AGENT: &str = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/126.0.0.0 Safari/537.36";

/// 在指定矩形内渲染单行输入框，整个矩形都是可点击区域。
///
/// egui 的 `TextEdit` 用 `pointer_pos - rect.min` 把点击位置映射到文字光标，
/// 若控件矩形比文字行高（例如 38px 的输入框），`vertical_align(Center)` 只改变
/// 绘制位置而不修正光标映射：点在文字下半部分时指针落到文字行之外，egui 会
/// 直接把光标判到行首或行尾。这里把上下留白放进 `TextEdit` 的 margin，让内部
/// 文字区域恰好等于一行文字的高度，命中区域仍是整个输入框。
pub(crate) fn singleline_text_field(
    ui: &mut egui::Ui,
    id_salt: impl std::hash::Hash,
    rect: egui::Rect,
    horizontal_padding: i8,
    edit: egui::TextEdit<'_>,
) -> egui::Response {
    let font_id = egui::TextStyle::Body.resolve(ui.style());
    let row_height = ui.fonts(|fonts| fonts.row_height(&font_id));
    let vertical_padding = ((rect.height() - row_height) * 0.5).max(0.0).round() as i8;
    let mut child = ui.new_child(
        egui::UiBuilder::new()
            .id_salt(id_salt)
            .max_rect(rect)
            .layout(egui::Layout::left_to_right(egui::Align::Center)),
    );
    child.add_sized(
        rect.size(),
        edit.margin(egui::Margin::symmetric(
            horizontal_padding,
            vertical_padding,
        ))
        .vertical_align(egui::Align::Center),
    )
}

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

/// 与设计稿一致的设置页按钮：34px 高、圆角 8，可选图标与主按钮样式。
fn settings_button(
    ui: &mut egui::Ui,
    label: &str,
    icon: Option<crate::download::Icon>,
    primary: bool,
    enabled: bool,
    min_width: f32,
) -> egui::Response {
    use egui::{Align2, CursorIcon, FontId, Rect, Sense, Stroke, StrokeKind, Vec2};
    let dark = ui.visuals().dark_mode;
    let height = 34.0;
    let pad_x = 12.0;
    let gap = 6.0;
    let icon_size = 14.0;
    let font = FontId::proportional(13.0);
    let measure = ui
        .painter()
        .layout_no_wrap(label.to_owned(), font.clone(), theme::text(dark))
        .size()
        .x;
    let width = (pad_x * 2.0 + measure + icon.map_or(0.0, |_| icon_size + gap)).max(min_width);
    let sense = if enabled {
        Sense::click()
    } else {
        Sense::hover()
    };
    let (rect, response) = ui.allocate_exact_size(Vec2::new(width, height), sense);
    let response = if enabled {
        response.on_hover_cursor(CursorIcon::PointingHand)
    } else {
        response
    };
    if !ui.is_rect_visible(rect) {
        return response;
    }
    let hovered = enabled && response.hovered();
    let fg = if primary {
        if enabled {
            egui::Color32::WHITE
        } else {
            egui::Color32::from_rgba_unmultiplied(255, 255, 255, 150)
        }
    } else if !enabled {
        theme::text3(dark).gamma_multiply(0.8)
    } else {
        theme::text(dark)
    };
    if primary {
        let accent = theme::accent_for(dark);
        let fill = if !enabled {
            theme::accent_soft(dark)
        } else if hovered {
            accent.gamma_multiply(1.08)
        } else {
            accent
        };
        ui.painter().rect_filled(rect, 8.0, fill);
    } else {
        let bg = if !enabled || hovered {
            theme::surface2(dark)
        } else {
            theme::surface(dark)
        };
        let border = if !enabled {
            theme::border(dark)
        } else {
            theme::border_strong(dark)
        };
        ui.painter().rect_filled(rect, 8.0, bg);
        ui.painter()
            .rect_stroke(rect, 8.0, Stroke::new(1.0_f32, border), StrokeKind::Inside);
    }
    let content_width = pad_x * 2.0 + measure + icon.map_or(0.0, |_| icon_size + gap);
    let mut x = rect.center().x - content_width / 2.0 + pad_x;
    if let Some(icon) = icon {
        let icon_rect = Rect::from_min_size(
            egui::pos2(x, rect.center().y - icon_size / 2.0),
            Vec2::splat(icon_size),
        );
        crate::download::paint_icon(ui.painter(), icon_rect, icon, fg);
        x += icon_size + gap;
    }
    ui.painter().text(
        egui::pos2(x, rect.center().y),
        Align2::LEFT_CENTER,
        label,
        font,
        fg,
    );
    response
}

/// 表单项：标签在上、控件在下（与设计稿的 form-row 一致）。
fn settings_form_row<R>(
    ui: &mut egui::Ui,
    label: &str,
    add_contents: impl FnOnce(&mut egui::Ui) -> R,
) -> R {
    let dark = ui.visuals().dark_mode;
    let previous = ui.spacing().item_spacing.y;
    ui.spacing_mut().item_spacing.y = 5.0;
    ui.label(
        egui::RichText::new(label)
            .size(12.5)
            .strong()
            .color(theme::text2(dark)),
    );
    let result = add_contents(ui);
    ui.spacing_mut().item_spacing.y = previous;
    result
}

/// 全宽下拉框，高度与设计稿 34px 输入框一致。
fn settings_select(
    ui: &mut egui::Ui,
    id_salt: &str,
    selected_text: &str,
    enabled: bool,
    add_contents: impl FnOnce(&mut egui::Ui),
) {
    let dark = ui.visuals().dark_mode;
    let width = ui.available_width();
    ui.scope(|ui| {
        ui.add_enabled_ui(enabled, |ui| {
            ui.spacing_mut().interact_size.y = 34.0;
            egui::ComboBox::from_id_salt(id_salt)
                .width(width)
                .selected_text(
                    egui::RichText::new(selected_text)
                        .size(13.0)
                        .color(theme::text(dark)),
                )
                .show_ui(ui, add_contents);
        });
    });
}

/// 34px 高的单行输入框，保留整框点击命中并让光标定位与文字对齐。
fn settings_text_input(
    ui: &mut egui::Ui,
    id_salt: impl std::hash::Hash,
    value: &mut String,
    placeholder: &str,
    width: f32,
) -> bool {
    let dark = ui.visuals().dark_mode;
    let (rect, _) = ui.allocate_exact_size(egui::vec2(width, 34.0), egui::Sense::hover());
    singleline_text_field(
        ui,
        id_salt,
        rect,
        9,
        egui::TextEdit::singleline(value)
            .hint_text(egui::RichText::new(placeholder).color(theme::text3(dark)))
            .text_color(theme::text(dark)),
    )
    .changed()
}

/// 两栏表单项，窄宽度时改为上下堆叠。
fn settings_form_grid_2(
    ui: &mut egui::Ui,
    left: impl FnOnce(&mut egui::Ui),
    right: impl FnOnce(&mut egui::Ui),
) {
    if ui.available_width() < 300.0 {
        left(ui);
        ui.add_space(4.0);
        right(ui);
    } else {
        ui.scope(|ui| {
            ui.spacing_mut().item_spacing.x = 12.0;
            ui.columns(2, |columns| {
                left(&mut columns[0]);
                right(&mut columns[1]);
            });
        });
    }
}

/// 开关行：左侧标题与说明，右侧滑动开关。
fn settings_switch_row(ui: &mut egui::Ui, label: &str, hint: &str, value: &mut bool) -> bool {
    use egui::{CursorIcon, Stroke, StrokeKind};
    let dark = ui.visuals().dark_mode;
    let mut changed = false;
    let width = ui.available_width();
    let switch_width = 36.0;
    let gap = 14.0;
    let text_width = (width - switch_width - gap).max(80.0);
    ui.horizontal(|ui| {
        ui.spacing_mut().item_spacing.x = gap;
        ui.allocate_ui_with_layout(
            egui::vec2(text_width, 38.0),
            egui::Layout::top_down(egui::Align::Min),
            |ui| {
                // 固定文字区宽度，避免内容较短时开关跟着左移，保证开关贴齐卡片右侧。
                ui.set_min_width(text_width);
                ui.spacing_mut().item_spacing.y = 1.0;
                ui.label(
                    egui::RichText::new(label)
                        .size(12.5)
                        .strong()
                        .color(theme::text(dark)),
                );
                ui.label(
                    egui::RichText::new(hint)
                        .size(11.5)
                        .color(theme::text3(dark)),
                );
            },
        );
        let (rect, response) =
            ui.allocate_exact_size(egui::vec2(switch_width, 20.0), egui::Sense::click());
        if response.hovered() {
            ui.ctx().set_cursor_icon(CursorIcon::PointingHand);
        }
        let on = *value;
        let accent = theme::accent_for(dark);
        let track = if on { accent } else { theme::surface3(dark) };
        let border = if on {
            accent
        } else {
            theme::border_strong(dark)
        };
        ui.painter().rect(
            rect,
            10.0,
            track,
            Stroke::new(1.0_f32, border),
            StrokeKind::Inside,
        );
        let knob_x = if on {
            rect.right() - 10.0
        } else {
            rect.left() + 10.0
        };
        let knob_color = if on {
            egui::Color32::WHITE
        } else {
            theme::text2(dark)
        };
        ui.painter()
            .circle_filled(egui::pos2(knob_x, rect.center().y), 7.0, knob_color);
        if response.clicked() {
            *value = !*value;
            changed = true;
        }
    });
    changed
}

/// 设置页的平台多选胶囊：带复选框勾选标记（与设计稿的 check-chip 一致）。
fn settings_check_chip(ui: &mut egui::Ui, label: &str, selected: &mut bool) {
    use egui::{Sense, Stroke, StrokeKind};
    let dark = ui.visuals().dark_mode;
    let fill = if *selected {
        theme::accent_soft(dark)
    } else {
        theme::surface2(dark)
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
        .corner_radius(999.0)
        .inner_margin(egui::Margin::symmetric(10, 5))
        .show(ui, |ui| {
            ui.spacing_mut().item_spacing.x = 6.0;
            ui.horizontal(|ui| {
                let (box_rect, _) = ui.allocate_exact_size(egui::vec2(13.0, 13.0), Sense::hover());
                if *selected {
                    ui.painter()
                        .rect_filled(box_rect, 3.0, theme::accent_for(dark));
                    ui.painter().add(egui::Shape::line(
                        vec![
                            egui::pos2(box_rect.left() + 3.0, box_rect.center().y),
                            egui::pos2(box_rect.left() + 5.5, box_rect.bottom() - 3.5),
                            egui::pos2(box_rect.right() - 2.5, box_rect.top() + 3.5),
                        ],
                        Stroke::new(1.5_f32, egui::Color32::WHITE),
                    ));
                } else {
                    ui.painter()
                        .rect_filled(box_rect, 3.0, theme::input_bg(dark));
                    ui.painter().rect_stroke(
                        box_rect,
                        3.0,
                        Stroke::new(1.0_f32, theme::border_strong(dark)),
                        StrokeKind::Inside,
                    );
                }
                ui.label(egui::RichText::new(label).size(12.0).color(text_color));
            });
        })
        .response
        .interact(Sense::click());
    if response.hovered() {
        ui.ctx().set_cursor_icon(egui::CursorIcon::PointingHand);
    }
    if response.clicked() {
        *selected = !*selected;
    }
}

/// 凭据状态胶囊：与设计稿一致的短文案与配色。
fn credential_status_chip(ui: &mut egui::Ui, status: credentials::CredentialStatus) {
    let dark = ui.visuals().dark_mode;
    let (text, fg, bg) = match status {
        credentials::CredentialStatus::NotSet => {
            ("未设置", theme::text3(dark), theme::surface3(dark))
        }
        credentials::CredentialStatus::Checking => {
            ("验证中…", theme::accent_for(dark), theme::accent_soft(dark))
        }
        credentials::CredentialStatus::NeedsValidation => (
            "已修改 · 未保存",
            theme::warning(dark),
            theme::warning_soft(dark),
        ),
        credentials::CredentialStatus::Valid => {
            ("有效", theme::success(dark), theme::success_soft(dark))
        }
        credentials::CredentialStatus::Invalid => {
            ("无效", theme::danger(dark), theme::danger_soft(dark))
        }
        credentials::CredentialStatus::Unavailable => {
            ("暂时无法验证", theme::text3(dark), theme::surface3(dark))
        }
    };
    egui::Frame::new()
        .fill(bg)
        .corner_radius(999.0)
        .inner_margin(egui::Margin::symmetric(7, 1))
        .show(ui, |ui| {
            ui.label(egui::RichText::new(text).size(11.0).color(fg));
        });
}

fn credential_label_row(ui: &mut egui::Ui, label: &str, status: credentials::CredentialStatus) {
    let dark = ui.visuals().dark_mode;
    ui.horizontal(|ui| {
        ui.label(
            egui::RichText::new(label)
                .size(12.5)
                .strong()
                .color(theme::text2(dark)),
        );
        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
            credential_status_chip(ui, status);
        });
    });
}

/// 主题预览缩略图：浅色或深色迷你窗口。
fn paint_theme_swatch(
    painter: &egui::Painter,
    rect: egui::Rect,
    dark_swatch: bool,
    border: egui::Color32,
) {
    use egui::{pos2, Color32, Stroke, StrokeKind};
    let background = if dark_swatch {
        Color32::from_rgb(15, 22, 35)
    } else {
        Color32::from_rgb(244, 246, 250)
    };
    let strip = if dark_swatch {
        Color32::from_rgb(8, 13, 21)
    } else {
        Color32::from_rgb(226, 232, 242)
    };
    painter.rect_filled(rect, 6.0, background);
    let strip_rect = egui::Rect::from_min_max(
        pos2(rect.left() + 1.0, rect.top() + 1.0),
        pos2(rect.left() + 11.0, rect.bottom() - 1.0),
    );
    painter.rect_filled(strip_rect, 3.0, strip);
    let accent = Color32::from_rgb(76, 141, 255);
    let line = egui::Rect::from_min_size(
        pos2(rect.right() - 6.0 - 18.0, rect.top() + 7.0),
        egui::vec2(18.0, 4.0),
    );
    painter.rect_filled(line, 2.0, accent);
    let line2 = egui::Rect::from_min_size(
        pos2(rect.right() - 6.0 - 18.0, rect.top() + 14.0),
        egui::vec2(18.0, 3.0),
    );
    painter.rect_filled(
        line2,
        1.5,
        Color32::from_rgba_unmultiplied(255, 255, 255, 72),
    );
    painter.rect_stroke(rect, 6.0, Stroke::new(1.0_f32, border), StrokeKind::Inside);
}

fn theme_option_card(
    ui: &mut egui::Ui,
    label: &str,
    dark_swatch: bool,
    selected: bool,
    width: f32,
) -> egui::Response {
    use egui::{Align2, CursorIcon, FontId, Stroke, StrokeKind};
    let dark = ui.visuals().dark_mode;
    let (rect, response) = ui.allocate_exact_size(egui::vec2(width, 48.0), egui::Sense::click());
    let response = response.on_hover_cursor(CursorIcon::PointingHand);
    if !ui.is_rect_visible(rect) {
        return response;
    }
    let hovered = response.hovered();
    let fill = if selected {
        theme::accent_soft(dark)
    } else {
        theme::surface2(dark)
    };
    let border = if selected {
        theme::accent_border(dark)
    } else if hovered {
        theme::border_strong(dark)
    } else {
        theme::border(dark)
    };
    ui.painter().rect_filled(rect, 8.0, fill);
    ui.painter().rect_stroke(
        rect,
        8.0,
        Stroke::new(if selected { 1.5_f32 } else { 1.0_f32 }, border),
        StrokeKind::Inside,
    );
    let swatch = egui::Rect::from_min_size(
        egui::pos2(rect.left() + 11.0, rect.center().y - 14.0),
        egui::vec2(44.0, 28.0),
    );
    paint_theme_swatch(
        ui.painter(),
        swatch,
        dark_swatch,
        theme::border_strong(dark),
    );
    let text_color = if selected {
        theme::text(dark)
    } else {
        theme::text2(dark)
    };
    ui.painter().text(
        egui::pos2(swatch.right() + 10.0, rect.center().y),
        Align2::LEFT_CENTER,
        label,
        FontId::proportional(12.5),
        text_color,
    );
    response
}

fn theme_setting_row(ui: &mut egui::Ui, dark: &mut bool) {
    let gap = 10.0;
    let width = ((ui.available_width() - gap) / 2.0).max(120.0);
    ui.horizontal(|ui| {
        ui.spacing_mut().item_spacing.x = gap;
        if theme_option_card(ui, "亮色", false, !*dark, width).clicked() {
            *dark = false;
        }
        if theme_option_card(ui, "暗色", true, *dark, width).clicked() {
            *dark = true;
        }
    });
}

fn credential_input(
    ui: &mut egui::Ui,
    value: &mut String,
    revealed: &mut bool,
    placeholder: &str,
    id: impl std::hash::Hash,
) -> bool {
    use egui::{Sense, Stroke};
    let dark = ui.visuals().dark_mode;
    let width = ui.available_width();
    let frame = egui::Frame::new()
        .fill(theme::input_bg(dark))
        .stroke(egui::Stroke::new(1.0_f32, theme::border_strong(dark)))
        .corner_radius(8.0)
        .inner_margin(egui::Margin::symmetric(9, 1))
        .show(ui, |ui| {
            ui.set_width((width - 20.0).max(120.0));
            ui.horizontal(|ui| {
                ui.spacing_mut().item_spacing.x = 2.0;
                let field_width = (ui.available_width() - 34.0).max(80.0);
                let (edit_rect, _) =
                    ui.allocate_exact_size(egui::vec2(field_width, 32.0), Sense::hover());
                let changed = singleline_text_field(
                    ui,
                    id,
                    edit_rect,
                    2,
                    egui::TextEdit::singleline(value)
                        .password(!*revealed)
                        .frame(false)
                        .hint_text(egui::RichText::new(placeholder).color(theme::text3(dark)))
                        .text_color(theme::text(dark)),
                )
                .changed();
                let (eye, response) =
                    ui.allocate_exact_size(egui::vec2(32.0, 32.0), Sense::click());
                if response.hovered() || response.has_focus() {
                    ui.painter()
                        .rect_filled(eye.shrink(3.0), 5.0, theme::surface2(dark));
                }
                let color = if response.hovered() {
                    theme::accent_for(dark)
                } else {
                    theme::text3(dark)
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

/// 路径输入行：标签在下拉选择器上方，输入框与选择按钮同一行。
fn settings_path_input(
    ui: &mut egui::Ui,
    label: &str,
    value: &mut String,
    placeholder: &str,
    button: &str,
    button_enabled: bool,
) -> bool {
    let gap = 6.0;
    let button_width = 112.0;
    let field_width = (ui.available_width() - button_width - gap).max(80.0);
    settings_form_row(ui, label, |ui| {
        let mut clicked = false;
        ui.horizontal(|ui| {
            ui.spacing_mut().item_spacing.x = gap;
            let _ = settings_text_input(ui, "settings_path_input", value, placeholder, field_width);
            clicked = settings_button(
                ui,
                button,
                Some(crate::download::Icon::Folder),
                false,
                button_enabled,
                button_width,
            )
            .clicked();
        });
        clicked
    })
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

/// 同时活动任务数：下拉列表逐个列出 1 到 8（显示为 N 个任务），也可以点击文字直接输入数字。
fn settings_concurrency_combo(ui: &mut egui::Ui, value: &mut usize) -> bool {
    use egui::{Align2, CursorIcon, FontId, Rect, Sense, Stroke, StrokeKind};
    let dark = ui.visuals().dark_mode;
    let width = ui.available_width().max(80.0);
    let height = 34.0;
    let popup_id = ui.make_persistent_id("settings_concurrency_popup");
    let editing_id = popup_id.with("editing");
    let buffer_id = popup_id.with("edit_buffer");
    let text_id = popup_id.with("text");
    let open = ui.memory(|m| m.is_popup_open(popup_id));
    let mut editing = ui
        .memory(|m| m.data.get_temp::<bool>(editing_id))
        .unwrap_or(false);
    let (rect, _) = ui.allocate_exact_size(egui::vec2(width, height), Sense::hover());
    let arrow_width = 30.0;
    let arrow_rect = Rect::from_min_max(egui::pos2(rect.max.x - arrow_width, rect.min.y), rect.max);
    let edit_rect = Rect::from_min_max(rect.min, egui::pos2(arrow_rect.min.x, rect.max.y));
    let arrow_response = ui.interact(arrow_rect, popup_id.with("arrow"), Sense::click());
    let field_response = if editing {
        None
    } else {
        Some(ui.interact(edit_rect, popup_id.with("field"), Sense::click()))
    };
    let hovered = arrow_response.hovered()
        || field_response
            .as_ref()
            .is_some_and(|response| response.hovered());
    if hovered || open {
        ui.ctx().set_cursor_icon(CursorIcon::PointingHand);
    }
    let border = if open || editing {
        theme::accent_for(dark)
    } else {
        theme::border_strong(dark)
    };
    ui.painter().rect(
        rect,
        8.0,
        theme::input_bg(dark),
        Stroke::new(if open || editing { 1.5_f32 } else { 1.0_f32 }, border),
        StrokeKind::Inside,
    );
    let arrow_center = arrow_rect.center();
    ui.painter().add(egui::Shape::convex_polygon(
        vec![
            egui::pos2(arrow_center.x - 4.5, arrow_center.y - 2.5),
            egui::pos2(arrow_center.x + 4.5, arrow_center.y - 2.5),
            egui::pos2(arrow_center.x, arrow_center.y + 2.5),
        ],
        theme::text3(dark),
        Stroke::NONE,
    ));
    let mut changed = false;
    let mut request_focus = false;
    if let Some(field_response) = &field_response {
        if field_response.clicked() {
            editing = true;
            request_focus = true;
            ui.memory_mut(|m| {
                m.data.insert_temp(buffer_id, String::new());
            });
        }
    }
    if editing {
        let mut text = ui
            .memory(|m| m.data.get_temp::<String>(buffer_id))
            .unwrap_or_default();
        let field_rect = Rect::from_min_max(
            egui::pos2(edit_rect.left() + 1.0, edit_rect.top() + 2.0),
            egui::pos2(edit_rect.right() - 4.0, edit_rect.bottom() - 2.0),
        );
        let response = singleline_text_field(
            ui,
            "settings_concurrency_input",
            field_rect,
            8,
            egui::TextEdit::singleline(&mut text)
                .id(text_id)
                .frame(false)
                .hint_text(egui::RichText::new("1-8").color(theme::text3(dark)))
                .char_limit(1)
                .text_color(theme::text(dark)),
        );
        if request_focus {
            response.request_focus();
        }
        if response.changed() {
            if let Some(parsed) = parse_concurrency_input(&text) {
                if parsed != *value {
                    *value = parsed;
                    changed = true;
                }
            }
        }
        ui.memory_mut(|m| m.data.insert_temp(buffer_id, text));
        let enter = response.has_focus() && ui.input(|i| i.key_pressed(egui::Key::Enter));
        let escape = ui.input(|i| i.key_pressed(egui::Key::Escape));
        if escape || enter || response.lost_focus() {
            editing = false;
            response.surrender_focus();
            ui.memory_mut(|m| m.data.remove::<String>(buffer_id));
        }
    } else {
        ui.painter().text(
            egui::pos2(edit_rect.left() + 10.0, rect.center().y),
            Align2::LEFT_CENTER,
            format!("{} 个任务", *value),
            FontId::proportional(13.0),
            theme::text(dark),
        );
    }
    ui.memory_mut(|m| m.data.insert_temp(editing_id, editing));
    if arrow_response.clicked() {
        ui.memory_mut(|m| m.toggle_popup(popup_id));
    }
    let anchor = ui.interact(rect, popup_id.with("anchor"), Sense::hover());
    egui::popup::popup_below_widget(
        ui,
        popup_id,
        &anchor,
        egui::popup::PopupCloseBehavior::CloseOnClickOutside,
        |ui| {
            for option in 1..=8 {
                if ui
                    .selectable_label(*value == option, format!("{option} 个任务"))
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

/// 单文件分块线程数：仅提供 1、2、4、8、16、32 六档，显示为 N 线程。
fn settings_chunk_threads_combo(ui: &mut egui::Ui, value: &mut usize) {
    let width = ui.available_width().max(80.0);
    ui.scope(|ui| {
        ui.spacing_mut().interact_size.y = 34.0;
        egui::ComboBox::from_id_salt("settings_chunk_threads")
            .width(width)
            .selected_text(format!("{value} 线程"))
            .show_ui(ui, |ui| {
                for option in CHUNK_THREAD_OPTIONS {
                    ui.selectable_value(value, option, format!("{option} 线程"));
                }
            });
    });
}

fn settings_search_priority(ui: &mut egui::Ui, priority: &mut usize) {
    const PLATFORMS: [&str; 3] = ["Hugging Face", "魔塔", "Civitai"];
    let selected = PLATFORMS[(*priority).min(2)];
    settings_form_row(ui, "优先平台", |ui| {
        settings_select(ui, "settings_search_priority", selected, true, |ui| {
            for (index, label) in PLATFORMS.iter().enumerate() {
                ui.selectable_value(priority, index, *label);
            }
        });
    });
}

const SETTINGS_TWO_COLUMN_MIN_WIDTH: f32 = 900.0;
const SETTINGS_PROXY_PLACEHOLDER: &str = "http://127.0.0.1:7890";

/// 开启 Git 代理且代理地址为空时，填入本机常见代理占位地址。
fn ensure_git_proxy_default(settings: &mut settings::Settings) {
    if settings.git_proxy_enabled && settings.git_proxy.trim().is_empty() {
        settings.git_proxy = SETTINGS_PROXY_PLACEHOLDER.to_owned();
    }
}

#[derive(Default)]
struct SettingsPanelActions {
    save_credentials: bool,
    reverify_credentials: bool,
    choose_path: Option<settings::PathField>,
    open_log_directory: bool,
    view_recent_log: bool,
}

struct SettingsPanel<'a> {
    settings: &'a mut settings::Settings,
    credentials: &'a mut search::Credentials,
    credential_status: &'a mut [credentials::CredentialStatus; 3],
    show_credential: &'a mut [bool; 3],
    credential_message: &'a mut Option<String>,
    log_view: &'a mut Option<Result<String, String>>,
    can_choose_path: bool,
    actions: SettingsPanelActions,
}

/// 设置页主体：宽度足够时左右两列，否则单列堆叠。
fn settings_panel(ui: &mut egui::Ui, state: &mut SettingsPanel<'_>) -> SettingsPanelActions {
    if ui.available_width() >= SETTINGS_TWO_COLUMN_MIN_WIDTH {
        ui.scope(|ui| {
            ui.spacing_mut().item_spacing.y = 14.0;
            ui.columns(2, |columns| {
                settings_left_column(&mut columns[0], state);
                settings_right_column(&mut columns[1], state);
            });
        });
    } else {
        settings_left_column(ui, state);
        ui.add_space(14.0);
        settings_right_column(ui, state);
    }
    std::mem::take(&mut state.actions)
}

fn settings_left_column(ui: &mut egui::Ui, state: &mut SettingsPanel<'_>) {
    let can_choose = state.can_choose_path;
    settings_card(
        ui,
        "文件保存与来源",
        "设置模型文件默认保存位置，并选择 Hugging Face 官方站点或镜像。",
        |ui| {
            if settings_path_input(
                ui,
                "默认保存目录",
                &mut state.settings.directory,
                "",
                "选择目录…",
                can_choose,
            ) {
                state.actions.choose_path = Some(settings::PathField::Downloads);
            }
            ui.add_space(10.0);
            let selected = if state.settings.hf_mirror {
                "Hugging Face 镜像（hf-mirror.com）"
            } else {
                "Hugging Face 官网"
            };
            settings_form_row(ui, "Hugging Face 下载源", |ui| {
                settings_select(ui, "settings_hf_source", selected, true, |ui| {
                    ui.selectable_value(&mut state.settings.hf_mirror, false, "Hugging Face 官网");
                    ui.selectable_value(
                        &mut state.settings.hf_mirror,
                        true,
                        "Hugging Face 镜像（hf-mirror.com）",
                    );
                });
            });
        },
    );
    ui.add_space(14.0);
    settings_card(
        ui,
        "搜索平台",
        "选择参与搜索的平台，并设置结果优先级。",
        |ui| {
            settings_form_row(ui, "显示平台", |ui| {
                ui.horizontal_wrapped(|ui| {
                    ui.spacing_mut().item_spacing.x = 8.0;
                    ui.spacing_mut().item_spacing.y = 8.0;
                    settings_check_chip(ui, "Hugging Face", &mut state.settings.search_huggingface);
                    settings_check_chip(ui, "魔塔", &mut state.settings.search_modelscope);
                    settings_check_chip(ui, "Civitai", &mut state.settings.search_civitai);
                });
            });
            ui.add_space(10.0);
            settings_search_priority(ui, &mut state.settings.search_priority);
        },
    );
    ui.add_space(14.0);
    settings_card(
        ui,
        "ComfyUI 环境",
        "设置插件安装目录和用于依赖安装的 Python。",
        |ui| {
            if settings_path_input(
                ui,
                "ComfyUI 根目录",
                &mut state.settings.comfy_root,
                "例如 D:\\ComfyUI",
                "选择目录…",
                can_choose,
            ) {
                state.actions.choose_path = Some(settings::PathField::ComfyRoot);
            }
            ui.add_space(10.0);
            if settings_path_input(
                ui,
                "ComfyUI Python 路径",
                &mut state.settings.comfy_python,
                "例如 D:\\ComfyUI\\python_embeded\\python.exe",
                "选择文件…",
                can_choose,
            ) {
                state.actions.choose_path = Some(settings::PathField::Python);
            }
            ui.add_space(10.0);
            if settings_path_input(
                ui,
                "共享模型目录",
                &mut state.settings.extra_model_paths,
                "例如 E:\\AIDraw\\AIModels\\ComfyUIModels",
                "选择目录…",
                can_choose,
            ) {
                state.actions.choose_path = Some(settings::PathField::ExtraModels);
            }
            ui.add_space(8.0);
            settings_switch_row(
                ui,
                "自动安装 ComfyUI 依赖",
                "克隆成功后若存在 requirements.txt 自动执行 pip 安装",
                &mut state.settings.auto_install_comfy_dependencies,
            );
            ui.add_space(4.0);
            let proxy_toggled = settings_switch_row(
                ui,
                "Git 代理",
                "仅对插件 Git 子进程生效，不修改全局 git 配置",
                &mut state.settings.git_proxy_enabled,
            );
            if proxy_toggled {
                ensure_git_proxy_default(state.settings);
            }
            if state.settings.git_proxy_enabled {
                ui.add_space(8.0);
                settings_form_row(ui, "代理地址", |ui| {
                    let width = ui.available_width();
                    settings_text_input(
                        ui,
                        "settings_git_proxy_input",
                        &mut state.settings.git_proxy,
                        SETTINGS_PROXY_PLACEHOLDER,
                        width,
                    );
                });
            }
        },
    );
    ui.add_space(14.0);
    settings_card(
        ui,
        "下载并发",
        "控制同时下载的任务数量与单文件分块线程数。",
        |ui| {
            settings_form_grid_2(
                ui,
                |ui| {
                    settings_form_row(ui, "同时活动任务数", |ui| {
                        let _ = settings_concurrency_combo(ui, &mut state.settings.concurrency);
                    });
                },
                |ui| {
                    settings_form_row(ui, "单文件分块线程数", |ui| {
                        settings_chunk_threads_combo(ui, &mut state.settings.chunk_threads);
                    });
                },
            );
            ui.add_space(10.0);
            settings_form_row(
                ui,
                "单任务下载限速（KB/s，0 为不限速）",
                |ui| {
                    let width = ui.available_width();
                    ui.add_sized(
                        [width, 34.0],
                        egui::DragValue::new(&mut state.settings.speed_limit_kbps)
                            .speed(128.0)
                            .range(0..=settings::SPEED_LIMIT_MAX_KBPS)
                            .suffix(" KB/s")
                            .update_while_editing(false),
                    );
                },
            );
            ui.add_space(10.0);
            settings_switch_row(
                ui,
                "自动恢复未完成任务",
                "启动时自动继续上次退出时未完成的下载任务（断点续传）",
                &mut state.settings.auto_resume,
            );
            ui.add_space(4.0);
            settings_switch_row(
                ui,
                "镜像失败自动回退",
                "Hugging Face 镜像或官网失败时自动切换另一站点重试",
                &mut state.settings.mirror_fallback,
            );
            ui.add_space(4.0);
            settings_switch_row(
                ui,
                "启动时检查更新",
                "从 GitHub Releases 检查新版本，发现后显示在侧栏并可打开下载页",
                &mut state.settings.check_updates,
            );
        },
    );
}

fn settings_right_column(ui: &mut egui::Ui, state: &mut SettingsPanel<'_>) {
    settings_card(
        ui,
        "访问凭据",
        "令牌经 Windows DPAPI 加密保存在本机，不写入日志与任务历史。",
        |ui| {
            let rows: [(&str, &str, &str, &str); 3] = [
                ("Hugging Face Token", "hf_…", "credential_hf", "huggingface"),
                (
                    "魔塔 Token",
                    "ModelScope access token",
                    "credential_ms",
                    "modelscope",
                ),
                (
                    "Civitai API Key",
                    "Civitai API key",
                    "credential_civitai",
                    "civitai",
                ),
            ];
            for (index, (label, placeholder, id, key)) in rows.iter().enumerate() {
                credential_label_row(ui, label, state.credential_status[index]);
                ui.add_space(4.0);
                let (value, status) = match *key {
                    "huggingface" => (
                        &mut state.credentials.huggingface,
                        &mut state.credential_status[index],
                    ),
                    "modelscope" => (
                        &mut state.credentials.modelscope,
                        &mut state.credential_status[index],
                    ),
                    _ => (
                        &mut state.credentials.civitai,
                        &mut state.credential_status[index],
                    ),
                };
                let changed = credential_input(
                    ui,
                    value,
                    &mut state.show_credential[index],
                    placeholder,
                    *id,
                );
                if changed {
                    *status = if value.is_empty() {
                        credentials::CredentialStatus::NotSet
                    } else {
                        credentials::CredentialStatus::NeedsValidation
                    };
                }
                if index < 2 {
                    ui.add_space(10.0);
                }
            }
            ui.add_space(12.0);
            ui.horizontal(|ui| {
                ui.spacing_mut().item_spacing.x = 8.0;
                if settings_button(
                    ui,
                    "保存凭据",
                    Some(crate::download::Icon::Shield),
                    true,
                    true,
                    0.0,
                )
                .clicked()
                {
                    state.actions.save_credentials = true;
                }
                if settings_button(
                    ui,
                    "重新验证",
                    Some(crate::download::Icon::Refresh),
                    false,
                    true,
                    0.0,
                )
                .clicked()
                {
                    state.actions.reverify_credentials = true;
                }
            });
            if let Some(message) = state.credential_message.as_deref() {
                ui.add_space(4.0);
                let dark = ui.visuals().dark_mode;
                ui.label(
                    egui::RichText::new(message)
                        .size(11.5)
                        .color(theme::text2(dark)),
                );
            }
        },
    );
    ui.add_space(14.0);
    settings_card(
        ui,
        "界面外观",
        "在亮色与暗色主题之间切换，模拟真实桌面窗口效果。",
        |ui| {
            theme_setting_row(ui, &mut state.settings.dark);
        },
    );
    ui.add_space(14.0);
    settings_card(
        ui,
        "日志与诊断",
        "日志只追加不覆盖，不记录令牌、密码等敏感信息。",
        |ui| {
            let dark = ui.visuals().dark_mode;
            let log_path = settings::log_file().display().to_string();
            egui::Frame::new()
                .fill(theme::surface2(dark))
                .corner_radius(8.0)
                .inner_margin(egui::Margin::symmetric(10, 7))
                .show(ui, |ui| {
                    ui.set_width(ui.available_width());
                    ui.add(
                        egui::Label::new(
                            egui::RichText::new(&log_path)
                                .size(11.5)
                                .monospace()
                                .color(theme::text2(dark)),
                        )
                        .truncate(),
                    );
                });
            ui.add_space(10.0);
            ui.horizontal(|ui| {
                ui.spacing_mut().item_spacing.x = 8.0;
                if settings_button(
                    ui,
                    "打开日志目录",
                    Some(crate::download::Icon::Folder),
                    false,
                    true,
                    0.0,
                )
                .clicked()
                {
                    state.actions.open_log_directory = true;
                }
                if settings_button(
                    ui,
                    "查看最近日志",
                    Some(crate::download::Icon::Terminal),
                    false,
                    true,
                    0.0,
                )
                .clicked()
                {
                    state.actions.view_recent_log = true;
                }
            });
            let mut close_log = false;
            if let Some(log) = state.log_view.as_ref() {
                ui.add_space(10.0);
                match log {
                    Ok(text) if text.is_empty() => {
                        ui.label(
                            egui::RichText::new("暂无日志")
                                .size(12.0)
                                .color(theme::text3(dark)),
                        );
                    }
                    Ok(text) => {
                        egui::Frame::new()
                            .fill(theme::plugin_log_bg(dark))
                            .stroke(egui::Stroke::new(1.0_f32, theme::plugin_log_border(dark)))
                            .corner_radius(8.0)
                            .inner_margin(egui::Margin::same(8))
                            .show(ui, |ui| {
                                egui::ScrollArea::vertical()
                                    .id_salt("settings_recent_log")
                                    .auto_shrink([false, true])
                                    .max_height(200.0)
                                    .stick_to_bottom(true)
                                    .show(ui, |ui| {
                                        ui.add(
                                            egui::Label::new(
                                                egui::RichText::new(text)
                                                    .size(11.0)
                                                    .monospace()
                                                    .color(theme::text2(dark)),
                                            )
                                            .wrap(),
                                        );
                                    });
                            });
                    }
                    Err(error) => {
                        ui.colored_label(theme::danger(dark), format!("读取日志失败：{error}"));
                    }
                }
                ui.add_space(8.0);
                if settings_button(ui, "关闭日志预览", None, false, true, 0.0).clicked() {
                    close_log = true;
                }
            }
            if close_log {
                *state.log_view = None;
            }
        },
    );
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
                Page::Workflow => {
                    if settings.comfy_root.trim().is_empty() {
                        "未配置 ComfyUI 目录".to_owned()
                    } else {
                        format!("ComfyUI {}", display_path(&settings.comfy_root))
                    }
                }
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

/// 插件表格卡片内的空状态：图标、标题和说明，居中显示。
fn plugin_empty_state(ui: &mut egui::Ui, title: &str, description: &str) {
    let dark = ui.visuals().dark_mode;
    ui.vertical_centered(|ui| {
        ui.add_space(42.0);
        let (rect, _) = ui.allocate_exact_size(egui::vec2(44.0, 44.0), egui::Sense::hover());
        ui.painter().rect_filled(rect, 12.0, theme::surface2(dark));
        ui.painter().rect_stroke(
            rect,
            12.0,
            egui::Stroke::new(1.0_f32, theme::border(dark)),
            egui::StrokeKind::Inside,
        );
        crate::download::paint_icon(
            ui.painter(),
            egui::Rect::from_center_size(rect.center(), egui::vec2(20.0, 20.0)),
            crate::download::Icon::Cube,
            theme::text2(dark),
        );
        ui.add_space(8.0);
        ui.label(
            egui::RichText::new(title)
                .size(13.5)
                .strong()
                .color(theme::text(dark)),
        );
        ui.add_space(2.0);
        ui.add(
            egui::Label::new(
                egui::RichText::new(description)
                    .size(12.5)
                    .color(theme::text3(dark)),
            )
            .wrap(),
        );
        ui.add_space(42.0);
    });
}

/// 插件表格卡片顶部：与设计稿一致的搜索卡片（图标输入框 + 主按钮 + 说明）。
///
/// “搜索插件”页签搜索远程仓库；“已安装插件”页签输入时按名称实时筛选已安装插件，
/// 不会触发仓库搜索。两个页签各自保留自己的关键词。
fn plugin_search_card(
    ui: &mut egui::Ui,
    tab: PluginTab,
    manager: &mut plugins::Manager,
    installed_query: &mut String,
) {
    let dark = ui.visuals().dark_mode;
    let installed_mode = tab == PluginTab::Installed;
    let (placeholder, helper) = if installed_mode {
        (
            "搜索已安装插件",
            "按名称实时筛选已安装插件，不区分大小写；多个关键词用空格分隔。",
        )
    } else {
        (
            "关键词或 GitHub / GitLab 仓库地址",
            "仅允许 https 的 GitHub / GitLab 仓库；安装依赖仅执行 python -m pip install -r requirements.txt。",
        )
    };
    egui::Frame::new()
        .fill(theme::surface(dark))
        .stroke(egui::Stroke::new(1.0_f32, theme::border(dark)))
        .corner_radius(12.0)
        .inner_margin(egui::Margin {
            left: 14,
            right: 14,
            top: 14,
            bottom: 12,
        })
        .show(ui, |ui| {
            ui.set_width(ui.available_width());
            let button_w = 112.0;
            let gap = 8.0;
            let field_w = (ui.available_width() - button_w - gap).max(220.0);
            let mut search = false;
            ui.horizontal(|ui| {
                ui.spacing_mut().item_spacing.x = gap;
                let (id_salt, query) = if installed_mode {
                    ("plugin_installed_search_field", &mut *installed_query)
                } else {
                    ("plugin_search_field", &mut manager.query)
                };
                let response = plugin_search_field(ui, id_salt, query, field_w, placeholder);
                if response.lost_focus() && ui.input(|i| i.key_pressed(egui::Key::Enter)) {
                    search = true;
                }
                if crate::download::icon_text_button_sized(
                    ui,
                    "搜索",
                    Some(crate::download::Icon::Search),
                    crate::download::BtnKind::Primary,
                    false,
                    !manager.busy || installed_mode,
                    false,
                    button_w,
                )
                .clicked()
                {
                    search = true;
                }
            });
            ui.add_space(8.0);
            ui.label(
                egui::RichText::new(helper)
                    .size(12.0)
                    .color(theme::text3(dark)),
            );
            if search && !installed_mode && !manager.busy {
                manager.search();
            }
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

/// 仓库地址对应的已安装插件名称（仓库地址最后一段）。
fn plugin_repo_plugin_name(repo: &plugins::Repository) -> &str {
    repo.name.rsplit('/').next().unwrap_or(&repo.name)
}

fn plugin_is_installed(repo: &plugins::Repository, installed: &[plugins::Plugin]) -> bool {
    let name = plugin_repo_plugin_name(repo);
    installed
        .iter()
        .any(|plugin| plugin.name.eq_ignore_ascii_case(name))
}

/// 搜索卡片中的一条仓库记录：图标 + 名称（可带“已安装”标记）+ 描述 + 地址 + 操作按钮。
fn plugin_repository_row(
    ui: &mut egui::Ui,
    repo: &plugins::Repository,
    installed: bool,
    install_enabled: bool,
) -> PluginSearchAction {
    use egui::{pos2, Rect, Sense, Stroke};
    let mut action = PluginSearchAction::default();
    let dark = ui.visuals().dark_mode;
    const ROW_HEIGHT: f32 = 68.0;
    const ACTIONS_WIDTH: f32 = 190.0;
    let width = ui.available_width();
    let (row, response) = ui.allocate_exact_size(egui::vec2(width, ROW_HEIGHT), Sense::hover());
    if ui.is_rect_visible(row) {
        if response.hovered() {
            ui.painter().rect_filled(row, 0.0, theme::table_hover(dark));
        }
        ui.painter().line_segment(
            [row.left_bottom(), row.right_bottom()],
            Stroke::new(1.0_f32, theme::row_divider(dark)),
        );
        crate::download::paint_icon(
            ui.painter(),
            Rect::from_min_size(
                pos2(row.left() + 12.0, row.top() + 12.0),
                egui::vec2(15.0, 15.0),
            ),
            crate::download::Icon::Cube,
            theme::text3(dark),
        );
        let text_left = row.left() + 12.0 + 15.0 + 9.0;
        let text_right = (row.right() - 12.0 - ACTIONS_WIDTH - 8.0).max(text_left + 60.0);
        let title_rect = Rect::from_min_max(
            pos2(text_left, row.top() + 8.0),
            pos2(text_right, row.top() + 8.0 + 20.0),
        );
        ui.scope_builder(egui::UiBuilder::new().max_rect(title_rect), |ui| {
            ui.horizontal(|ui| {
                ui.spacing_mut().item_spacing.x = 5.0;
                ui.add(
                    egui::Label::new(
                        egui::RichText::new(&repo.name)
                            .strong()
                            .size(13.5)
                            .color(theme::text(dark)),
                    )
                    .truncate(),
                );
                if installed {
                    let font = egui::FontId::proportional(11.0);
                    let accent = theme::accent_for(dark);
                    let text_w = ui
                        .painter()
                        .layout_no_wrap("已安装".to_owned(), font.clone(), accent)
                        .size()
                        .x;
                    let (pill, _) = ui
                        .allocate_exact_size(egui::vec2(text_w + 16.0, 20.0), egui::Sense::hover());
                    ui.painter()
                        .rect_filled(pill, 6.0, theme::accent_soft(dark));
                    ui.painter().rect_stroke(
                        pill,
                        6.0,
                        Stroke::new(1.0_f32, theme::accent_border(dark)),
                        egui::StrokeKind::Inside,
                    );
                    ui.painter().text(
                        pill.center(),
                        egui::Align2::CENTER_CENTER,
                        "已安装",
                        font,
                        accent,
                    );
                }
            });
        });
        let description = repo.description.trim();
        if !description.is_empty() {
            let desc_rect = Rect::from_min_max(
                pos2(text_left, row.top() + 29.0),
                pos2(text_right, row.top() + 29.0 + 17.0),
            );
            ui.scope_builder(egui::UiBuilder::new().max_rect(desc_rect), |ui| {
                ui.add(
                    egui::Label::new(
                        egui::RichText::new(description)
                            .size(11.5)
                            .color(theme::text3(dark)),
                    )
                    .truncate(),
                );
            });
        }
        let url_rect = Rect::from_min_max(
            pos2(text_left, row.top() + 46.0),
            pos2(text_right, row.bottom() - 6.0),
        );
        ui.scope_builder(egui::UiBuilder::new().max_rect(url_rect), |ui| {
            ui.add(
                egui::Label::new(
                    egui::RichText::new(&repo.url)
                        .size(11.0)
                        .color(theme::text3(dark)),
                )
                .truncate(),
            );
        });

        let actions_rect = Rect::from_min_max(
            pos2(row.right() - 12.0 - ACTIONS_WIDTH, row.top()),
            pos2(row.right() - 12.0, row.bottom()),
        );
        ui.scope_builder(egui::UiBuilder::new().max_rect(actions_rect), |ui| {
            ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                ui.spacing_mut().item_spacing.x = 6.0;
                let open = crate::download::icon_text_button(
                    ui,
                    "打开链接",
                    Some(crate::download::Icon::External),
                    crate::download::BtnKind::GhostSmall,
                    false,
                    true,
                    false,
                )
                .on_hover_text("在浏览器中打开仓库页面");
                if open.clicked() {
                    action.open_link = Some(repo.url.clone());
                }
                if installed {
                    let _ = crate::download::icon_text_button(
                        ui,
                        "已安装",
                        Some(crate::download::Icon::Check),
                        crate::download::BtnKind::GhostSmall,
                        false,
                        false,
                        false,
                    );
                } else {
                    let install = crate::download::icon_text_button(
                        ui,
                        "安装插件",
                        Some(crate::download::Icon::Download),
                        crate::download::BtnKind::PrimarySmall,
                        false,
                        install_enabled,
                        false,
                    );
                    if install.clicked() {
                        action.install = Some(repo.url.clone());
                    }
                }
            });
        });
    }
    action
}

fn plugin_search_table_header(ui: &mut egui::Ui, width: f32) {
    use egui::{Align2, FontId, Sense, Stroke};
    let dark = ui.visuals().dark_mode;
    let (header, _) = ui.allocate_exact_size(egui::vec2(width, 34.0), Sense::hover());
    ui.painter()
        .rect_filled(header, 0.0, theme::table_header(dark));
    ui.painter().line_segment(
        [header.left_bottom(), header.right_bottom()],
        Stroke::new(1.0_f32, theme::row_divider(dark)),
    );
    let font = FontId::proportional(12.0);
    let color = theme::table_header_text(dark);
    ui.painter().text(
        egui::pos2(header.left() + 12.0, header.center().y),
        Align2::LEFT_CENTER,
        "仓库",
        font.clone(),
        color,
    );
    ui.painter().text(
        egui::pos2(header.right() - 12.0, header.center().y),
        Align2::RIGHT_CENTER,
        "操作",
        font,
        color,
    );
}

fn plugin_searching_state(ui: &mut egui::Ui) {
    let dark = ui.visuals().dark_mode;
    ui.allocate_ui_with_layout(
        egui::vec2(ui.available_width(), 180.0),
        egui::Layout::top_down(egui::Align::Center),
        |ui| {
            ui.add_space(64.0);
            ui.horizontal(|ui| {
                ui.spacing_mut().item_spacing.x = 10.0;
                ui.add(egui::Spinner::new().size(18.0));
                ui.label(
                    egui::RichText::new("正在并发搜索 GitHub 与 GitLab…")
                        .size(13.0)
                        .color(theme::text2(dark)),
                );
            });
        },
    );
}

/// 搜索页签的表格内容（运行中、空状态或仓库表格）。
fn plugin_search_content(
    ui: &mut egui::Ui,
    manager: &mut plugins::Manager,
    installed: &[plugins::Plugin],
) -> PluginSearchAction {
    if manager.searching {
        plugin_searching_state(ui);
        return PluginSearchAction::default();
    }
    if manager.results.is_empty() {
        let query = manager.query.trim().to_owned();
        if let Some(message) = plugin_status_message(manager).map(str::to_owned) {
            plugin_empty_state(ui, "无法搜索插件仓库", &message);
        } else if query.is_empty() {
            plugin_empty_state(
                ui,
                "搜索 ComfyUI 插件",
                "输入关键词搜索 GitHub / GitLab 上的自定义节点，或直接粘贴仓库地址安装。",
            );
        } else {
            plugin_empty_state(
                ui,
                "未找到相关插件",
                &format!(
                    "没有匹配“{query}”的 ComfyUI 仓库。可直接粘贴 GitHub / GitLab 仓库地址安装，或尝试其他关键词。"
                ),
            );
        }
        return PluginSearchAction::default();
    }
    let mut action = PluginSearchAction::default();
    egui::ScrollArea::vertical()
        .id_salt("plugin_search_results")
        .auto_shrink([false, false])
        .show(ui, |ui| {
            let width = ui.available_width();
            plugin_search_table_header(ui, width);
            for repo in &manager.results {
                let is_installed = plugin_is_installed(repo, installed);
                let row = plugin_repository_row(ui, repo, is_installed, !manager.busy);
                if row.install.is_some() {
                    action.install = row.install;
                }
                if row.open_link.is_some() {
                    action.open_link = row.open_link;
                }
            }
        });
    action
}

fn plugin_search_footer(ui: &mut egui::Ui, results: usize, installed: usize, install_dir: &str) {
    let dark = ui.visuals().dark_mode;
    ui.horizontal(|ui| {
        ui.spacing_mut().item_spacing.x = 10.0;
        ui.label(
            egui::RichText::new(format!("共 {results} 个仓库 · 已安装 {installed} 个插件"))
                .size(12.5)
                .color(theme::text2(dark)),
        );
        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
            ui.add(
                egui::Label::new(
                    egui::RichText::new(format!("安装位置：{install_dir}"))
                        .size(12.0)
                        .color(theme::text3(dark)),
                )
                .truncate(),
            );
        });
    });
}

fn plugin_installed_footer(
    ui: &mut egui::Ui,
    count: usize,
    visible: usize,
    scan_dir: &str,
    python_configured: bool,
) {
    let dark = ui.visuals().dark_mode;
    let summary = if visible == count {
        format!("已安装 {count} 个插件 · 扫描目录 {scan_dir}")
    } else {
        format!("已安装 {count} 个插件 · 匹配 {visible} 个 · 扫描目录 {scan_dir}")
    };
    ui.horizontal(|ui| {
        ui.spacing_mut().item_spacing.x = 10.0;
        ui.label(
            egui::RichText::new(summary)
                .size(12.5)
                .color(theme::text2(dark)),
        );
        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
            ui.label(
                egui::RichText::new(if python_configured {
                    "Python：已配置"
                } else {
                    "Python：未配置"
                })
                .size(12.0)
                .color(theme::text3(dark)),
            );
        });
    });
}

/// 带左侧搜索图标的输入框，高度与设计稿搜索行一致（38px）。
fn plugin_search_field(
    ui: &mut egui::Ui,
    id_salt: &str,
    query: &mut String,
    width: f32,
    placeholder: &str,
) -> egui::Response {
    use egui::{pos2, Rect, Sense, Stroke, StrokeKind};
    let dark = ui.visuals().dark_mode;
    let (rect, outer) = ui.allocate_exact_size(egui::vec2(width, 38.0), Sense::hover());
    let border = if outer.hovered() {
        theme::border_strong(dark)
    } else {
        theme::border(dark)
    };
    ui.painter().rect_filled(rect, 8.0, theme::input_bg(dark));
    ui.painter()
        .rect_stroke(rect, 8.0, Stroke::new(1.0_f32, border), StrokeKind::Inside);
    crate::download::paint_icon(
        ui.painter(),
        Rect::from_min_size(
            pos2(rect.left() + 11.0, rect.center().y - 7.5),
            egui::vec2(15.0, 15.0),
        ),
        crate::download::Icon::Search,
        theme::text3(dark),
    );
    let edit_rect = Rect::from_min_max(
        pos2(rect.left() + 34.0, rect.top()),
        pos2(rect.right() - 10.0, rect.bottom()),
    );
    let field = singleline_text_field(
        ui,
        id_salt,
        edit_rect,
        0,
        egui::TextEdit::singleline(query)
            .hint_text(placeholder)
            .text_color(theme::text(dark))
            .frame(false),
    );
    if field.has_focus() {
        ui.painter().rect_stroke(
            rect,
            8.0,
            Stroke::new(1.5_f32, theme::accent_for(dark)),
            StrokeKind::Inside,
        );
    }
    field
}

fn is_plugin_search_summary(message: &str) -> bool {
    message.starts_with("找到 ") && message.ends_with(" 个仓库")
}

fn is_plugin_search_status(message: &str) -> bool {
    message == "正在搜索插件…" || is_plugin_search_summary(message)
}

/// 日志区显示的状态文字：搜索进行中与搜索摘要不显示，插件操作的成功和失败原因都保留。
fn plugin_status_message(manager: &plugins::Manager) -> Option<&str> {
    let message = manager.message.as_deref()?;
    (!is_plugin_search_status(message)).then_some(message)
}

/// 模式切换条：搜索插件 / 已安装插件（带数量胶囊）以及右侧状态文字。
fn plugin_mode_bar(ui: &mut egui::Ui, tab: &mut PluginTab, installed_count: usize, meta: &str) {
    let dark = ui.visuals().dark_mode;
    ui.horizontal(|ui| {
        ui.spacing_mut().item_spacing.x = 2.0;
        if plugin_tab_button(ui, "搜索插件", *tab == PluginTab::Search, None).clicked() {
            *tab = PluginTab::Search;
        }
        if plugin_tab_button(
            ui,
            "已安装插件",
            *tab == PluginTab::Installed,
            Some(installed_count),
        )
        .clicked()
        {
            *tab = PluginTab::Installed;
        }
        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
            ui.add(
                egui::Label::new(
                    egui::RichText::new(meta)
                        .size(12.0)
                        .color(theme::text3(dark)),
                )
                .truncate(),
            );
        });
    });
    hairline(ui);
}

fn plugin_tab_button(
    ui: &mut egui::Ui,
    label: &str,
    selected: bool,
    count: Option<usize>,
) -> egui::Response {
    use egui::{pos2, Align2, FontId, Rect, Sense};
    let dark = ui.visuals().dark_mode;
    let font = FontId::proportional(13.0);
    let text_w = ui
        .painter()
        .layout_no_wrap(label.to_owned(), font.clone(), theme::text2(dark))
        .size()
        .x;
    let count_font = FontId::proportional(11.0);
    let count_text = count.map(|n| n.to_string());
    let pill_w = count_text
        .as_ref()
        .map(|text| {
            let w = ui
                .painter()
                .layout_no_wrap(text.clone(), count_font.clone(), theme::text2(dark))
                .size()
                .x;
            (w + 10.0).max(19.0)
        })
        .unwrap_or(0.0);
    let gap = if count_text.is_some() { 6.0 } else { 0.0 };
    let width = 13.0 * 2.0 + text_w + gap + pill_w;
    let (rect, response) = ui.allocate_exact_size(egui::vec2(width, 38.0), Sense::click());
    if response.hovered() {
        ui.ctx().set_cursor_icon(egui::CursorIcon::PointingHand);
        if !selected {
            ui.painter()
                .rect_filled(rect, 6.0, theme::table_hover(dark));
        }
    }
    if ui.is_rect_visible(rect) {
        let color = if selected {
            theme::accent_for(dark)
        } else {
            theme::text2(dark)
        };
        ui.painter().text(
            pos2(rect.left() + 13.0, rect.center().y),
            Align2::LEFT_CENTER,
            label,
            font,
            color,
        );
        if let Some(text) = count_text {
            let pill_rect = Rect::from_center_size(
                pos2(
                    rect.left() + 13.0 + text_w + 6.0 + pill_w / 2.0,
                    rect.center().y,
                ),
                egui::vec2(pill_w, 18.0),
            );
            let (fill, fg) = if selected {
                (theme::accent_soft(dark), theme::accent_for(dark))
            } else {
                (theme::surface3(dark), theme::text2(dark))
            };
            ui.painter().rect_filled(pill_rect, 9.0, fill);
            ui.painter().text(
                pill_rect.center(),
                Align2::CENTER_CENTER,
                text,
                count_font,
                fg,
            );
        }
        if selected {
            let line = Rect::from_min_max(
                pos2(rect.left() + 10.0, rect.bottom() - 2.0),
                pos2(rect.right() - 10.0, rect.bottom()),
            );
            ui.painter().rect_filled(line, 1.0, theme::accent_for(dark));
        }
    }
    response
}

fn plugin_progress_inline(ui: &mut egui::Ui, percent: u8) {
    use egui::{pos2, Align2, FontId, Rect, Sense};
    let dark = ui.visuals().dark_mode;
    let (rect, _) = ui.allocate_exact_size(egui::vec2(150.0, 18.0), Sense::hover());
    let track = Rect::from_min_size(
        pos2(rect.left(), rect.center().y - 3.0),
        egui::vec2(110.0, 6.0),
    );
    ui.painter().rect_filled(track, 3.0, theme::surface3(dark));
    let fraction = (percent.min(100) as f32 / 100.0).clamp(0.0, 1.0);
    if fraction > 0.0 {
        let fill = Rect::from_min_size(
            track.left_top(),
            egui::vec2((track.width() * fraction).max(2.0), track.height()),
        );
        ui.painter().rect_filled(fill, 3.0, theme::accent_for(dark));
    }
    ui.painter().text(
        pos2(rect.left() + 117.0, rect.center().y),
        Align2::LEFT_CENTER,
        format!("{percent}%"),
        FontId::proportional(11.5),
        theme::text2(dark),
    );
}

/// 插件页底部任务日志卡片：折叠开关、状态胶囊、行内进度、取消/清空按钮以及等宽日志正文。
fn plugin_log_card(ui: &mut egui::Ui, manager: &mut plugins::Manager, collapsed: &mut bool) {
    use egui::{pos2, Align2, FontId, Rect, Sense, Stroke, StrokeKind};
    let dark = ui.visuals().dark_mode;
    egui::Frame::new()
        .fill(theme::surface(dark))
        .stroke(Stroke::new(1.0_f32, theme::border(dark)))
        .corner_radius(12.0)
        .show(ui, |ui| {
            ui.set_width(ui.available_width());
            let (status_label, status_fg, status_bg, status_border) =
                if manager.busy && !manager.searching {
                    (
                        "运行中",
                        theme::accent_for(dark),
                        theme::accent_soft(dark),
                        theme::accent_border(dark),
                    )
                } else if let Some(outcome) = &manager.outcome {
                    match outcome.kind {
                        plugins::OutcomeKind::Success => (
                            "已完成",
                            theme::success(dark),
                            theme::success_soft(dark),
                            theme::success(dark),
                        ),
                        plugins::OutcomeKind::Failed => (
                            "失败",
                            theme::danger(dark),
                            theme::danger_soft(dark),
                            theme::danger(dark),
                        ),
                        plugins::OutcomeKind::Cancelled => (
                            "已取消",
                            theme::warning(dark),
                            theme::warning_soft(dark),
                            theme::warning(dark),
                        ),
                    }
                } else if !manager.searching && plugin_status_message(manager).is_some() {
                    (
                        "失败",
                        theme::danger(dark),
                        theme::danger_soft(dark),
                        theme::danger(dark),
                    )
                } else {
                    (
                        "空闲",
                        theme::text3(dark),
                        theme::surface2(dark),
                        theme::border(dark),
                    )
                };
            egui::Frame::new()
                .inner_margin(egui::Margin::symmetric(12, 6))
                .show(ui, |ui| {
                    ui.set_width(ui.available_width());
                    ui.horizontal(|ui| {
                        ui.spacing_mut().item_spacing.x = 8.0;
                        let label = "插件任务日志";
                        let font = FontId::proportional(12.5);
                        let text_w = ui
                            .painter()
                            .layout_no_wrap(label.to_owned(), font.clone(), theme::text(dark))
                            .size()
                            .x;
                        let toggle_w = 4.0 + 13.0 + 6.0 + text_w + 2.0 + 12.0 + 4.0;
                        let (toggle, toggle_resp) =
                            ui.allocate_exact_size(egui::vec2(toggle_w, 28.0), Sense::click());
                        if toggle_resp.hovered() {
                            ui.ctx().set_cursor_icon(egui::CursorIcon::PointingHand);
                            ui.painter()
                                .rect_filled(toggle, 6.0, theme::table_hover(dark));
                        }
                        crate::download::paint_icon(
                            ui.painter(),
                            Rect::from_min_size(
                                pos2(toggle.left() + 4.0, toggle.center().y - 6.5),
                                egui::vec2(13.0, 13.0),
                            ),
                            crate::download::Icon::Terminal,
                            theme::text(dark),
                        );
                        ui.painter().text(
                            pos2(toggle.left() + 4.0 + 13.0 + 6.0, toggle.center().y),
                            Align2::LEFT_CENTER,
                            label,
                            font,
                            theme::text(dark),
                        );
                        crate::download::paint_icon(
                            ui.painter(),
                            Rect::from_min_size(
                                pos2(toggle.right() - 4.0 - 12.0, toggle.center().y - 6.0),
                                egui::vec2(12.0, 12.0),
                            ),
                            if *collapsed {
                                crate::download::Icon::ChevronRight
                            } else {
                                crate::download::Icon::ChevronDown
                            },
                            theme::text3(dark),
                        );
                        if toggle_resp.clicked() {
                            *collapsed = !*collapsed;
                        }

                        // 状态胶囊
                        let pill_font = FontId::proportional(11.0);
                        let pill_text_w = ui
                            .painter()
                            .layout_no_wrap(status_label.to_owned(), pill_font.clone(), status_fg)
                            .size()
                            .x;
                        let (pill, _) = ui.allocate_exact_size(
                            egui::vec2(pill_text_w + 16.0, 20.0),
                            Sense::hover(),
                        );
                        ui.painter().rect_filled(pill, 10.0, status_bg);
                        ui.painter().rect_stroke(
                            pill,
                            10.0,
                            Stroke::new(1.0_f32, status_border),
                            StrokeKind::Inside,
                        );
                        ui.painter().text(
                            pill.center(),
                            Align2::CENTER_CENTER,
                            status_label,
                            pill_font,
                            status_fg,
                        );

                        let mut clear = false;
                        let mut cancel = false;
                        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                            ui.spacing_mut().item_spacing.x = 6.0;
                            if crate::download::icon_text_button(
                                ui,
                                "清空日志",
                                None,
                                crate::download::BtnKind::Subtle,
                                false,
                                true,
                                false,
                            )
                            .clicked()
                            {
                                clear = true;
                            }
                            if manager.busy
                                && manager.can_cancel()
                                && crate::download::icon_text_button(
                                    ui,
                                    "取消操作",
                                    Some(crate::download::Icon::X),
                                    crate::download::BtnKind::Subtle,
                                    false,
                                    true,
                                    true,
                                )
                                .clicked()
                            {
                                cancel = true;
                            }
                            if manager.busy && !manager.searching {
                                let percent = manager
                                    .progress
                                    .as_deref()
                                    .and_then(plugins::progress_percent)
                                    .unwrap_or(0);
                                plugin_progress_inline(ui, percent);
                            }
                        });
                        if cancel {
                            manager.cancel_git();
                        }
                        if clear {
                            manager.output.clear();
                            manager.outcome = None;
                            manager.progress = None;
                            if !manager.busy && !manager.searching {
                                manager.message = None;
                            }
                        }
                    });
                });
            if !*collapsed {
                hairline(ui);
                let mut lines: Vec<(String, egui::Color32)> = Vec::new();
                for line in &manager.output {
                    lines.push((line.clone(), theme::plugin_log_text(dark)));
                }
                if manager.busy && !manager.searching {
                    if let Some(progress) = &manager.progress {
                        lines.push((progress.clone(), theme::plugin_log_text(dark)));
                    } else if let Some(status) = plugin_status_message(manager) {
                        lines.push((status.to_owned(), theme::plugin_log_text(dark)));
                    }
                }
                if !manager.busy {
                    if let Some(outcome) = &manager.outcome {
                        let (prefix, color) = match outcome.kind {
                            plugins::OutcomeKind::Success => ("[完成] ", theme::success(dark)),
                            plugins::OutcomeKind::Failed => ("[失败] ", theme::danger(dark)),
                            plugins::OutcomeKind::Cancelled => ("[取消] ", theme::warning(dark)),
                        };
                        lines.push((format!("{prefix}{}", outcome.message), color));
                    } else if let Some(status) = plugin_status_message(manager) {
                        lines.push((format!("[失败] {status}"), theme::danger(dark)));
                    }
                }
                if lines.is_empty() {
                    lines.push((
                        "[就绪] 等待插件操作。单次仅允许一个插件任务运行。".to_owned(),
                        theme::plugin_log_text(dark),
                    ));
                }
                egui::Frame::new()
                    .fill(theme::plugin_log_bg(dark))
                    .inner_margin(egui::Margin::symmetric(12, 8))
                    .show(ui, |ui| {
                        ui.set_width(ui.available_width());
                        egui::ScrollArea::vertical()
                            .id_salt("plugin_log_scroll")
                            .max_height(116.0)
                            .auto_shrink([false, true])
                            .stick_to_bottom(true)
                            .show(ui, |ui| {
                                for (line, color) in &lines {
                                    ui.add(
                                        egui::Label::new(
                                            egui::RichText::new(line)
                                                .monospace()
                                                .size(11.5)
                                                .color(*color),
                                        )
                                        .wrap(),
                                    );
                                }
                            });
                    });
            }
        });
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
        Page::Workflow => {
            for (x, y) in [(2.0, 3.0), (12.0, 12.0)] {
                painter.rect_stroke(
                    egui::Rect::from_min_size(p(x, y), egui::vec2(6.0, 5.0)),
                    1.2,
                    stroke,
                    egui::StrokeKind::Inside,
                );
            }
            painter.line_segment([p(5.0, 8.0), p(5.0, 14.5)], stroke);
            painter.line_segment([p(5.0, 14.5), p(12.0, 14.5)], stroke);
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
    Workflow,
    Downloads,
    Plugins,
    Settings,
}

impl Page {
    pub const ALL: [Self; 5] = [
        Self::Models,
        Self::Workflow,
        Self::Downloads,
        Self::Plugins,
        Self::Settings,
    ];

    pub fn title(self) -> &'static str {
        match self {
            Self::Models => "模型解析",
            Self::Workflow => "工作流依赖",
            Self::Downloads => "下载任务",
            Self::Plugins => "ComfyUI 插件",
            Self::Settings => "设置",
        }
    }

    pub fn description(self) -> &'static str {
        match self {
            Self::Models => "解析模型链接，或按关键词搜索多平台仓库",
            Self::Workflow => "解析 ComfyUI 工作流 JSON，找出缺失的模型与自定义节点",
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
    workflow: workflow::WorkflowUi,
    update_check: Option<std::sync::mpsc::Receiver<Result<Option<update::UpdateInfo>, String>>>,
    update_available: Option<update::UpdateInfo>,
    auto_resume_pending: bool,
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
    plugin_installed_query: String,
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

const INSTALLED_HEADER_HEIGHT: f32 = 34.0;
const INSTALLED_ROW_HEIGHT: f32 = 52.0;

/// 已安装插件表格列宽（名称 / 修改时间 / 操作）。列宽总和小于可用宽度时由“名称”列吸收，
/// 使表格铺满卡片且不出现横向滚动条；超出时保持用户列宽并允许横向滚动。
fn installed_table_layout(columns: &[f32; 3], available: f32) -> ([f32; 3], f32) {
    let mut widths = [0.0_f32; 3];
    let mut total = 0.0_f32;
    for (index, column) in columns.iter().enumerate() {
        let width = column.clamp(64.0, 1000.0);
        widths[index] = width;
        total += width;
    }
    let fit = (available - 1.0).max(0.0);
    if total < fit {
        widths[0] += fit - total;
        total = fit;
    }
    (widths, total)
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

/// 按名称筛选已安装插件：忽略大小写，空格分隔的多个关键词需同时匹配。
fn filter_installed_plugins(list: &[plugins::Plugin], query: &str) -> Vec<plugins::Plugin> {
    let terms: Vec<String> = query
        .split_whitespace()
        .map(|term| term.to_lowercase())
        .collect();
    list.iter()
        .filter(|plugin| {
            let name = plugin.name.to_lowercase();
            terms.iter().all(|term| name.contains(term.as_str()))
        })
        .cloned()
        .collect()
}

/// “已安装插件”页签的表格内容：空目录、筛选无结果或筛选后的表格。
fn plugin_installed_content(
    ui: &mut egui::Ui,
    list: &[plugins::Plugin],
    query: &str,
    sort: &mut InstalledSort,
    column_widths: &mut [f32; 3],
    busy: bool,
) -> InstalledTableAction {
    if list.is_empty() {
        plugin_empty_state(
            ui,
            "还没有已安装插件",
            "在“搜索插件”中安装第一个自定义节点，或前往设置检查 ComfyUI 目录。",
        );
        return InstalledTableAction::None;
    }
    let filtered = filter_installed_plugins(list, query);
    if filtered.is_empty() {
        plugin_empty_state(
            ui,
            "未找到匹配的已安装插件",
            &format!(
                "没有名称匹配“{}”的已安装插件，试试其他关键词或清空搜索框。",
                query.trim()
            ),
        );
        return InstalledTableAction::None;
    }
    installed_plugins_table(ui, &filtered, sort, column_widths, busy)
}

/// 已安装插件表格：仿设计稿的表格卡片内容（表头 + 分隔行，无网格边框）。
/// 名称 / 修改时间 / 操作三列宽度来自设置，可拖动表头分隔线调整。
fn installed_plugins_table(
    ui: &mut egui::Ui,
    list: &[plugins::Plugin],
    sort: &mut InstalledSort,
    column_widths: &mut [f32; 3],
    busy: bool,
) -> InstalledTableAction {
    use egui::{pos2, Align2, FontId, Rect, Sense, Stroke};
    let dark = ui.visuals().dark_mode;
    let mut ordered_plugins: Vec<_> = list.iter().collect();
    sort_installed_plugins(&mut ordered_plugins, *sort);
    let mut action = InstalledTableAction::None;
    let available = ui.available_width();
    let (widths, total) = installed_table_layout(column_widths, available);

    egui::ScrollArea::both()
        .id_salt("installed_plugins_table_scroll")
        .auto_shrink([false, false])
        .show(ui, |ui| {
            ui.set_min_width(total);
            ui.spacing_mut().item_spacing = egui::vec2(0.0, 0.0);

            // 表头
            let (header, _) =
                ui.allocate_exact_size(egui::vec2(total, INSTALLED_HEADER_HEIGHT), Sense::hover());
            ui.painter()
                .rect_filled(header, 0.0, theme::table_header(dark));
            ui.painter().line_segment(
                [header.left_bottom(), header.right_bottom()],
                Stroke::new(1.0_f32, theme::row_divider(dark)),
            );
            let title_font = FontId::proportional(12.0);
            let indicator_font = FontId::proportional(10.0);
            let mut cursor_x = header.left();
            for index in 0..3 {
                let cell = Rect::from_min_size(
                    pos2(cursor_x, header.top()),
                    egui::vec2(widths[index], INSTALLED_HEADER_HEIGHT),
                );
                cursor_x += widths[index];
                let column = match index {
                    0 => Some(PluginSortColumn::Name),
                    1 => Some(PluginSortColumn::Modified),
                    _ => None,
                };
                let title = match index {
                    0 => "名称",
                    1 => "修改时间",
                    _ => "操作",
                };
                let sorted = column.is_some_and(|column| sort.column == column);
                let title_color = if sorted {
                    theme::text(dark)
                } else {
                    theme::table_header_text(dark)
                };
                let click = ui.interact(
                    cell,
                    ui.id().with(("installed_header", index)),
                    Sense::click(),
                );
                if column.is_some() && click.hovered() {
                    ui.ctx().set_cursor_icon(egui::CursorIcon::PointingHand);
                }
                let title_w = ui
                    .painter()
                    .layout_no_wrap(title.to_owned(), title_font.clone(), title_color)
                    .size()
                    .x;
                if index == 2 {
                    ui.painter().text(
                        pos2(cell.right() - 12.0, cell.center().y),
                        Align2::RIGHT_CENTER,
                        title,
                        title_font.clone(),
                        title_color,
                    );
                } else {
                    ui.painter().text(
                        pos2(cell.left() + 12.0, cell.center().y),
                        Align2::LEFT_CENTER,
                        title,
                        title_font.clone(),
                        title_color,
                    );
                    let indicator = if sorted {
                        if sort.descending {
                            "▼"
                        } else {
                            "▲"
                        }
                    } else {
                        "↕"
                    };
                    ui.painter().text(
                        pos2(cell.left() + 12.0 + title_w + 4.0, cell.center().y),
                        Align2::LEFT_CENTER,
                        indicator,
                        indicator_font.clone(),
                        if sorted {
                            theme::accent_for(dark)
                        } else {
                            theme::text3(dark).gamma_multiply(0.75)
                        },
                    );
                }
                let grip =
                    Rect::from_min_max(pos2(cell.right() - 6.0, cell.top()), cell.right_bottom());
                let resize = ui.interact(
                    grip,
                    ui.id().with(("installed_resize", index)),
                    Sense::drag(),
                );
                if resize.hovered() || resize.dragged() {
                    ui.ctx().set_cursor_icon(egui::CursorIcon::ResizeColumn);
                }
                if resize.dragged() {
                    if resize.drag_started() {
                        column_widths[index] = widths[index].round().clamp(64.0, 1000.0);
                    }
                    let delta = ui.input(|input| input.pointer.delta().x);
                    column_widths[index] = (column_widths[index] + delta).clamp(64.0, 1000.0);
                } else if click.clicked() {
                    if let Some(column) = column {
                        sort.click(column);
                    }
                }
            }

            // 数据行
            let last_index = ordered_plugins.len().saturating_sub(1);
            for (row_index, plugin) in ordered_plugins.iter().enumerate() {
                let plugin = *plugin;
                let (row, response) =
                    ui.allocate_exact_size(egui::vec2(total, INSTALLED_ROW_HEIGHT), Sense::hover());
                if ui.is_rect_visible(row) {
                    if response.hovered() {
                        ui.painter().rect_filled(row, 0.0, theme::table_hover(dark));
                    }
                    if row_index != last_index {
                        ui.painter().line_segment(
                            [row.left_bottom(), row.right_bottom()],
                            Stroke::new(1.0_f32, theme::row_divider(dark)),
                        );
                    }
                    // 名称列：图标 + 名称 + 副标题
                    let name_cell =
                        Rect::from_min_size(row.left_top(), egui::vec2(widths[0], row.height()));
                    crate::download::paint_icon(
                        ui.painter(),
                        Rect::from_min_size(
                            pos2(name_cell.left() + 12.0, name_cell.center().y - 7.5),
                            egui::vec2(15.0, 15.0),
                        ),
                        crate::download::Icon::Cube,
                        theme::text3(dark),
                    );
                    let text_rect = Rect::from_min_max(
                        pos2(name_cell.left() + 36.0, name_cell.top() + 8.0),
                        pos2(name_cell.right() - 10.0, name_cell.bottom() - 6.0),
                    );
                    let has_requirements = plugin.requirements.iter().any(|path| {
                        path.file_name()
                            .is_some_and(|name| name == "requirements.txt")
                    });
                    ui.scope_builder(egui::UiBuilder::new().max_rect(text_rect), |ui| {
                        ui.spacing_mut().item_spacing.y = 1.0;
                        ui.add(
                            egui::Label::new(
                                egui::RichText::new(&plugin.name)
                                    .strong()
                                    .size(13.5)
                                    .color(theme::text(dark)),
                            )
                            .truncate(),
                        );
                        ui.add(
                            egui::Label::new(
                                egui::RichText::new(format!(
                                    "{} · {}",
                                    if plugin.git {
                                        "Git 仓库"
                                    } else {
                                        "普通目录（不支持更新）"
                                    },
                                    if has_requirements {
                                        "含 requirements.txt"
                                    } else {
                                        "无 requirements.txt"
                                    }
                                ))
                                .size(11.5)
                                .color(theme::text3(dark)),
                            )
                            .truncate(),
                        );
                    });

                    // 修改时间列
                    let modified_cell = Rect::from_min_size(
                        pos2(name_cell.right(), row.top()),
                        egui::vec2(widths[1], row.height()),
                    );
                    ui.painter().text(
                        pos2(modified_cell.left() + 12.0, modified_cell.center().y),
                        Align2::LEFT_CENTER,
                        plugin
                            .modified
                            .map(format_modified_time)
                            .unwrap_or_else(|| "—".into()),
                        FontId::proportional(12.0),
                        theme::text3(dark),
                    );

                    // 操作列
                    let action_cell = Rect::from_min_size(
                        pos2(modified_cell.right(), row.top()),
                        egui::vec2(widths[2], row.height()),
                    );
                    let action_rect = Rect::from_min_max(
                        pos2(action_cell.left(), action_cell.top()),
                        pos2(action_cell.right() - 12.0, action_cell.bottom()),
                    );
                    ui.scope_builder(egui::UiBuilder::new().max_rect(action_rect), |ui| {
                        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                            ui.spacing_mut().item_spacing.x = 2.0;
                            if crate::download::icon_text_button(
                                ui,
                                "卸载",
                                Some(crate::download::Icon::Trash),
                                crate::download::BtnKind::Subtle,
                                false,
                                !busy,
                                true,
                            )
                            .clicked()
                            {
                                action =
                                    InstalledTableAction::RequestUninstall(plugin.path.clone());
                            }
                            if crate::download::icon_text_button(
                                ui,
                                "依赖",
                                Some(crate::download::Icon::Terminal),
                                crate::download::BtnKind::Subtle,
                                false,
                                !busy && has_requirements,
                                false,
                            )
                            .on_hover_text(if has_requirements {
                                "使用 pip 安装 requirements.txt"
                            } else {
                                "未找到 requirements.txt"
                            })
                            .clicked()
                            {
                                action = InstalledTableAction::InstallDependencies(plugin.clone());
                            }
                            if crate::download::icon_text_button(
                                ui,
                                "更新",
                                Some(crate::download::Icon::Refresh),
                                crate::download::BtnKind::Subtle,
                                false,
                                !busy && plugin.git,
                                false,
                            )
                            .on_hover_text(if plugin.git {
                                "git pull --ff-only"
                            } else {
                                "非 Git 仓库无法更新"
                            })
                            .clicked()
                            {
                                action = InstalledTableAction::Update(plugin.clone());
                            }
                            if crate::download::icon_text_button(
                                ui,
                                "打开目录",
                                Some(crate::download::Icon::Folder),
                                crate::download::BtnKind::Subtle,
                                false,
                                true,
                                false,
                            )
                            .on_hover_text("打开插件目录")
                            .clicked()
                            {
                                let _ = std::process::Command::new("explorer.exe")
                                    .arg(&plugin.path)
                                    .spawn();
                            }
                        });
                    });
                }
            }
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
        downloads.speed_limit_kbps = settings.speed_limit_kbps;
        downloads.mirror_fallback = settings.mirror_fallback;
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
        let update_check = settings.check_updates.then(update::start_check);
        let auto_resume_pending = settings.auto_resume;
        Self {
            page: Page::default(),
            search: search_ui::SearchUi::default(),
            workflow: workflow::WorkflowUi::default(),
            update_check,
            update_available: None,
            auto_resume_pending,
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
            plugin_installed_query: String::new(),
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
        let dropped_json = ctx.input(|input| {
            input
                .raw
                .dropped_files
                .iter()
                .filter_map(|file| file.path.clone())
                .find(|path| {
                    path.extension()
                        .is_some_and(|extension| extension.eq_ignore_ascii_case("json"))
                })
        });
        if let Some(path) = dropped_json {
            if self.workflow.load_file(&path) {
                self.page = Page::Workflow;
            }
        }
        if let Some(receiver) = self.update_check.take() {
            match receiver.try_recv() {
                Ok(Ok(Some(info))) => {
                    settings::log(&format!("发现新版本 v{}", info.version));
                    self.update_available = Some(info);
                }
                Ok(Ok(None)) => {}
                Ok(Err(error)) => settings::log(&error),
                Err(std::sync::mpsc::TryRecvError::Disconnected) => {}
                Err(std::sync::mpsc::TryRecvError::Empty) => {
                    self.update_check = Some(receiver);
                    ctx.request_repaint_after(std::time::Duration::from_millis(500));
                }
            }
        }
        self.downloads.credentials = self.session_credentials.clone();
        if self.auto_resume_pending {
            self.auto_resume_pending = false;
            if self.settings.auto_resume {
                let resumed = self.downloads.resume_interrupted();
                if resumed > 0 {
                    self.downloads.notice = Some(format!("已自动恢复 {resumed} 个未完成下载任务"));
                }
            }
        }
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
                            settings::PathField::ExtraModels => {
                                self.settings.extra_model_paths = path
                            }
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
                            egui::RichText::new(format!("v{}", env!("CARGO_PKG_VERSION")))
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
                    if let Some(info) = self.update_available.clone() {
                        ui.add_space(4.0);
                        let label = format!("发现新版本 v{}", info.version);
                        let response = ui.add(
                            egui::Button::new(
                                egui::RichText::new(label)
                                    .size(11.5)
                                    .strong()
                                    .color(theme::accent_for(dark)),
                            )
                            .frame(false)
                            .min_size(egui::vec2(0.0, 20.0)),
                        );
                        if response.hovered() {
                            ui.ctx().set_cursor_icon(egui::CursorIcon::PointingHand);
                        }
                        if response.clicked() {
                            open_external_url(ui.ctx(), &info.url);
                        }
                    }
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
                let mut settings_save_requested = false;
                let mut settings_reset_requested = false;
                if self.page == Page::Downloads {
                    page_heading_with(
                        ui,
                        self.page,
                        &self.settings,
                        Some(&mut |ui| {
                            self.downloads.header_actions(ui);
                        }),
                    );
                } else if self.page == Page::Settings {
                    page_heading_with(
                        ui,
                        self.page,
                        &self.settings,
                        Some(&mut |ui| {
                            ui.spacing_mut().item_spacing.x = 8.0;
                            if settings_button(
                                ui,
                                "应用并保存",
                                Some(crate::download::Icon::Check),
                                true,
                                true,
                                0.0,
                            )
                            .clicked()
                            {
                                settings_save_requested = true;
                            }
                            if settings_button(
                                ui,
                                "恢复默认设置",
                                Some(crate::download::Icon::Refresh),
                                false,
                                true,
                                0.0,
                            )
                            .clicked()
                            {
                                settings_reset_requested = true;
                            }
                        }),
                    );
                } else {
                    page_heading(ui, self.page, &self.settings);
                }
                if self.page == Page::Workflow {
                    let comfy_root = self.settings.comfy_root.clone();
                    let extra_model_paths = self.settings.extra_model_paths.clone();
                    let dark = ui.visuals().dark_mode;
                    if let Some((action, query)) =
                        self.workflow
                            .show(ui, &comfy_root, &extra_model_paths, dark)
                    {
                        match action {
                            workflow::WorkflowAction::SearchModel => {
                                self.search.search_for(
                                    &query,
                                    &self.settings,
                                    &self.session_credentials,
                                );
                                self.page = Page::Models;
                            }
                            workflow::WorkflowAction::SearchNode => {
                                self.plugin_manager.query = query;
                                self.plugin_tab = PluginTab::Search;
                                self.plugin_manager.search();
                                self.page = Page::Plugins;
                            }
                            workflow::WorkflowAction::DownloadModel => {
                                match search::model_file_from_url(&query) {
                                    Ok(file) => {
                                        self.downloads.credentials =
                                            self.session_credentials.clone();
                                        self.downloads.enqueue(vec![file]);
                                        self.page = Page::Downloads;
                                    }
                                    Err(error) => self.workflow.notify(error),
                                }
                            }
                        }
                    }
                } else if self.page == Page::Models {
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
                    let dark = ui.visuals().dark_mode;
                    let root = std::path::PathBuf::from(&self.settings.comfy_root);

                    // 底部日志卡片：固定在页面底部，始终可见。
                    let log_id = egui::Id::new("plugin_log_collapsed");
                    let mut log_collapsed = ui
                        .ctx()
                        .data(|data| data.get_temp::<bool>(log_id))
                        .unwrap_or(false);
                    egui::TopBottomPanel::bottom("plugin_log_panel")
                        .show_separator_line(false)
                        .frame(
                            egui::Frame::new()
                                .fill(egui::Color32::TRANSPARENT)
                                .inner_margin(egui::Margin {
                                    left: 0,
                                    right: 0,
                                    top: 12,
                                    bottom: 0,
                                }),
                        )
                        .show_inside(ui, |ui| {
                            plugin_log_card(ui, &mut self.plugin_manager, &mut log_collapsed);
                        });
                    ui.ctx()
                        .data_mut(|data| data.insert_temp(log_id, log_collapsed));

                    // 搜索卡片
                    plugin_search_card(
                        ui,
                        self.plugin_tab,
                        &mut self.plugin_manager,
                        &mut self.plugin_installed_query,
                    );
                    ui.add_space(12.0);

                    if self.plugin_list.is_none() {
                        self.plugin_list = Some(plugins::installed(&root));
                    }
                    let installed_count = match self.plugin_list.as_ref() {
                        Some(Ok(list)) => list.len(),
                        _ => 0,
                    };
                    let installed_visible_count = match self.plugin_list.as_ref() {
                        Some(Ok(list)) => {
                            filter_installed_plugins(list, &self.plugin_installed_query).len()
                        }
                        _ => 0,
                    };
                    let meta = if self.plugin_tab == PluginTab::Search {
                        if self.plugin_manager.searching {
                            "正在搜索…".to_owned()
                        } else if !self.plugin_manager.results.is_empty() {
                            format!("找到 {} 个仓库", self.plugin_manager.results.len())
                        } else if self
                            .plugin_manager
                            .message
                            .as_deref()
                            .is_some_and(is_plugin_search_summary)
                        {
                            self.plugin_manager.message.clone().unwrap_or_default()
                        } else if self.plugin_manager.query.trim().is_empty() {
                            "等待搜索".to_owned()
                        } else {
                            "找到 0 个仓库".to_owned()
                        }
                    } else if !self.plugin_installed_query.trim().is_empty() {
                        format!("匹配 {installed_visible_count} 个已安装插件")
                    } else {
                        format!("已安装 {installed_count} 个插件")
                    };
                    let previous_tab = self.plugin_tab;
                    plugin_mode_bar(ui, &mut self.plugin_tab, installed_count, &meta);
                    if self.plugin_tab == PluginTab::Installed
                        && previous_tab != PluginTab::Installed
                    {
                        self.plugin_list = None;
                    }
                    ui.add_space(12.0);

                    let install_dir = plugins::comfy_directory(&root)
                        .unwrap_or_else(|| root.join("custom_nodes"));
                    let install_dir_text = install_dir.display().to_string();
                    let python_configured = !self.settings.comfy_python.trim().is_empty();
                    let results_count = if self.plugin_manager.searching {
                        0
                    } else {
                        self.plugin_manager.results.len()
                    };
                    let tab = self.plugin_tab;
                    let available = ui.available_size();

                    egui::Frame::new()
                        .fill(theme::surface(dark))
                        .stroke(egui::Stroke::new(1.0_f32, theme::border(dark)))
                        .corner_radius(12.0)
                        .show(ui, |ui| {
                            ui.set_min_size(available);
                            ui.set_width(available.x);
                            egui::TopBottomPanel::bottom("plugin_table_footer")
                                .show_separator_line(true)
                                .frame(
                                    egui::Frame::new()
                                        .fill(theme::surface2(dark))
                                        .corner_radius(egui::CornerRadius {
                                            nw: 0,
                                            ne: 0,
                                            sw: 12,
                                            se: 12,
                                        })
                                        .inner_margin(egui::Margin::symmetric(14, 10)),
                                )
                                .show_inside(ui, |ui| {
                                    ui.set_width(ui.available_width());
                                    match tab {
                                        PluginTab::Search => plugin_search_footer(
                                            ui,
                                            results_count,
                                            installed_count,
                                            &install_dir_text,
                                        ),
                                        PluginTab::Installed => plugin_installed_footer(
                                            ui,
                                            installed_count,
                                            installed_visible_count,
                                            &install_dir_text,
                                            python_configured,
                                        ),
                                    }
                                });
                            match tab {
                                PluginTab::Search => {
                                    let installed_plugins: Vec<plugins::Plugin> =
                                        match self.plugin_list.as_ref() {
                                            Some(Ok(list)) => list.clone(),
                                            _ => Vec::new(),
                                        };
                                    let action = plugin_search_content(
                                        ui,
                                        &mut self.plugin_manager,
                                        &installed_plugins,
                                    );
                                    if let Some(url) = action.open_link {
                                        open_external_url(ui.ctx(), &url);
                                    }
                                    if let Some(url) = action.install {
                                        self.plugin_manager.install(
                                            &root,
                                            &url,
                                            self.settings.auto_install_comfy_dependencies.then(
                                                || {
                                                    std::path::Path::new(
                                                        &self.settings.comfy_python,
                                                    )
                                                },
                                            ),
                                        );
                                    }
                                }
                                PluginTab::Installed => {
                                    if self.plugin_list.is_none() {
                                        self.plugin_list = Some(plugins::installed(&root));
                                    }
                                    match self.plugin_list.as_ref().unwrap() {
                                        Err(error) => {
                                            let error = error.clone();
                                            ui.vertical_centered(|ui| {
                                                plugin_empty_state(ui, "无法读取插件目录", &error);
                                                if ui.button("前往设置").clicked() {
                                                    self.page = Page::Settings;
                                                }
                                                ui.add_space(8.0);
                                            });
                                        }
                                        Ok(list) => {
                                            let action = plugin_installed_content(
                                                ui,
                                                list,
                                                &self.plugin_installed_query,
                                                &mut self.installed_sort,
                                                &mut self.installed_widths,
                                                self.plugin_manager.busy,
                                            );
                                            match action {
                                                InstalledTableAction::None => {}
                                                InstalledTableAction::Update(plugin) => {
                                                    self.plugin_pending_action =
                                                        Some(PendingPluginAction {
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
                                                InstalledTableAction::InstallDependencies(
                                                    plugin,
                                                ) => {
                                                    self.plugin_pending_action =
                                                        Some(PendingPluginAction {
                                                            kind: PluginActionKind::Dependencies,
                                                            plugin: plugin.name.clone(),
                                                        });
                                                    self.plugin_manager.install_dependencies(
                                                        std::path::Path::new(
                                                            &self.settings.comfy_python,
                                                        ),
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
                                                                    kind:
                                                                        PluginActionKind::Uninstall,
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
                                            let widths =
                                                installed_widths_setting(self.installed_widths);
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
                            }
                        });
                } else if self.page == Page::Settings {
                    self.plugin_manager.git_proxy = self
                        .settings
                        .git_proxy_enabled
                        .then(|| self.settings.git_proxy.trim().to_owned())
                        .filter(|proxy| !proxy.is_empty());
                    if settings_reset_requested {
                        self.settings = settings::Settings::default();
                        self.settings_message = Some("已恢复默认值，请应用并保存以生效".into());
                    }
                    if settings_save_requested {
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
                                        message =
                                            format!("设置已保存，但 Git 代理凭据保存失败：{error}");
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
                                    self.downloads.speed_limit_kbps =
                                        self.settings.speed_limit_kbps;
                                    self.downloads.mirror_fallback = self.settings.mirror_fallback;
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
                    let message_height = if self.settings_message.is_some() {
                        26.0
                    } else {
                        0.0
                    };
                    let actions = {
                        let mut state = SettingsPanel {
                            settings: &mut self.settings,
                            credentials: &mut self.session_credentials,
                            credential_status: &mut self.credential_status,
                            show_credential: &mut self.show_credential,
                            credential_message: &mut self.credential_message,
                            log_view: &mut self.log_view,
                            can_choose_path: self.path_picker.is_none(),
                            actions: SettingsPanelActions::default(),
                        };
                        egui::ScrollArea::vertical()
                            .id_salt("settings_content")
                            .auto_shrink([false, true])
                            .max_height((ui.available_height() - message_height).max(120.0))
                            .show(ui, |ui| settings_panel(ui, &mut state))
                            .inner
                    };
                    if let Some(field) = actions.choose_path {
                        self.path_picker = Some((field, settings::choose_path(field)));
                    }
                    let checking_statuses = || {
                        [
                            if self.session_credentials.huggingface.is_empty() {
                                credentials::CredentialStatus::NotSet
                            } else {
                                credentials::CredentialStatus::Checking
                            },
                            if self.session_credentials.modelscope.is_empty() {
                                credentials::CredentialStatus::NotSet
                            } else {
                                credentials::CredentialStatus::Checking
                            },
                            if self.session_credentials.civitai.is_empty() {
                                credentials::CredentialStatus::NotSet
                            } else {
                                credentials::CredentialStatus::Checking
                            },
                        ]
                    };
                    if actions.save_credentials {
                        let secrets = credentials::StoredSecrets {
                            credentials: self.session_credentials.clone(),
                            git_proxy: self.settings.git_proxy.trim().to_owned(),
                        };
                        match credentials::save_secrets(&secrets) {
                            Ok(()) => {
                                self.credential_message = Some(if secrets.is_empty() {
                                    "凭据已清除".into()
                                } else {
                                    "凭据已加密保存".into()
                                });
                                self.credential_status = checking_statuses();
                                self.credential_validation = Some(credentials::start_validation(
                                    self.session_credentials.clone(),
                                ));
                            }
                            Err(error) => self.credential_message = Some(error),
                        }
                    }
                    if actions.reverify_credentials {
                        self.credential_status = checking_statuses();
                        self.credential_validation = Some(credentials::start_validation(
                            self.session_credentials.clone(),
                        ));
                    }
                    if actions.open_log_directory {
                        if let Err(error) = settings::open_log_directory() {
                            self.settings_message = Some(format!("打开日志目录失败：{error}"));
                        }
                    }
                    if actions.view_recent_log {
                        self.log_view = Some(settings::recent_log());
                    }
                    if let Some(message) = &self.settings_message {
                        let dark = ui.visuals().dark_mode;
                        ui.label(
                            egui::RichText::new(message)
                                .size(11.5)
                                .color(theme::text2(dark)),
                        );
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
    fn navigation_has_five_distinct_pages() {
        assert_eq!(Page::default(), Page::Models);
        let titles: std::collections::HashSet<_> =
            Page::ALL.iter().map(|page| page.title()).collect();
        assert_eq!(titles.len(), 5);
        assert!(Page::ALL.contains(&Page::Workflow));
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
                    "hf_…",
                    "credential"
                ));
                revealed = true;
                assert!(!credential_input(
                    ui,
                    &mut secret,
                    &mut revealed,
                    "hf_…",
                    "credential"
                ));
            });
        });
        assert!(!output.shapes.is_empty());
    }

    #[test]
    fn theme_option_cards_select_light_and_dark() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(420.0, 160.0));
        let mut dark = false;
        let render = |events: Vec<egui::Event>, dark: &mut bool| {
            ctx.run(
                egui::RawInput {
                    screen_rect: Some(screen),
                    events,
                    ..Default::default()
                },
                |ctx| {
                    egui::CentralPanel::default().show(ctx, |ui| {
                        theme_setting_row(ui, dark);
                    });
                },
            )
        };
        let output = render(Vec::new(), &mut dark);
        let dark_center = text_center(&output, "暗色").expect("dark option rendered");
        for events in pointer_click_events(dark_center) {
            render(events, &mut dark);
        }
        assert!(dark, "clicking the dark card switches to dark theme");
        let output = render(Vec::new(), &mut dark);
        let light_center = text_center(&output, "亮色").expect("light option rendered");
        for events in pointer_click_events(light_center) {
            render(events, &mut dark);
        }
        assert!(!dark, "clicking the light card switches back to light");
    }

    #[test]
    fn plugin_search_card_and_mode_bar_match_mock_copy() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(900.0, 600.0));
        let mut manager = plugins::Manager::default();
        let mut tab = PluginTab::Search;
        let run =
            |events: Vec<egui::Event>, manager: &mut plugins::Manager, tab: &mut PluginTab| {
                let mut output = None;
                for _ in 0..2 {
                    output = Some(ctx.run(
                        egui::RawInput {
                            screen_rect: Some(screen),
                            events: events.clone(),
                            ..Default::default()
                        },
                        |ctx| {
                            egui::CentralPanel::default().show(ctx, |ui| {
                                let mut installed_query = String::new();
                                plugin_search_card(ui, *tab, manager, &mut installed_query);
                                plugin_mode_bar(ui, tab, 4, "等待搜索");
                            });
                        },
                    ));
                }
                output.unwrap()
            };
        let output = run(Vec::new(), &mut manager, &mut tab);
        let text = rendered_text(&output);
        for needle in [
            "搜索",
            "仅允许 https 的 GitHub / GitLab 仓库；安装依赖仅执行 python -m pip install -r requirements.txt。",
            "搜索插件",
            "已安装插件",
            "4",
            "等待搜索",
        ] {
            assert!(text.contains(needle), "missing {needle:?} in {text:?}");
        }
        let input = output
            .shapes
            .iter()
            .find_map(|clipped| match &clipped.shape {
                egui::epaint::Shape::Rect(rect)
                    if rect.stroke.color == crate::theme::border(false)
                        && (rect.rect.height() - 38.0).abs() < 0.6
                        && rect.rect.width() > 200.0 =>
                {
                    Some(rect.rect)
                }
                _ => None,
            });
        let button = output
            .shapes
            .iter()
            .find_map(|clipped| match &clipped.shape {
                egui::epaint::Shape::Rect(rect)
                    if rect.fill == crate::theme::accent_for(false)
                        && (rect.rect.height() - 38.0).abs() < 0.6
                        && rect.rect.width() > 100.0 =>
                {
                    Some(rect.rect)
                }
                _ => None,
            });
        let (input, button) = (
            input.expect("input rendered"),
            button.expect("search button rendered"),
        );
        assert!(
            button.left() - input.right() >= 7.0,
            "search button should keep a visible gap from the input: input {input:?}, button {button:?}"
        );
        let installed_tab = text_center(&output, "已安装插件").expect("installed tab rendered");
        for events in pointer_click_events(installed_tab) {
            let _ = run(events, &mut manager, &mut tab);
        }
        assert!(matches!(tab, PluginTab::Installed));
        let search_tab = text_center(&output, "搜索插件").expect("search tab rendered");
        for events in pointer_click_events(search_tab) {
            let _ = run(events, &mut manager, &mut tab);
        }
        assert!(matches!(tab, PluginTab::Search));
    }

    fn demo_installed_plugins() -> Vec<plugins::Plugin> {
        [
            "ComfyUI-Manager",
            "ComfyUI-Impact-Pack",
            "was-node-suite-comfyui",
        ]
        .into_iter()
        .map(|name| plugins::Plugin {
            name: name.into(),
            path: std::path::PathBuf::from(name),
            modified: None,
            git: true,
            requirements: Vec::new(),
        })
        .collect()
    }

    #[test]
    fn installed_plugins_filter_by_name_case_insensitively() {
        let list = demo_installed_plugins();
        let names = |query: &str| {
            filter_installed_plugins(&list, query)
                .into_iter()
                .map(|plugin| plugin.name)
                .collect::<Vec<_>>()
        };
        assert_eq!(
            names(""),
            vec![
                "ComfyUI-Manager",
                "ComfyUI-Impact-Pack",
                "was-node-suite-comfyui"
            ]
        );
        assert_eq!(names("MANAGER"), vec!["ComfyUI-Manager"]);
        assert_eq!(names("comfyui impact"), vec!["ComfyUI-Impact-Pack"]);
        assert_eq!(names("  suite  "), vec!["was-node-suite-comfyui"]);
        assert!(names("missing").is_empty());
    }

    #[test]
    fn installed_content_filters_rows_and_shows_empty_state() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(1200.0, 600.0));
        let list = demo_installed_plugins();
        let mut sort = InstalledSort {
            column: PluginSortColumn::Name,
            descending: false,
        };
        let mut widths = [340.0_f32, 190.0, 480.0];
        let mut render = |query: &str| {
            let query = query.to_owned();
            ctx.run(
                egui::RawInput {
                    screen_rect: Some(screen),
                    ..Default::default()
                },
                |ctx| {
                    egui::CentralPanel::default().show(ctx, |ui| {
                        let _ = plugin_installed_content(
                            ui,
                            &list,
                            &query,
                            &mut sort,
                            &mut widths,
                            false,
                        );
                    });
                },
            )
        };
        let text = rendered_text(&render("manager"));
        assert!(text.contains("ComfyUI-Manager"), "match missing: {text:?}");
        assert!(
            !text.contains("ComfyUI-Impact-Pack") && !text.contains("was-node-suite-comfyui"),
            "non-matching rows should be filtered out: {text:?}"
        );
        let text = rendered_text(&render("zzz"));
        assert!(
            text.contains("未找到匹配的已安装插件"),
            "filter empty state missing: {text:?}"
        );
        assert!(text.contains("zzz"), "query should be echoed: {text:?}");
        assert!(
            !text.contains("ComfyUI-Manager"),
            "no rows should render when nothing matches: {text:?}"
        );
        let text = rendered_text(&render(""));
        for name in [
            "ComfyUI-Manager",
            "ComfyUI-Impact-Pack",
            "was-node-suite-comfyui",
        ] {
            assert!(text.contains(name), "unfiltered list missing {name:?}");
        }
    }

    #[test]
    fn plugin_search_card_in_installed_tab_filters_without_repo_search() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(900.0, 600.0));
        let mut manager = plugins::Manager::default();
        manager.query = "repo".into();
        let mut installed_query = String::new();
        let mut run = |installed_query: &mut String, events: Vec<egui::Event>| {
            let mut output = None;
            for _ in 0..2 {
                output = Some(ctx.run(
                    egui::RawInput {
                        screen_rect: Some(screen),
                        events: events.clone(),
                        ..Default::default()
                    },
                    |ctx| {
                        egui::CentralPanel::default().show(ctx, |ui| {
                            plugin_search_card(
                                ui,
                                PluginTab::Installed,
                                &mut manager,
                                installed_query,
                            );
                        });
                    },
                ));
            }
            output.unwrap()
        };
        let output = run(&mut installed_query, Vec::new());
        let text = rendered_text(&output);
        assert!(
            text.contains("搜索已安装插件"),
            "installed placeholder missing: {text:?}"
        );
        assert!(
            text.contains("按名称实时筛选已安装插件"),
            "installed helper copy missing: {text:?}"
        );
        assert!(
            !text.contains("仅允许 https 的 GitHub / GitLab 仓库"),
            "repository helper copy should not show on installed tab: {text:?}"
        );
        let button = text_center(&output, "搜索").expect("search button rendered");
        installed_query = "manager".to_owned();
        for events in pointer_click_events(button) {
            let _ = run(&mut installed_query, events);
        }
        assert_eq!(
            manager.query, "repo",
            "installed search must not edit repo query"
        );
        assert_eq!(installed_query, "manager");
        assert!(
            !manager.searching,
            "installed filtering must not trigger repo search"
        );
    }

    #[test]
    fn plugin_search_content_renders_empty_and_searching_states() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(900.0, 600.0));
        let render = |manager: &mut plugins::Manager| {
            ctx.run(
                egui::RawInput {
                    screen_rect: Some(screen),
                    ..Default::default()
                },
                |ctx| {
                    egui::CentralPanel::default().show(ctx, |ui| {
                        let _ = plugin_search_content(ui, manager, &[]);
                    });
                },
            )
        };
        let mut manager = plugins::Manager::default();
        let text = rendered_text(&render(&mut manager));
        assert!(
            text.contains("搜索 ComfyUI 插件"),
            "initial state missing: {text:?}"
        );

        manager.query = "nothing".into();
        let text = rendered_text(&render(&mut manager));
        assert!(
            text.contains("未找到相关插件"),
            "empty search result missing: {text:?}"
        );
        assert!(text.contains("nothing"), "query should be echoed: {text:?}");

        manager.searching = true;
        manager.busy = true;
        let text = rendered_text(&render(&mut manager));
        assert!(
            text.contains("正在并发搜索 GitHub 与 GitLab…"),
            "searching state missing: {text:?}"
        );

        manager.searching = false;
        manager.busy = false;
        manager.message = Some("无法连接仓库服务器".into());
        let text = rendered_text(&render(&mut manager));
        assert!(
            text.contains("无法搜索插件仓库"),
            "error title missing: {text:?}"
        );
        assert!(
            text.contains("无法连接仓库服务器"),
            "error detail missing: {text:?}"
        );
    }

    #[test]
    fn plugin_table_footers_render_mock_copy() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(900.0, 600.0));
        let output = ctx.run(
            egui::RawInput {
                screen_rect: Some(screen),
                ..Default::default()
            },
            |ctx| {
                egui::CentralPanel::default().show(ctx, |ui| {
                    plugin_search_footer(ui, 5, 4, "D:\\ComfyUI\\custom_nodes");
                    plugin_installed_footer(ui, 4, 4, "D:\\ComfyUI\\custom_nodes", true);
                    plugin_installed_footer(ui, 4, 1, "D:\\ComfyUI\\custom_nodes", true);
                    plugin_installed_footer(ui, 0, 0, "D:\\ComfyUI\\custom_nodes", false);
                });
            },
        );
        let text = rendered_text(&output);
        for needle in [
            "共 5 个仓库 · 已安装 4 个插件",
            "安装位置：D:\\ComfyUI\\custom_nodes",
            "已安装 4 个插件 · 扫描目录 D:\\ComfyUI\\custom_nodes",
            "已安装 4 个插件 · 匹配 1 个 · 扫描目录 D:\\ComfyUI\\custom_nodes",
            "Python：已配置",
            "Python：未配置",
        ] {
            assert!(text.contains(needle), "missing {needle:?} in {text:?}");
        }
    }

    #[test]
    fn plugin_empty_state_renders() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let output = ctx.run(egui::RawInput::default(), |ctx| {
            egui::CentralPanel::default().show(ctx, |ui| {
                plugin_empty_state(ui, "搜索 ComfyUI 插件", "输入关键词搜索仓库。");
            });
        });
        let text = rendered_text(&output);
        assert!(
            text.contains("搜索 ComfyUI 插件"),
            "title missing: {text:?}"
        );
        assert!(
            text.contains("输入关键词搜索仓库。"),
            "description missing: {text:?}"
        );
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
                        let result = plugin_repository_row(ui, &repo, false, true);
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
    fn plugin_search_field_keeps_text_inside_visible_outer_border() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(900.0, 600.0));
        let mut query = "repository".to_owned();
        let mut field_rect = None;
        let output = ctx.run(
            egui::RawInput {
                screen_rect: Some(screen),
                ..Default::default()
            },
            |ctx| {
                egui::CentralPanel::default().show(ctx, |ui| {
                    let field = plugin_search_field(
                        ui,
                        "plugin_search_field",
                        &mut query,
                        420.0,
                        "关键词或 GitHub / GitLab 仓库地址",
                    );
                    field_rect = Some(field.rect);
                });
            },
        );
        let field_rect = field_rect.expect("search field rendered");
        assert!(
            field_rect.height() < 30.0 && field_rect.height() > 10.0,
            "internal text area should be one line tall: {field_rect:?}"
        );
        let outer = output
            .shapes
            .iter()
            .find_map(|clipped| match &clipped.shape {
                egui::epaint::Shape::Rect(rect)
                    if rect.stroke.width >= 0.9
                        && (rect.rect.width() - 420.0).abs() < 1.0
                        && (rect.rect.height() - 38.0).abs() < 1.0 =>
                {
                    Some((rect.rect, rect.stroke.color))
                }
                _ => None,
            });
        let (outer_rect, border) = outer.expect("outer input border rendered");
        assert_eq!(
            border,
            crate::theme::border(false),
            "outer border should use the default theme border"
        );
        assert!(
            field_rect.left() - outer_rect.left() >= 30.0,
            "text should start after the search icon: field {field_rect:?}, outer {outer_rect:?}"
        );
        assert!(
            outer_rect.contains_rect(field_rect),
            "text should stay inside the outer border: field {field_rect:?}, outer {outer_rect:?}"
        );
        assert!(
            (field_rect.center().y - outer_rect.center().y).abs() < 1.0,
            "text area should be vertically centered in the input: field {field_rect:?}, outer {outer_rect:?}"
        );
    }

    #[test]
    fn plugin_search_field_click_places_cursor_at_clicked_character() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(900.0, 600.0));
        let mut query = "abcdef".to_owned();
        let render = |query: &mut String, events: Vec<egui::Event>| {
            let mut field_id = None;
            let output = ctx.run(
                egui::RawInput {
                    screen_rect: Some(screen),
                    events,
                    ..Default::default()
                },
                |ctx| {
                    egui::CentralPanel::default().show(ctx, |ui| {
                        let field = plugin_search_field(
                            ui,
                            "plugin_search_field",
                            query,
                            420.0,
                            "关键词或 GitHub / GitLab 仓库地址",
                        );
                        field_id = Some(field.id);
                    });
                },
            );
            (field_id.expect("search field rendered"), output)
        };
        let (id, output) = render(&mut query, Vec::new());
        let (pos, galley) = output
            .shapes
            .iter()
            .find_map(|clipped| match &clipped.shape {
                egui::epaint::Shape::Text(shape) if shape.galley.text() == "abcdef" => {
                    Some((shape.pos, shape.galley.clone()))
                }
                _ => None,
            })
            .expect("query text rendered");
        // 在文字行偏下处点击第 3 个字符（'c'）左侧，光标应落在索引 2，
        // 而不是因为垂直偏移被 egui 判到行首或行尾。
        let cursor_before = galley.pos_from_ccursor(egui::text::CCursor::new(2));
        let click = egui::pos2(
            pos.x + cursor_before.min.x + 1.0,
            pos.y + galley.size().y - 1.0,
        );
        for events in pointer_click_events(click) {
            let _ = render(&mut query, events);
        }
        let state = egui::text_edit::TextEditState::load(&ctx, id).expect("text edit state stored");
        let range = state.cursor.char_range().expect("cursor range was set");
        assert_eq!(
            range.primary.index, 2,
            "clicking near the third character should place the cursor at index 2: {range:?}"
        );
        assert_eq!(
            range.secondary.index, 2,
            "click should not create a selection"
        );

        // 从第 2 个字符拖到第 5 个字符，拖动期间同样应按文字行坐标映射。
        let drag_y = pos.y + galley.size().y - 1.0;
        let start = egui::pos2(
            pos.x + galley.pos_from_ccursor(egui::text::CCursor::new(1)).min.x + 1.0,
            drag_y,
        );
        let end = egui::pos2(
            pos.x + galley.pos_from_ccursor(egui::text::CCursor::new(4)).min.x + 1.0,
            drag_y,
        );
        let button_at = |pointer: egui::Pos2, pressed| egui::Event::PointerButton {
            pos: pointer,
            button: egui::PointerButton::Primary,
            pressed,
            modifiers: egui::Modifiers::default(),
        };
        for events in [
            vec![egui::Event::PointerMoved(start)],
            vec![button_at(start, true)],
            vec![egui::Event::PointerMoved(end)],
            vec![egui::Event::PointerMoved(end)],
            vec![button_at(end, false)],
        ] {
            let _ = render(&mut query, events);
        }
        let state = egui::text_edit::TextEditState::load(&ctx, id).expect("text edit state stored");
        let range = state.cursor.char_range().expect("drag selection was set");
        let selected = (
            range.primary.index.min(range.secondary.index),
            range.primary.index.max(range.secondary.index),
        );
        assert_eq!(
            selected,
            (1, 4),
            "dragging across characters 1..4 should select that range: {range:?}"
        );
    }

    #[test]
    fn plugin_status_messages_keep_results_and_errors() {
        let mut manager = plugins::Manager::default();
        manager.message = Some("找到 3 个仓库".into());
        assert_eq!(plugin_status_message(&manager), None);
        manager.busy = true;
        manager.searching = true;
        manager.message = Some("正在搜索插件…".into());
        assert_eq!(plugin_status_message(&manager), None);
        manager.message = Some("正在执行 Git 操作…".into());
        assert_eq!(plugin_status_message(&manager), Some("正在执行 Git 操作…"));
        manager.searching = false;
        manager.busy = false;
        manager.message = Some("插件已卸载".into());
        assert_eq!(plugin_status_message(&manager), Some("插件已卸载"));
        manager.message = Some("操作失败：权限不足".into());
        assert_eq!(plugin_status_message(&manager), Some("操作失败：权限不足"));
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
                        "优先平台" => label = Some(shape.pos),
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

        for width in [900.0_f32, 400.0] {
            let (label, combo) = positions(width, &mut priority);
            assert!(
                label.y < combo.y,
                "label sits above the combo at width {width}"
            );
            assert!(
                label.x <= combo.x + 1.0 && combo.x - label.x < 24.0,
                "label and combo share a left edge at width {width}: {label:?} vs {combo:?}"
            );
        }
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
        let idle = concurrency_combo_harness(&ctx, &mut value, Vec::new());
        assert!(
            rendered_text(&idle).contains("4 个任务"),
            "combo shows the current value with unit"
        );
        let opened = concurrency_combo_harness(&ctx, &mut value, Vec::new());
        for option in 1..=8 {
            assert!(
                text_center(&opened, &format!("{option} 个任务")).is_some(),
                "dropdown should list {option} 个任务"
            );
        }
        let eight = text_center(&opened, "8 个任务").expect("dropdown should list 8 个任务");
        for events in pointer_click_events(eight) {
            concurrency_combo_harness(&ctx, &mut value, events);
        }
        assert_eq!(value, 8);
        let idle = concurrency_combo_harness(&ctx, &mut value, Vec::new());
        assert!(rendered_text(&idle).contains("8 个任务"));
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

    struct SettingsFixture {
        settings: settings::Settings,
        credentials: search::Credentials,
        status: [credentials::CredentialStatus; 3],
        show: [bool; 3],
        message: Option<String>,
        log_view: Option<Result<String, String>>,
        can_choose_path: bool,
    }

    impl SettingsFixture {
        fn new() -> Self {
            Self {
                settings: settings::Settings::default(),
                credentials: search::Credentials::default(),
                status: [credentials::CredentialStatus::NotSet; 3],
                show: [false; 3],
                message: None,
                log_view: None,
                can_choose_path: true,
            }
        }

        fn run_at(
            &mut self,
            ctx: &egui::Context,
            width: f32,
            height: f32,
            events: Vec<egui::Event>,
        ) -> (egui::FullOutput, SettingsPanelActions) {
            let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(width, height));
            let mut actions = SettingsPanelActions::default();
            let output = ctx.run(
                egui::RawInput {
                    screen_rect: Some(screen),
                    events,
                    ..Default::default()
                },
                |ctx| {
                    egui::CentralPanel::default()
                        .frame(egui::Frame::central_panel(&ctx.style()).inner_margin(24))
                        .show(ctx, |ui| {
                            egui::ScrollArea::vertical()
                                .id_salt("settings_content")
                                .auto_shrink([false, true])
                                .show(ui, |ui| {
                                    let mut state = SettingsPanel {
                                        settings: &mut self.settings,
                                        credentials: &mut self.credentials,
                                        credential_status: &mut self.status,
                                        show_credential: &mut self.show,
                                        credential_message: &mut self.message,
                                        log_view: &mut self.log_view,
                                        can_choose_path: self.can_choose_path,
                                        actions: SettingsPanelActions::default(),
                                    };
                                    actions = settings_panel(ui, &mut state);
                                });
                        });
                },
            );
            (output, actions)
        }
    }

    fn click_settings_target(
        fixture: &mut SettingsFixture,
        ctx: &egui::Context,
        width: f32,
        height: f32,
        target: &str,
    ) -> SettingsPanelActions {
        let output = fixture.run_at(ctx, width, height, Vec::new()).0;
        let center =
            text_center(&output, target).unwrap_or_else(|| panic!("{target} should be rendered"));
        let mut actions = SettingsPanelActions::default();
        for events in pointer_click_events(center) {
            actions = fixture.run_at(ctx, width, height, events).1;
        }
        actions
    }

    #[test]
    fn settings_panel_renders_mock_copy() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut fixture = SettingsFixture::new();
        let (output, _) = fixture.run_at(&ctx, 1100.0, 1700.0, Vec::new());
        let text = rendered_text(&output);
        for expected in [
            "设置",
            "文件保存与来源",
            "设置模型文件默认保存位置，并选择 Hugging Face 官方站点或镜像。",
            "默认保存目录",
            "Hugging Face 下载源",
            "Hugging Face 官网",
            "搜索平台",
            "选择参与搜索的平台，并设置结果优先级。",
            "显示平台",
            "优先平台",
            "ComfyUI 环境",
            "设置插件安装目录和用于依赖安装的 Python。",
            "ComfyUI 根目录",
            "ComfyUI Python 路径",
            "自动安装 ComfyUI 依赖",
            "Git 代理",
            "下载并发",
            "控制同时下载的任务数量与单文件分块线程数。",
            "同时活动任务数",
            "单文件分块线程数",
            "3 个任务",
            "4 线程",
            "访问凭据",
            "令牌经 Windows DPAPI 加密保存在本机，不写入日志与任务历史。",
            "Hugging Face Token",
            "魔塔 Token",
            "Civitai API Key",
            "保存凭据",
            "重新验证",
            "界面外观",
            "在亮色与暗色主题之间切换，模拟真实桌面窗口效果。",
            "亮色",
            "暗色",
            "日志与诊断",
            "日志只追加不覆盖，不记录令牌、密码等敏感信息。",
            "打开日志目录",
            "查看最近日志",
        ] {
            assert!(
                text.contains(expected),
                "settings panel should render {expected:?}"
            );
        }
        assert_eq!(
            text.matches("未设置").count(),
            3,
            "three credentials start unset"
        );
        for old in [
            "优先显示",
            "同时下载文件数",
            "选择 Python…",
            "切换到深色主题",
            "模型搜索平台",
            "关于此模拟界面",
        ] {
            assert!(!text.contains(old), "old copy {old:?} should be gone");
        }
    }

    #[test]
    fn credential_status_chips_use_short_mock_labels() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(900.0, 120.0));
        let output = ctx.run(
            egui::RawInput {
                screen_rect: Some(screen),
                ..Default::default()
            },
            |ctx| {
                egui::CentralPanel::default().show(ctx, |ui| {
                    ui.horizontal(|ui| {
                        for status in [
                            credentials::CredentialStatus::NotSet,
                            credentials::CredentialStatus::Checking,
                            credentials::CredentialStatus::NeedsValidation,
                            credentials::CredentialStatus::Valid,
                            credentials::CredentialStatus::Invalid,
                            credentials::CredentialStatus::Unavailable,
                        ] {
                            credential_status_chip(ui, status);
                        }
                    });
                });
            },
        );
        let text = rendered_text(&output);
        for label in [
            "未设置",
            "验证中…",
            "已修改 · 未保存",
            "有效",
            "无效",
            "暂时无法验证",
        ] {
            assert!(
                text.contains(label),
                "missing credential chip label {label:?}"
            );
        }
    }

    #[test]
    fn settings_switch_row_toggles_on_click() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(360.0, 120.0));
        let mut value = false;
        let render = |events: Vec<egui::Event>, value: &mut bool| {
            let _ = ctx.run(
                egui::RawInput {
                    screen_rect: Some(screen),
                    events,
                    ..Default::default()
                },
                |ctx| {
                    egui::CentralPanel::default().show(ctx, |ui| {
                        let rect = egui::Rect::from_min_size(
                            egui::pos2(20.0, 20.0),
                            egui::vec2(300.0, 60.0),
                        );
                        ui.scope_builder(egui::UiBuilder::new().max_rect(rect), |ui| {
                            settings_switch_row(
                                ui,
                                "Git 代理",
                                "仅对插件 Git 子进程生效，不修改全局 git 配置",
                                value,
                            );
                        });
                    });
                },
            );
        };
        render(Vec::new(), &mut value);
        let switch = egui::pos2(302.0, 39.0);
        for events in pointer_click_events(switch) {
            render(events, &mut value);
        }
        assert!(value, "clicking the switch turns it on");
        for events in pointer_click_events(switch) {
            render(events, &mut value);
        }
        assert!(!value, "clicking the switch again turns it off");
    }

    #[test]
    fn settings_switch_row_aligns_switch_to_right_edge() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(600.0, 160.0));
        let mut value = false;
        let output = ctx.run(
            egui::RawInput {
                screen_rect: Some(screen),
                ..Default::default()
            },
            |ctx| {
                egui::CentralPanel::default().show(ctx, |ui| {
                    let rect =
                        egui::Rect::from_min_size(egui::pos2(20.0, 20.0), egui::vec2(500.0, 60.0));
                    ui.scope_builder(egui::UiBuilder::new().max_rect(rect), |ui| {
                        settings_switch_row(
                            ui,
                            "自动安装 ComfyUI 依赖",
                            "克隆成功后若存在 requirements.txt 自动执行 pip 安装",
                            &mut value,
                        );
                    });
                });
            },
        );
        let knob_x = output
            .shapes
            .iter()
            .find_map(|clipped| match &clipped.shape {
                egui::epaint::Shape::Circle(circle) => Some(circle.center.x),
                _ => None,
            })
            .expect("switch knob should be rendered");
        let expected = 20.0 + 500.0 - 36.0 + 10.0;
        assert!(
            (knob_x - expected).abs() < 1.0,
            "switch should sit on the right edge: knob at {knob_x}, expected {expected}"
        );
    }

    #[test]
    fn settings_check_chip_toggles_on_click() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(300.0, 100.0));
        let mut selected = false;
        let render = |events: Vec<egui::Event>, selected: &mut bool| {
            ctx.run(
                egui::RawInput {
                    screen_rect: Some(screen),
                    events,
                    ..Default::default()
                },
                |ctx| {
                    egui::CentralPanel::default().show(ctx, |ui| {
                        settings_check_chip(ui, "Hugging Face", selected);
                    });
                },
            )
        };
        let output = render(Vec::new(), &mut selected);
        let center =
            text_center(&output, "Hugging Face").expect("platform chip should be rendered");
        for events in pointer_click_events(center) {
            render(events, &mut selected);
        }
        assert!(selected, "clicking the chip toggles it on");
    }

    #[test]
    fn git_proxy_default_fills_when_enabled() {
        let mut settings = settings::Settings {
            git_proxy_enabled: true,
            git_proxy: "  ".into(),
            ..Default::default()
        };
        ensure_git_proxy_default(&mut settings);
        assert_eq!(settings.git_proxy, "http://127.0.0.1:7890");

        let mut custom = settings::Settings {
            git_proxy_enabled: true,
            git_proxy: "http://10.0.0.2:8080".into(),
            ..Default::default()
        };
        ensure_git_proxy_default(&mut custom);
        assert_eq!(custom.git_proxy, "http://10.0.0.2:8080");

        let mut disabled = settings::Settings {
            git_proxy_enabled: false,
            ..Default::default()
        };
        ensure_git_proxy_default(&mut disabled);
        assert!(disabled.git_proxy.is_empty());
    }

    #[test]
    fn git_proxy_field_shows_only_when_enabled() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut fixture = SettingsFixture::new();
        fixture.settings.git_proxy_enabled = false;
        let (output, _) = fixture.run_at(&ctx, 1100.0, 1700.0, Vec::new());
        assert!(!rendered_text(&output).contains("代理地址"));

        fixture.settings.git_proxy_enabled = true;
        fixture.settings.git_proxy = "http://127.0.0.1:7890".into();
        let (output, _) = fixture.run_at(&ctx, 1100.0, 1700.0, Vec::new());
        let text = rendered_text(&output);
        assert!(text.contains("代理地址"));
        assert!(text.contains("http://127.0.0.1:7890"));
    }

    #[test]
    fn settings_panel_buttons_return_actions() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut fixture = SettingsFixture::new();
        let actions = click_settings_target(&mut fixture, &ctx, 1100.0, 1700.0, "保存凭据");
        assert!(actions.save_credentials);
        let actions = click_settings_target(&mut fixture, &ctx, 1100.0, 1700.0, "重新验证");
        assert!(actions.reverify_credentials);
        let actions = click_settings_target(&mut fixture, &ctx, 1100.0, 1700.0, "打开日志目录");
        assert!(actions.open_log_directory);
        let actions = click_settings_target(&mut fixture, &ctx, 1100.0, 1700.0, "查看最近日志");
        assert!(actions.view_recent_log);
        let actions = click_settings_target(&mut fixture, &ctx, 1100.0, 1700.0, "选择文件…");
        assert_eq!(actions.choose_path, Some(settings::PathField::Python));
        let actions = click_settings_target(&mut fixture, &ctx, 1100.0, 1700.0, "选择目录…");
        assert_eq!(actions.choose_path, Some(settings::PathField::Downloads));
    }

    #[test]
    fn settings_panel_logs_preview_and_close() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut fixture = SettingsFixture::new();
        fixture.log_view = Some(Ok("line one".into()));
        let (output, _) = fixture.run_at(&ctx, 1100.0, 1700.0, Vec::new());
        let text = rendered_text(&output);
        assert!(text.contains("line one"));
        assert!(text.contains("关闭日志预览"));
    }

    #[test]
    fn settings_cards_use_two_columns_when_wide_and_single_column_when_narrow() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut fixture = SettingsFixture::new();
        let mut stable_rights = Vec::new();
        for _ in 0..4 {
            let (output, _) = fixture.run_at(&ctx, 1100.0, 1800.0, Vec::new());
            let rects = card_border_rects(&output);
            assert_eq!(rects.len(), 7, "expected seven settings cards: {rects:?}");
            let left = &rects[0..4];
            let right = &rects[4..7];
            let left_edge = left[0].left();
            let left_right = left[0].right();
            for rect in left {
                assert!(
                    (rect.left() - left_edge).abs() < 0.5,
                    "left cards align: {left:?}"
                );
                assert!(
                    (rect.right() - left_right).abs() < 0.5,
                    "left cards share width: {left:?}"
                );
            }
            let right_edge = right[0].left();
            let right_right = right[0].right();
            for rect in right {
                assert!(
                    (rect.left() - right_edge).abs() < 0.5,
                    "right cards align: {right:?}"
                );
                assert!(
                    (rect.right() - right_right).abs() < 0.5,
                    "right cards share width: {right:?}"
                );
            }
            assert!(
                right_edge > left_right,
                "right column sits to the right of the left column"
            );
            assert!(
                (left_right - left_edge - (right_right - right_edge)).abs() < 1.0,
                "columns have equal width: left {left:?} right {right:?}"
            );
            assert!(
                right_right <= 1100.0 - 24.0 + 0.6,
                "cards stay inside the panel: {right_right}"
            );
            assert!(left[0].top() < left[1].top() && right[0].top() < right[1].top());
            stable_rights.push((left_edge, left_right, right_edge, right_right));
        }
        for pair in stable_rights.windows(2) {
            assert_eq!(
                pair[0], pair[1],
                "card geometry must not drift across frames"
            );
        }

        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut fixture = SettingsFixture::new();
        let (output, _) = fixture.run_at(&ctx, 700.0, 2400.0, Vec::new());
        let rects = card_border_rects(&output);
        assert_eq!(rects.len(), 7, "expected seven stacked cards: {rects:?}");
        let first = rects[0];
        for rect in &rects {
            assert!(
                (rect.left() - first.left()).abs() < 0.5,
                "single column shares left edge: {rects:?}"
            );
            assert!(
                (rect.right() - first.right()).abs() < 0.5,
                "single column shares width: {rects:?}"
            );
            assert!(
                rect.right() <= 700.0 - 24.0 + 0.6,
                "card stays inside narrow panel: {rect:?}"
            );
        }
        for pair in rects.windows(2) {
            assert!(
                pair[0].bottom() <= pair[1].top() + 0.5,
                "cards stack in order: {rects:?}"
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
