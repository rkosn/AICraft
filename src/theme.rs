use eframe::egui::{self, Color32, Stroke};

// 暗色主题色板（对齐 design-mock/styles.css 中的 data-theme="dark"）。
const DARK_CANVAS: Color32 = Color32::from_rgb(15, 22, 35); // #0f1623
const DARK_CANVAS_DEEP: Color32 = Color32::from_rgb(10, 16, 25); // #0a1019
const DARK_SIDEBAR: Color32 = Color32::from_rgb(11, 17, 27); // #0b111b
const DARK_SURFACE: Color32 = Color32::from_rgb(18, 27, 41); // #121b29
const DARK_SURFACE_2: Color32 = Color32::from_rgb(22, 33, 49); // #162131
const DARK_SURFACE_3: Color32 = Color32::from_rgb(27, 41, 60); // #1b293c
const DARK_INPUT: Color32 = Color32::from_rgb(13, 21, 34); // #0d1522
const DARK_BORDER: Color32 = Color32::from_rgb(36, 46, 61);
const DARK_BORDER_STRONG: Color32 = Color32::from_rgb(52, 62, 78);
const DARK_TEXT: Color32 = Color32::from_rgb(231, 238, 248); // #e7eef8
const DARK_TEXT_2: Color32 = Color32::from_rgb(154, 172, 195); // #9aacc3
const DARK_TEXT_3: Color32 = Color32::from_rgb(108, 127, 153); // #6c7f99
const DARK_ACCENT: Color32 = Color32::from_rgb(76, 141, 255); // #4c8dff
const DARK_ACCENT_SOFT: Color32 = Color32::from_rgb(26, 43, 71);
const DARK_ACCENT_BORDER: Color32 = Color32::from_rgb(40, 70, 122);
const DARK_ROW_HOVER: Color32 = Color32::from_rgb(31, 46, 68);
const DARK_ROW_SELECTED: Color32 = Color32::from_rgb(26, 43, 71);
const DARK_LOG_BG: Color32 = Color32::from_rgb(10, 17, 28); // #0a111c

// 亮色主题色板（对齐 data-theme="light"）。
const LIGHT_CANVAS: Color32 = Color32::from_rgb(244, 246, 250); // #f4f6fa
const LIGHT_CANVAS_DEEP: Color32 = Color32::from_rgb(233, 237, 244); // #e9edf4
const LIGHT_SIDEBAR: Color32 = Color32::from_rgb(238, 242, 248); // #eef2f8
const LIGHT_SURFACE: Color32 = Color32::from_rgb(255, 255, 255);
const LIGHT_SURFACE_2: Color32 = Color32::from_rgb(247, 249, 252); // #f7f9fc
const LIGHT_SURFACE_3: Color32 = Color32::from_rgb(237, 242, 249); // #edf2f9
const LIGHT_INPUT: Color32 = Color32::from_rgb(255, 255, 255);
const LIGHT_BORDER: Color32 = Color32::from_rgb(220, 227, 238); // #dce3ee
const LIGHT_BORDER_STRONG: Color32 = Color32::from_rgb(196, 207, 223); // #c4cfdf
const LIGHT_TEXT: Color32 = Color32::from_rgb(23, 34, 51); // #172233
const LIGHT_TEXT_2: Color32 = Color32::from_rgb(88, 106, 129); // #586a81
const LIGHT_TEXT_3: Color32 = Color32::from_rgb(130, 146, 167); // #8292a7
const LIGHT_ACCENT: Color32 = Color32::from_rgb(47, 111, 235); // #2f6feb
const LIGHT_ACCENT_SOFT: Color32 = Color32::from_rgb(233, 240, 254);
const LIGHT_ACCENT_BORDER: Color32 = Color32::from_rgb(173, 199, 248);
const LIGHT_ROW_HOVER: Color32 = Color32::from_rgb(232, 238, 247);
const LIGHT_ROW_SELECTED: Color32 = Color32::from_rgb(236, 242, 253);
const LIGHT_LOG_BG: Color32 = Color32::from_rgb(240, 244, 250); // #f0f4fa

fn pick(dark: bool, dark_color: Color32, light_color: Color32) -> Color32 {
    if dark {
        dark_color
    } else {
        light_color
    }
}

/// 品牌强调色（暗色主题主色；主按钮、选中指示等使用）。
#[cfg(test)]
pub fn accent() -> Color32 {
    DARK_ACCENT
}

pub fn accent_for(dark: bool) -> Color32 {
    pick(dark, DARK_ACCENT, LIGHT_ACCENT)
}

pub fn accent_soft(dark: bool) -> Color32 {
    pick(dark, DARK_ACCENT_SOFT, LIGHT_ACCENT_SOFT)
}

pub fn accent_border(dark: bool) -> Color32 {
    pick(dark, DARK_ACCENT_BORDER, LIGHT_ACCENT_BORDER)
}

pub fn canvas(dark: bool) -> Color32 {
    pick(dark, DARK_CANVAS, LIGHT_CANVAS)
}

pub fn canvas_deep(dark: bool) -> Color32 {
    pick(dark, DARK_CANVAS_DEEP, LIGHT_CANVAS_DEEP)
}

pub fn sidebar(dark: bool) -> Color32 {
    pick(dark, DARK_SIDEBAR, LIGHT_SIDEBAR)
}

pub fn surface(dark: bool) -> Color32 {
    pick(dark, DARK_SURFACE, LIGHT_SURFACE)
}

pub fn surface2(dark: bool) -> Color32 {
    pick(dark, DARK_SURFACE_2, LIGHT_SURFACE_2)
}

pub fn surface3(dark: bool) -> Color32 {
    pick(dark, DARK_SURFACE_3, LIGHT_SURFACE_3)
}

pub fn input_bg(dark: bool) -> Color32 {
    pick(dark, DARK_INPUT, LIGHT_INPUT)
}

pub fn border(dark: bool) -> Color32 {
    pick(dark, DARK_BORDER, LIGHT_BORDER)
}

pub fn border_strong(dark: bool) -> Color32 {
    pick(dark, DARK_BORDER_STRONG, LIGHT_BORDER_STRONG)
}

pub fn text(dark: bool) -> Color32 {
    pick(dark, DARK_TEXT, LIGHT_TEXT)
}

pub fn text2(dark: bool) -> Color32 {
    pick(dark, DARK_TEXT_2, LIGHT_TEXT_2)
}

pub fn text3(dark: bool) -> Color32 {
    pick(dark, DARK_TEXT_3, LIGHT_TEXT_3)
}

pub fn table_header(dark: bool) -> Color32 {
    surface2(dark)
}

pub fn table_header_text(dark: bool) -> Color32 {
    text3(dark)
}

#[allow(dead_code)]
pub fn table_stripe(dark: bool) -> Color32 {
    pick(
        dark,
        Color32::from_rgb(22, 31, 45),
        Color32::from_rgb(251, 251, 252),
    )
}

pub fn table_selected(dark: bool) -> Color32 {
    pick(dark, DARK_ROW_SELECTED, LIGHT_ROW_SELECTED)
}

pub fn table_hover(dark: bool) -> Color32 {
    pick(dark, DARK_ROW_HOVER, LIGHT_ROW_HOVER)
}

pub fn row_divider(dark: bool) -> Color32 {
    border(dark)
}

pub fn plugin_log_bg(dark: bool) -> Color32 {
    pick(dark, DARK_LOG_BG, LIGHT_LOG_BG)
}

pub fn plugin_log_border(dark: bool) -> Color32 {
    border(dark)
}

pub fn plugin_log_text(dark: bool) -> Color32 {
    pick(
        dark,
        Color32::from_rgb(169, 192, 220),
        Color32::from_rgb(51, 70, 94),
    )
}

pub fn success(dark: bool) -> Color32 {
    pick(
        dark,
        Color32::from_rgb(63, 207, 142),
        Color32::from_rgb(18, 138, 88),
    )
}

pub fn success_soft(dark: bool) -> Color32 {
    pick(
        dark,
        Color32::from_rgb(24, 50, 54),
        Color32::from_rgb(232, 244, 238),
    )
}

pub fn danger(dark: bool) -> Color32 {
    pick(
        dark,
        Color32::from_rgb(244, 112, 103),
        Color32::from_rgb(197, 58, 49),
    )
}

pub fn danger_soft(dark: bool) -> Color32 {
    pick(
        dark,
        Color32::from_rgb(47, 38, 49),
        Color32::from_rgb(250, 235, 233),
    )
}

pub fn warning(dark: bool) -> Color32 {
    pick(
        dark,
        Color32::from_rgb(231, 179, 76),
        Color32::from_rgb(168, 107, 12),
    )
}

pub fn warning_soft(dark: bool) -> Color32 {
    pick(
        dark,
        Color32::from_rgb(48, 48, 46),
        Color32::from_rgb(247, 240, 228),
    )
}

pub fn info(dark: bool) -> Color32 {
    pick(
        dark,
        Color32::from_rgb(87, 196, 255),
        Color32::from_rgb(11, 116, 184),
    )
}

pub fn marquee_fill() -> Color32 {
    // Windows Explorer style translucent blue drag rectangle.
    Color32::from_rgba_unmultiplied(0, 120, 212, 48)
}

pub fn marquee_stroke() -> Color32 {
    Color32::from_rgb(0, 120, 212)
}

pub fn style(ctx: &egui::Context, dark: bool) -> egui::Style {
    let mut style = (*ctx.style()).clone();
    let mut visuals = if dark {
        egui::Visuals::dark()
    } else {
        egui::Visuals::light()
    };
    let canvas = canvas(dark);
    let surface = surface(dark);
    let border = border(dark);
    let border_strong = border_strong(dark);
    let ink = text(dark);
    let accent = accent_for(dark);
    visuals.panel_fill = canvas;
    visuals.faint_bg_color = surface2(dark);
    visuals.window_fill = surface;
    visuals.extreme_bg_color = input_bg(dark);
    visuals.code_bg_color = plugin_log_bg(dark);
    visuals.override_text_color = None;
    visuals.selection.bg_fill = accent;
    visuals.selection.stroke = Stroke::new(1.0_f32, Color32::WHITE);
    visuals.hyperlink_color = accent;
    visuals.window_stroke = Stroke::new(1.0_f32, border_strong);
    visuals.widgets.noninteractive.bg_fill = surface;
    visuals.widgets.noninteractive.weak_bg_fill = surface;
    visuals.widgets.noninteractive.bg_stroke = Stroke::new(1.0_f32, border);
    visuals.widgets.inactive.bg_fill = surface;
    visuals.widgets.inactive.weak_bg_fill = surface;
    visuals.widgets.inactive.bg_stroke = Stroke::new(1.0_f32, border_strong);
    visuals.widgets.hovered.bg_fill = surface3(dark);
    visuals.widgets.hovered.weak_bg_fill = surface3(dark);
    visuals.widgets.hovered.bg_stroke = Stroke::new(1.0_f32, border_strong);
    visuals.widgets.active.bg_fill = accent;
    visuals.widgets.active.weak_bg_fill = accent;
    for widget in [
        &mut visuals.widgets.noninteractive,
        &mut visuals.widgets.inactive,
        &mut visuals.widgets.hovered,
        &mut visuals.widgets.active,
    ] {
        widget.corner_radius = egui::CornerRadius::same(8);
        widget.fg_stroke = Stroke::new(1.0_f32, ink);
    }
    style.visuals = visuals;
    style.spacing.item_spacing = egui::vec2(8.0, 8.0);
    style.spacing.button_padding = egui::vec2(12.0, 7.0);
    style.spacing.window_margin = egui::Margin::same(16);
    style
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn themes_keep_distinct_surfaces() {
        let ctx = egui::Context::default();
        let light = style(&ctx, false);
        let dark = style(&ctx, true);
        assert!(!light.visuals.dark_mode);
        assert!(dark.visuals.dark_mode);
        assert_ne!(light.visuals.panel_fill, dark.visuals.panel_fill);
        assert_ne!(sidebar(false), light.visuals.panel_fill);
        assert_ne!(sidebar(true), dark.visuals.panel_fill);
        assert_ne!(light.visuals.widgets.active.fg_stroke.color, Color32::WHITE);
        for dark in [false, true] {
            assert_ne!(table_header(dark), table_stripe(dark));
            assert_ne!(table_selected(dark), table_stripe(dark));
            assert_ne!(table_selected(dark), table_hover(dark));
            assert_ne!(table_hover(dark), table_stripe(dark));
            assert_ne!(row_divider(dark), Color32::WHITE);
            assert_ne!(row_divider(dark), table_selected(dark));
            let visuals = style(&ctx, dark).visuals;
            assert_ne!(plugin_log_bg(dark), visuals.panel_fill);
            assert_ne!(plugin_log_bg(dark), visuals.window_fill);
            assert_ne!(plugin_log_border(dark), plugin_log_bg(dark));
            assert_ne!(success(dark), danger(dark));
            assert_ne!(success(dark), warning(dark));
            assert_ne!(danger(dark), warning(dark));
        }
        assert_eq!(marquee_fill().a(), 48);
        assert_ne!(marquee_stroke(), Color32::WHITE);
        assert_ne!(marquee_fill(), marquee_stroke());
    }

    #[test]
    fn palette_matches_design_mock_tokens() {
        let ctx = egui::Context::default();
        // 暗色：画布、侧栏、卡片、强调色与模拟稿一致。
        assert_eq!(accent(), Color32::from_rgb(76, 141, 255));
        assert_eq!(accent_for(true), accent());
        assert_eq!(canvas(true), Color32::from_rgb(15, 22, 35));
        assert_eq!(canvas_deep(true), Color32::from_rgb(10, 16, 25));
        assert_eq!(sidebar(true), Color32::from_rgb(11, 17, 27));
        assert_eq!(surface(true), Color32::from_rgb(18, 27, 41));
        assert_eq!(surface2(true), Color32::from_rgb(22, 33, 49));
        assert_eq!(text(true), Color32::from_rgb(231, 238, 248));
        assert_eq!(text2(true), Color32::from_rgb(154, 172, 195));
        assert_eq!(text3(true), Color32::from_rgb(108, 127, 153));
        // 亮色：默认浅色主题使用更深的蓝与白色卡片。
        assert_eq!(canvas(false), Color32::from_rgb(244, 246, 250));
        assert_eq!(surface(false), Color32::WHITE);
        assert_eq!(accent_for(false), Color32::from_rgb(47, 111, 235));
        assert_ne!(accent_for(false), accent_for(true));
        // 各层表面互不相同，保证卡片、输入框与背景可区分。
        for dark in [false, true] {
            let layers = [
                canvas(dark),
                canvas_deep(dark),
                sidebar(dark),
                surface(dark),
                surface2(dark),
                surface3(dark),
                input_bg(dark),
                table_selected(dark),
                table_hover(dark),
                plugin_log_bg(dark),
            ];
            for (i, a) in layers.iter().enumerate() {
                for b in &layers[i + 1..] {
                    // 允许个别层同色（如亮色输入框与卡片同为白色）。
                    if !(dark
                        || (*a == LIGHT_SURFACE && *b == LIGHT_INPUT)
                        || (*b == LIGHT_SURFACE && *a == LIGHT_INPUT))
                    {
                        assert_ne!(a, b, "layers should be distinguishable: {layers:?}");
                    }
                }
            }
            assert_eq!(table_header(dark), surface2(dark));
            assert_eq!(table_header_text(dark), text3(dark));
            assert_ne!(accent_soft(dark), surface(dark));
            assert_ne!(accent_border(dark), border(dark));
            assert_ne!(success_soft(dark), surface(dark));
            assert_ne!(danger_soft(dark), surface(dark));
            assert_ne!(warning_soft(dark), surface(dark));
            assert_ne!(plugin_log_text(dark), text(dark));
            let visuals = style(&ctx, dark).visuals;
            assert_eq!(visuals.panel_fill, canvas(dark));
            assert_eq!(visuals.window_fill, surface(dark));
            assert_eq!(visuals.extreme_bg_color, input_bg(dark));
            assert_eq!(visuals.widgets.noninteractive.bg_stroke.color, border(dark));
            assert_eq!(visuals.selection.bg_fill, accent_for(dark));
            assert_eq!(visuals.hyperlink_color, accent_for(dark));
            assert!(visuals.widgets.hovered.bg_fill != visuals.widgets.inactive.bg_fill);
            assert_eq!(
                visuals.widgets.inactive.corner_radius,
                egui::CornerRadius::same(8)
            );
        }
    }
}
