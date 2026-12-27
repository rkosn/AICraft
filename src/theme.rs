use eframe::egui::{self, Color32, Stroke};

pub fn accent() -> Color32 {
    Color32::from_rgb(24, 105, 125)
}

pub fn sidebar(dark: bool) -> Color32 {
    if dark {
        Color32::from_rgb(25, 29, 34)
    } else {
        Color32::from_rgb(232, 237, 240)
    }
}

pub fn style(ctx: &egui::Context, dark: bool) -> egui::Style {
    let mut style = (*ctx.style()).clone();
    let mut visuals = if dark {
        egui::Visuals::dark()
    } else {
        egui::Visuals::light()
    };
    let canvas = if dark {
        Color32::from_rgb(32, 36, 42)
    } else {
        Color32::from_rgb(248, 249, 250)
    };
    let surface = if dark {
        Color32::from_rgb(40, 45, 52)
    } else {
        Color32::WHITE
    };
    let border = if dark {
        Color32::from_rgb(65, 72, 81)
    } else {
        Color32::from_rgb(211, 218, 223)
    };
    let ink = if dark {
        Color32::from_rgb(231, 236, 241)
    } else {
        Color32::from_rgb(31, 42, 51)
    };
    visuals.panel_fill = canvas;
    visuals.window_fill = surface;
    visuals.override_text_color = None;
    visuals.selection.bg_fill = accent();
    visuals.selection.stroke = Stroke::new(1.0_f32, Color32::WHITE);
    visuals.hyperlink_color = if dark {
        Color32::from_rgb(112, 204, 225)
    } else {
        accent()
    };
    visuals.widgets.noninteractive.bg_fill = surface;
    visuals.widgets.noninteractive.bg_stroke = Stroke::new(1.0_f32, border);
    visuals.widgets.inactive.bg_fill = surface;
    visuals.widgets.inactive.weak_bg_fill = surface;
    visuals.widgets.inactive.bg_stroke = Stroke::new(1.0_f32, border);
    visuals.widgets.hovered.bg_fill = if dark {
        Color32::from_rgb(52, 64, 73)
    } else {
        Color32::from_rgb(221, 234, 239)
    };
    visuals.widgets.active.bg_fill = accent();
    for widget in [
        &mut visuals.widgets.noninteractive,
        &mut visuals.widgets.inactive,
        &mut visuals.widgets.hovered,
        &mut visuals.widgets.active,
    ] {
        widget.corner_radius = egui::CornerRadius::same(6);
        widget.fg_stroke = Stroke::new(1.0_f32, ink);
    }
    visuals.widgets.active.fg_stroke = Stroke::new(1.0_f32, Color32::WHITE);
    style.visuals = visuals;
    style.spacing.item_spacing = egui::vec2(8.0, 8.0);
    style.spacing.button_padding = egui::vec2(12.0, 8.0);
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
    }
}
