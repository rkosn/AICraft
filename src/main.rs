#![cfg_attr(target_os = "windows", windows_subsystem = "windows")]

use eframe::egui;

fn main() -> eframe::Result {
    aicraft::settings::log("AICraft 启动");
    let icon = aicraft::application_icon().expect("invalid application icon");
    let options = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_inner_size([1160.0, 760.0])
            .with_min_inner_size([900.0, 600.0])
            .with_icon(icon),
        ..Default::default()
    };
    eframe::run_native(
        "AICraft · AI 工具箱",
        options,
        Box::new(|cc| {
            configure_fonts(&cc.egui_ctx);
            aicraft::window::center_on_startup(cc);
            Ok(Box::new(aicraft::App::default()))
        }),
    )
}

fn configure_fonts(ctx: &egui::Context) {
    let mut fonts = egui::FontDefinitions::default();
    for path in [r"C:\Windows\Fonts\msyh.ttc", r"C:\Windows\Fonts\simsun.ttc"] {
        if let Ok(bytes) = std::fs::read(path) {
            fonts
                .font_data
                .insert("chinese".into(), egui::FontData::from_owned(bytes).into());
            for family in [egui::FontFamily::Proportional, egui::FontFamily::Monospace] {
                fonts
                    .families
                    .entry(family)
                    .or_default()
                    .insert(0, "chinese".into());
            }
            break;
        }
    }
    ctx.set_fonts(fonts);
}
