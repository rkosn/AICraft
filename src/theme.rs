use eframe::egui::{self, Color32, Stroke};

pub fn accent() -> Color32 {
    Color32::from_rgb(24, 105, 125)
}

pub fn table_header(dark: bool) -> Color32 {
    if dark {
        Color32::from_rgb(48, 65, 78)
    } else {
        Color32::from_rgb(49, 72, 88)
    }
}

pub fn table_stripe(dark: bool) -> Color32 {
    if dark {
        Color32::from_rgb(39, 45, 53)
    } else {
        Color32::from_rgb(228, 237, 243)
    }
}

pub fn table_selected(dark: bool) -> Color32 {
    if dark {
        Color32::from_rgb(37, 72, 83)
    } else {
        Color32::from_rgb(207, 230, 237)
    }
}

pub fn table_hover(dark: bool) -> Color32 {
    if dark {
        Color32::from_rgb(46, 57, 67)
    } else {
        Color32::from_rgb(219, 233, 239)
    }
}

pub fn row_divider(dark: bool) -> Color32 {
    if dark {
        Color32::from_rgb(88, 102, 115)
    } else {
        Color32::from_rgb(174, 190, 201)
    }
}

pub fn plugin_log_bg(dark: bool) -> Color32 {
    if dark {
        Color32::from_rgb(22, 28, 34)
    } else {
        Color32::from_rgb(227, 236, 242)
    }
}

pub fn plugin_log_border(dark: bool) -> Color32 {
    if dark {
        Color32::from_rgb(74, 92, 106)
    } else {
        Color32::from_rgb(156, 180, 195)
    }
}

pub fn success(dark: bool) -> Color32 {
    if dark {
        Color32::from_rgb(98, 202, 142)
    } else {
        Color32::from_rgb(24, 124, 72)
    }
}

pub fn danger(dark: bool) -> Color32 {
    if dark {
        Color32::from_rgb(244, 130, 120)
    } else {
        Color32::from_rgb(183, 57, 49)
    }
}

pub fn warning(dark: bool) -> Color32 {
    if dark {
        Color32::from_rgb(232, 182, 88)
    } else {
        Color32::from_rgb(164, 104, 14)
    }
}

pub fn marquee_fill() -> Color32 {
    // Windows Explorer style translucent blue drag rectangle.
    Color32::from_rgba_unmultiplied(0, 120, 212, 48)
}

pub fn marquee_stroke() -> Color32 {
    Color32::from_rgb(0, 120, 212)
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
    visuals.faint_bg_color = table_stripe(dark);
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
}
