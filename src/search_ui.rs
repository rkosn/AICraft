use crate::search::{
    bare_repository, rank_files, start_link_authenticated, start_repository_authenticated,
    start_search_authenticated, ModelFile, SearchHandle, Source,
};
use eframe::egui::{self, Color32, Layout, RichText, Vec2};
use std::collections::{BTreeMap, BTreeSet, HashSet};
use std::time::Duration;

const SEARCH_PLACEHOLDER: &str = "搜索模型名称、仓库、文件名，或粘贴模型链接";
const SEARCH_HELPER: &str =
    "自动识别模型链接、仓库地址或关键词，支持 Hugging Face、魔塔与 Civitai。";

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum QueryKind {
    Repository,
    Link,
    Keyword,
}

fn classify_query(query: &str) -> QueryKind {
    if bare_repository(query) {
        QueryKind::Repository
    } else if query.starts_with("https://") || query.starts_with("http://") {
        QueryKind::Link
    } else {
        QueryKind::Keyword
    }
}

fn source_enabled(source: Source, settings: &crate::settings::Settings) -> bool {
    match source {
        Source::HuggingFace => settings.search_huggingface,
        Source::ModelScope => settings.search_modelscope,
        Source::Civitai => settings.search_civitai,
        Source::Direct => true,
    }
}

fn enabled_repository_sources(settings: &crate::settings::Settings) -> Vec<Source> {
    [
        (Source::HuggingFace, settings.search_huggingface),
        (Source::ModelScope, settings.search_modelscope),
    ]
    .into_iter()
    .filter_map(|(source, enabled)| enabled.then_some(source))
    .collect()
}

/// 仓库浏览只抓取优先平台对应的仓库；优先平台不可用时回退到第一个已启用仓库平台。
fn preferred_repository_source(settings: &crate::settings::Settings) -> Option<Source> {
    let enabled = enabled_repository_sources(settings);
    if enabled.is_empty() {
        return None;
    }
    let preferred = Source::ALL[settings.search_priority.min(2)];
    if enabled.contains(&preferred) {
        Some(preferred)
    } else {
        Some(enabled[0])
    }
}

fn files_for_context_download(
    files: &[ModelFile],
    selected: &HashSet<usize>,
    current: usize,
) -> Vec<ModelFile> {
    let indices: Box<dyn Iterator<Item = usize> + '_> = if selected.contains(&current) {
        Box::new((0..files.len()).filter(|index| selected.contains(index)))
    } else {
        Box::new(std::iter::once(current))
    };
    indices
        .filter_map(|index| files.get(index))
        .cloned()
        .collect()
}

/// 整仓库浏览时，把下载文件放入以仓库名命名的子目录。
fn assign_repository_folder(files: &mut [ModelFile], browse_mode: bool) {
    if !browse_mode {
        return;
    }
    for file in files {
        let folder = file
            .repository
            .rsplit(['/', '\\'])
            .next()
            .map(str::trim)
            .filter(|name| !name.is_empty())
            .map(str::to_owned);
        file.target_subdir = folder;
    }
}

fn encode_path(path: &str) -> String {
    path.split('/')
        .map(|segment| {
            let mut encoded = String::new();
            for byte in segment.bytes() {
                if byte.is_ascii_alphanumeric() || b"-._~".contains(&byte) {
                    encoded.push(byte as char);
                } else {
                    encoded.push_str(&format!("%{byte:02X}"));
                }
            }
            encoded
        })
        .collect::<Vec<_>>()
        .join("/")
}

#[derive(Default)]
pub struct SearchUi {
    query: String,
    submitted: String,
    handle: Option<SearchHandle>,
    files: Vec<ModelFile>,
    completed: usize,
    expected: usize,
    browse_directory: String,
    show_auxiliary: bool,
    browse_mode: bool,
    directory_cache: BTreeMap<String, (Vec<usize>, BTreeSet<String>)>,
    warnings: Vec<String>,
    selected: HashSet<usize>,
    column_widths: Option<[f32; 5]>,
    column_view_width: f32,
    filter_snapshot: Option<(usize, bool, bool, bool)>,
}

impl SearchUi {
    /// 由其他页面（例如工作流依赖页）带入关键词并立即发起搜索。
    pub fn search_for(
        &mut self,
        query: &str,
        settings: &crate::settings::Settings,
        credentials: &crate::search::Credentials,
    ) {
        let query = query.trim().to_owned();
        if query.is_empty() {
            return;
        }
        self.query = query.clone();
        self.submit_query(query, settings, credentials);
    }

    fn submit(
        &mut self,
        settings: &crate::settings::Settings,
        credentials: &crate::search::Credentials,
    ) {
        let query = self.query.trim().to_owned();
        self.submit_query(query, settings, credentials);
    }

    fn submit_query(
        &mut self,
        query: String,
        settings: &crate::settings::Settings,
        credentials: &crate::search::Credentials,
    ) {
        if query.is_empty() {
            return;
        }
        let kind = classify_query(&query);
        let is_repository = kind == QueryKind::Repository;
        let is_url = kind == QueryKind::Link;
        self.browse_mode = is_repository || is_url;
        let repository_sources: Vec<Source> =
            preferred_repository_source(settings).into_iter().collect();
        self.expected = if is_repository {
            repository_sources.len().max(1)
        } else if is_url {
            1
        } else {
            Source::ALL.len()
        };
        self.browse_directory.clear();
        self.show_auxiliary = false;
        self.directory_cache.clear();
        self.handle = Some(if is_repository {
            start_repository_authenticated(query.clone(), repository_sources, credentials.clone())
        } else if is_url {
            start_link_authenticated(query.clone(), credentials.clone())
        } else {
            start_search_authenticated(query.clone(), credentials.clone())
        });
        self.submitted = query;
        self.files.clear();
        self.completed = 0;
        self.warnings.clear();
        self.selected.clear();
    }

    fn poll(&mut self, ctx: &egui::Context) {
        let Some(handle) = &self.handle else { return };
        let results: Vec<_> = handle.results.try_iter().collect();
        if results.is_empty() {
            ctx.request_repaint_after(Duration::from_millis(100));
            return;
        }
        for result in results {
            self.completed += 1;
            self.files.extend(result.files);
            if let Some(warning) = result.warning {
                self.warnings
                    .push(format!("{}：{}", result.source.label(), warning));
            }
        }
        if self.expected == Source::ALL.len() && !self.browse_mode {
            rank_files(&mut self.files, &self.submitted);
        } else {
            self.directory_cache = build_directory_cache(&self.files);
        }
        // Rows can move as each source finishes.
        self.selected.clear();
        if self.completed == self.expected {
            self.handle = None;
        } else {
            ctx.request_repaint_after(Duration::from_millis(100));
        }
    }

    pub fn show(
        &mut self,
        ui: &mut egui::Ui,
        settings: &mut crate::settings::Settings,
        credentials: &crate::search::Credentials,
    ) -> Option<Vec<ModelFile>> {
        self.poll(ui.ctx());
        let dark = ui.visuals().dark_mode;
        let mut submit = false;
        let filter_state = (
            settings.search_priority,
            settings.search_huggingface,
            settings.search_modelscope,
            settings.search_civitai,
        );
        let filters_changed = self
            .filter_snapshot
            .is_some_and(|previous| previous != filter_state);
        self.filter_snapshot = Some(filter_state);
        egui::Frame::new()
            .fill(crate::theme::surface(dark))
            .corner_radius(10.0)
            .inner_margin(egui::Margin::symmetric(14, 12))
            .show(ui, |ui| {
                ui.set_width(ui.available_width());
                ui.horizontal(|ui| {
                    let button_width = 104.0;
                    let width = (ui.available_width() - button_width - 8.0).max(240.0);
                    egui::Frame::new()
                        .fill(crate::theme::input_bg(dark))
                        .stroke(egui::Stroke::new(
                            1.0_f32,
                            crate::theme::border_strong(dark),
                        ))
                        .corner_radius(8.0)
                        .inner_margin(egui::Margin::symmetric(10, 0))
                        .show(ui, |ui| {
                            ui.set_height(38.0);
                            ui.set_width((width - 22.0).max(180.0));
                            ui.horizontal_centered(|ui| {
                                let (icon, _) =
                                    ui.allocate_exact_size(Vec2::splat(18.0), egui::Sense::hover());
                                let icon_color = crate::theme::text3(dark);
                                ui.painter().circle_stroke(
                                    icon.center() - Vec2::new(1.5, 1.5),
                                    5.5,
                                    egui::Stroke::new(1.6_f32, icon_color),
                                );
                                ui.painter().line_segment(
                                    [
                                        icon.center() + Vec2::new(2.5, 2.5),
                                        icon.center() + Vec2::new(7.0, 7.0),
                                    ],
                                    egui::Stroke::new(1.6_f32, icon_color),
                                );
                                let (edit_rect, _) = ui.allocate_exact_size(
                                    egui::vec2(ui.available_width(), 38.0),
                                    egui::Sense::hover(),
                                );
                                let input = crate::singleline_text_field(
                                    ui,
                                    "model_search_input",
                                    edit_rect,
                                    4,
                                    egui::TextEdit::singleline(&mut self.query)
                                        .frame(false)
                                        .hint_text(SEARCH_PLACEHOLDER)
                                        .text_color(crate::theme::text(dark)),
                                );
                                submit = input.lost_focus()
                                    && ui.input(|i| i.key_pressed(egui::Key::Enter));
                            });
                        });
                    if ui
                        .add_sized(
                            [button_width, 38.0],
                            egui::Button::new(RichText::new("搜索").strong().color(Color32::WHITE))
                                .fill(crate::theme::accent_for(dark)),
                        )
                        .clicked()
                    {
                        submit = true;
                    }
                });
                ui.add_space(6.0);
                ui.label(
                    RichText::new(SEARCH_HELPER)
                        .size(11.5)
                        .color(crate::theme::text3(dark)),
                );
                ui.add_space(8.0);
                crate::hairline(ui);
                ui.add_space(8.0);
                ui.scope(|ui| {
                    // 换行布局按初始行高排列，先统一为胶囊高度，文字与控件才会垂直居中。
                    ui.spacing_mut().interact_size.y = 26.0;
                    ui.horizontal_wrapped(|ui| {
                        ui.label(
                            RichText::new("显示平台")
                                .size(12.0)
                                .color(crate::theme::text3(dark)),
                        );
                        crate::platform_chip(ui, "Hugging Face", &mut settings.search_huggingface);
                        crate::platform_chip(ui, "魔塔", &mut settings.search_modelscope);
                        crate::platform_chip(ui, "Civitai", &mut settings.search_civitai);
                        ui.add_space(6.0);
                        ui.label(
                            RichText::new("优先平台")
                                .size(12.0)
                                .color(crate::theme::text3(dark)),
                        );
                        ui.scope(|ui| {
                            // 与平台胶囊同高，保证下拉框在筛选条中垂直居中。
                            ui.spacing_mut().button_padding = egui::vec2(8.0, 4.0);
                            egui::ComboBox::from_id_salt("search_platform_priority")
                                .width(118.0)
                                .selected_text(Source::ALL[settings.search_priority.min(2)].label())
                                .show_ui(ui, |ui| {
                                    for (index, source) in Source::ALL.iter().enumerate() {
                                        ui.selectable_value(
                                            &mut settings.search_priority,
                                            index,
                                            source.label(),
                                        );
                                    }
                                });
                        });
                    });
                });
            });
        if submit {
            self.submit(settings, credentials);
        } else if filters_changed && classify_query(&self.submitted) == QueryKind::Repository {
            // 仓库浏览依赖优先平台，切换平台或开关后自动刷新当前仓库。
            let query = self.submitted.clone();
            self.submit_query(query, settings, credentials);
        }
        ui.add_space(10.0);
        crate::hairline(ui);
        ui.add_space(10.0);
        let mut enqueue = false;
        let mut context_enqueue = None;
        ui.allocate_ui_with_layout(
            Vec2::new(ui.available_width(), 36.0),
            Layout::left_to_right(egui::Align::Center),
            |ui| {
                ui.label(
                    RichText::new("搜索结果")
                        .strong()
                        .color(crate::theme::text(dark)),
                );
                if self.handle.is_some() {
                    ui.spinner();
                    ui.label(
                        RichText::new(format!(
                            "已完成 {}/{} 个来源",
                            self.completed, self.expected
                        ))
                        .size(12.5)
                        .color(crate::theme::text3(dark)),
                    );
                } else if !self.submitted.is_empty() {
                    ui.label(
                        RichText::new(format!("{} 个文件", self.files.len()))
                            .size(12.5)
                            .color(crate::theme::text3(dark)),
                    );
                }
                if !self.files.is_empty() {
                    let selected_count = self.selected.len();
                    let selected_bytes: u64 = self
                        .selected
                        .iter()
                        .filter_map(|&i| self.files.get(i))
                        .filter_map(|file| file.size)
                        .sum();
                    ui.with_layout(Layout::right_to_left(egui::Align::Center), |ui| {
                        enqueue = ui
                            .add_enabled(
                                selected_count > 0,
                                egui::Button::new(
                                    RichText::new(if selected_count > 0 {
                                        format!("加入下载队列（{selected_count}）")
                                    } else {
                                        "加入下载队列".to_owned()
                                    })
                                    .strong()
                                    .color(Color32::WHITE),
                                )
                                .fill(crate::theme::accent_for(dark))
                                .min_size(Vec2::new(0.0, 32.0)),
                            )
                            .clicked();
                        if selected_count > 0 {
                            ui.label(
                                RichText::new(format!(
                                    "已选 {selected_count} 个 · {}",
                                    format_size(Some(selected_bytes))
                                ))
                                .size(12.0)
                                .color(crate::theme::text3(dark)),
                            );
                        }
                        if ui.button("清除选择").clicked() {
                            self.selected.clear();
                        }
                        if ui.button("全选").clicked() {
                            // 整仓库浏览时“全选”覆盖仓库内全部文件（含子目录），
                            // 普通搜索只选当前启用平台的结果。
                            let indices = (0..self.files.len()).filter(|&i| {
                                (self.browse_mode || source_enabled(self.files[i].source, settings))
                                    && (self.show_auxiliary
                                        || crate::search::is_weight(&self.files[i].path))
                            });
                            self.selected.extend(indices);
                        }
                    });
                }
            },
        );
        if enqueue {
            let mut files: Vec<ModelFile> = self
                .selected
                .iter()
                .filter_map(|&i| self.files.get(i).cloned())
                .collect();
            assign_repository_folder(&mut files, self.browse_mode);
            self.selected.clear();
            return Some(files);
        }
        for warning in &self.warnings {
            ui.horizontal(|ui| {
                ui.add_space(24.0);
                ui.colored_label(crate::theme::warning(dark), warning);
            });
        }
        ui.add_space(8.0);
        if self.files.is_empty() {
            let message = if self.handle.is_some() {
                "正在搜索模型文件…"
            } else if self.submitted.is_empty() {
                "输入关键词或粘贴模型链接开始搜索"
            } else {
                "没有找到匹配的权重文件"
            };
            empty_results(ui, message, self.submitted.is_empty());
            return None;
        }
        if self.browse_mode {
            ui.allocate_ui_with_layout(
                Vec2::new(ui.available_width(), 36.0),
                Layout::left_to_right(egui::Align::Center),
                |ui| {
                    ui.label(
                        RichText::new(format!("目录：/{}", self.browse_directory))
                            .size(12.5)
                            .color(crate::theme::text2(dark)),
                    );
                    ui.checkbox(&mut self.show_auxiliary, "显示辅助文件");
                    if !self.browse_directory.is_empty() && ui.button("上一级").clicked() {
                        self.browse_directory = self
                            .browse_directory
                            .rsplit_once('/')
                            .map(|(parent, _)| parent.to_owned())
                            .unwrap_or_default();
                    }
                },
            );
        }
        let table_width = (ui.available_width() - 12.0).max(420.0);
        let mut widths = self.column_widths.unwrap_or([
            table_width * 0.36,
            table_width * 0.26,
            table_width * 0.14,
            table_width * 0.12,
            table_width * 0.12,
        ]);
        if self.column_view_width > 0.0 && (table_width - self.column_view_width).abs() > 4.0 {
            let scale = table_width / self.column_view_width;
            widths
                .iter_mut()
                .for_each(|width| *width = (*width * scale).clamp(64.0, 1000.0));
        }
        self.column_view_width = table_width;
        egui::ScrollArea::both()
            .id_salt("model_results")
            .auto_shrink([false, false])
            .show(ui, |ui| {
                ui.spacing_mut().item_spacing.x = 0.0;
                let viewport_width = ui.available_width();
                let mut full_width = widths.iter().sum::<f32>();
                if full_width < viewport_width {
                    widths[4] += viewport_width - full_width;
                    full_width = viewport_width;
                }
                ui.style_mut().interaction.selectable_labels = false;
                ui.set_min_width(full_width);
                let header =
                    egui::Rect::from_min_size(ui.cursor().min, Vec2::new(full_width, 32.0));
                ui.painter()
                    .rect_filled(header, 4, crate::theme::table_header(dark));
                ui.horizontal(|ui| {
                    for (index, title) in ["文件名", "模型 / 仓库", "来源", "大小", "匹配"]
                        .into_iter()
                        .enumerate()
                    {
                        crate::resizable_table_header(
                            ui,
                            title,
                            &mut widths[index],
                            ("model_search", index),
                            32.0,
                        );
                    }
                });
                ui.add_space(4.0);
                let mut indices = if self.browse_mode {
                    self.directory_cache
                        .get(&self.browse_directory)
                        .map(|(rows, _)| rows.clone())
                        .unwrap_or_default()
                } else {
                    (0..self.files.len()).collect()
                };
                if !self.browse_mode {
                    indices.retain(|&i| source_enabled(self.files[i].source, settings));
                    let preferred = Source::ALL[settings.search_priority.min(2)];
                    indices.sort_by_key(|&i| usize::from(self.files[i].source != preferred));
                }
                if self.browse_mode {
                    let folders = self
                        .directory_cache
                        .get(&self.browse_directory)
                        .map(|(_, folders)| folders.iter().cloned().collect::<Vec<_>>())
                        .unwrap_or_default();
                    for folder in folders {
                        ui.horizontal(|ui| {
                            let (folder_rect, response) = ui.allocate_exact_size(
                                Vec2::new(widths[0], 36.0),
                                egui::Sense::click(),
                            );
                            let icon_left = folder_rect.left() + 12.0;
                            let icon_top = folder_rect.center().y - 5.0;
                            let icon_color = crate::theme::info(dark);
                            ui.painter().rect_filled(
                                egui::Rect::from_min_size(
                                    egui::pos2(icon_left, icon_top),
                                    Vec2::new(17.0, 11.0),
                                ),
                                2.0,
                                icon_color,
                            );
                            ui.painter().rect_filled(
                                egui::Rect::from_min_size(
                                    egui::pos2(icon_left + 1.0, icon_top - 3.0),
                                    Vec2::new(7.0, 4.0),
                                ),
                                1.0,
                                icon_color,
                            );
                            ui.painter().with_clip_rect(folder_rect).text(
                                egui::pos2(icon_left + 25.0, folder_rect.center().y),
                                egui::Align2::LEFT_CENTER,
                                &folder,
                                egui::TextStyle::Body.resolve(ui.style()),
                                ui.visuals().text_color(),
                            );
                            let response = response.on_hover_text(format!("打开文件夹：{folder}"));
                            if response.clicked() {
                                self.browse_directory = if self.browse_directory.is_empty() {
                                    folder
                                } else {
                                    format!("{}/{}", self.browse_directory, folder)
                                };
                                self.selected.clear();
                            }
                            for width in &widths[1..] {
                                ui.allocate_space(Vec2::new(*width, 36.0));
                            }
                        });
                    }
                }
                for index in indices {
                    let file = &self.files[index];
                    let weight = crate::search::is_weight(&file.path);
                    if !weight && !self.show_auxiliary {
                        continue;
                    }
                    let row_start = ui.cursor().min;
                    let background =
                        egui::Rect::from_min_size(row_start, Vec2::new(full_width, 36.0));
                    let row_response = ui.interact(
                        background,
                        ui.id().with(("model_result_row", index)),
                        egui::Sense::click(),
                    );
                    let selected = self.selected.contains(&index);
                    let fill = if selected {
                        crate::theme::table_selected(ui.visuals().dark_mode)
                    } else if row_response.hovered() {
                        crate::theme::table_hover(ui.visuals().dark_mode)
                    } else {
                        Color32::TRANSPARENT
                    };
                    ui.painter().rect_filled(background, 0, fill);
                    if row_response.clicked() && !self.selected.remove(&index) {
                        self.selected.insert(index);
                    }
                    ui.horizontal(|ui| {
                        let name = display_file_name(&file.path);
                        left_cell(ui, widths[0], name).on_hover_text(&file.path);
                        let model = if file.repository == file.model {
                            file.model.clone()
                        } else {
                            format!("{} · {}", file.model, file.repository)
                        };
                        cell(ui, widths[1], &model, false);
                        cell(ui, widths[2], file.source.label(), false);
                        cell(ui, widths[3], &format_size(file.size), false);
                        let relevance_color = if file.relevance >= 90 {
                            crate::theme::success(dark)
                        } else if file.relevance >= 50 {
                            crate::theme::warning(dark)
                        } else {
                            crate::theme::text2(dark)
                        };
                        colored_cell(
                            ui,
                            widths[4],
                            &format!("{}%", file.relevance),
                            relevance_color,
                        );
                    });
                    ui.painter().line_segment(
                        [
                            background.left_bottom(),
                            egui::pos2(background.right(), background.bottom() - 0.5),
                        ],
                        egui::Stroke::new(1.0_f32, crate::theme::row_divider(dark)),
                    );
                    row_response.context_menu(|ui| {
                        if ui.button("下载所选").clicked() {
                            context_enqueue = Some(files_for_context_download(
                                &self.files,
                                &self.selected,
                                index,
                            ));
                            ui.close_menu();
                        }
                        if ui.button("打开链接").clicked() {
                            let url = match file.source {
                                Source::HuggingFace => format!(
                                    "https://huggingface.co/{}/blob/main/{}",
                                    file.repository,
                                    encode_path(&file.path)
                                ),
                                Source::ModelScope => format!(
                                    "https://modelscope.cn/models/{}/file/view/master/{}",
                                    file.repository,
                                    encode_path(&file.path)
                                ),
                                _ => file.url.clone(),
                            };
                            ui.ctx().open_url(egui::OpenUrl::new_tab(url));
                            ui.close_menu();
                        }
                        if ui.button("复制文件链接").clicked() {
                            ui.ctx().copy_text(file.url.clone());
                            ui.close_menu();
                        }
                    });
                }
            });
        self.column_widths = Some(widths);
        if let Some(mut files) = context_enqueue {
            assign_repository_folder(&mut files, self.browse_mode);
            self.selected.clear();
            return Some(files);
        }
        None
    }
}

fn empty_results(ui: &mut egui::Ui, message: &str, initial: bool) {
    let dark = ui.visuals().dark_mode;
    if initial {
        ui.horizontal(|ui| {
            ui.add_space(4.0);
            let (rect, _) = ui.allocate_exact_size(Vec2::splat(18.0), egui::Sense::hover());
            crate::navigation_icon(
                ui.painter(),
                rect,
                crate::Page::Models,
                crate::theme::accent_for(dark),
            );
            ui.label(
                RichText::new(message)
                    .size(12.5)
                    .color(crate::theme::text2(dark)),
            );
            ui.label(
                RichText::new("支持 Hugging Face、魔塔和 Civitai")
                    .size(12.0)
                    .color(crate::theme::text3(dark)),
            );
        });
        return;
    }
    ui.vertical_centered(|ui| {
        ui.add_space(10.0);
        ui.label(
            RichText::new(message)
                .size(12.5)
                .color(crate::theme::text2(dark)),
        );
        ui.add_space(10.0);
    });
}

#[cfg(test)]
fn child_name<'a>(path: &'a str, directory: &str) -> Option<&'a str> {
    if directory.is_empty() {
        return Some(path);
    }
    path.strip_prefix(directory)?.strip_prefix('/')
}

fn build_directory_cache(files: &[ModelFile]) -> BTreeMap<String, (Vec<usize>, BTreeSet<String>)> {
    let mut cache: BTreeMap<String, (Vec<usize>, BTreeSet<String>)> = BTreeMap::new();
    for (index, file) in files.iter().enumerate() {
        let mut directory = String::new();
        let mut parts = file.path.split('/').peekable();
        while let Some(part) = parts.next() {
            let entry = cache.entry(directory.clone()).or_default();
            if parts.peek().is_some() {
                entry.1.insert(part.to_owned());
                if !directory.is_empty() {
                    directory.push('/');
                }
                directory.push_str(part);
            } else {
                entry.0.push(index);
            }
        }
    }
    cache
}

fn display_file_name(path: &str) -> &str {
    path.rsplit(['/', '\\']).next().unwrap_or(path)
}

fn left_cell(ui: &mut egui::Ui, width: f32, text: &str) -> egui::Response {
    ui.allocate_ui_with_layout(
        Vec2::new(width, 32.0),
        Layout::left_to_right(egui::Align::Center),
        |ui| {
            // Keep the cell at the full column width even when the text is short;
            // otherwise egui advances the row cursor by the content width and the
            // following columns shift left per row.
            ui.set_min_size(Vec2::new(width, 32.0));
            ui.add_space(12.0);
            ui.add(
                egui::Label::new(RichText::new(text).strong())
                    .truncate()
                    .selectable(false),
            );
        },
    )
    .response
}

fn cell(ui: &mut egui::Ui, width: f32, text: &str, heading: bool) {
    let label_text = if heading {
        RichText::new(text).strong().color(Color32::WHITE)
    } else {
        RichText::new(text)
    };
    ui.add_sized(
        Vec2::new(width, 32.0),
        egui::Label::new(label_text).truncate().selectable(false),
    )
    .on_hover_text(text);
}

fn colored_cell(ui: &mut egui::Ui, width: f32, text: &str, color: Color32) {
    ui.add_sized(
        Vec2::new(width, 32.0),
        egui::Label::new(RichText::new(text).color(color))
            .truncate()
            .selectable(false),
    )
    .on_hover_text(text);
}

fn format_size(size: Option<u64>) -> String {
    match size {
        Some(bytes) if bytes >= 1 << 30 => format!("{:.2} GB", bytes as f64 / (1u64 << 30) as f64),
        Some(bytes) => format!("{:.2} MB", bytes as f64 / (1u64 << 20) as f64),
        None => "未知".into(),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn repository_source_follows_priority_and_falls_back() {
        let mut settings = crate::settings::Settings {
            search_priority: 0,
            ..Default::default()
        };
        assert_eq!(
            preferred_repository_source(&settings),
            Some(Source::HuggingFace)
        );
        settings.search_priority = 1;
        assert_eq!(
            preferred_repository_source(&settings),
            Some(Source::ModelScope)
        );
        settings.search_priority = 2;
        assert_eq!(
            preferred_repository_source(&settings),
            Some(Source::HuggingFace)
        );
        settings.search_priority = 1;
        settings.search_modelscope = false;
        assert_eq!(
            preferred_repository_source(&settings),
            Some(Source::HuggingFace)
        );
        settings.search_huggingface = false;
        assert_eq!(preferred_repository_source(&settings), None);
    }

    #[test]
    fn single_search_box_classifies_queries() {
        assert_eq!(
            classify_query("https://huggingface.co/Qwen/Qwen4-35B-A3B"),
            QueryKind::Link
        );
        assert_eq!(classify_query("Qwen/Qwen4-35B-A3B"), QueryKind::Repository);
        assert_eq!(classify_query("Qwen4-35B-A3B GGUF"), QueryKind::Keyword);
    }

    #[test]
    fn priority_combo_is_vertically_centered_with_platform_chips() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut settings = crate::settings::Settings {
            search_priority: 2,
            ..Default::default()
        };
        let credentials = crate::search::Credentials::default();
        let mut search = SearchUi::default();
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(1280.0, 500.0));
        let output = ctx.run(
            egui::RawInput {
                screen_rect: Some(screen),
                ..Default::default()
            },
            |ctx| {
                egui::CentralPanel::default().show(ctx, |ui| {
                    search.show(ui, &mut settings, &credentials);
                });
            },
        );
        let texts: Vec<(&str, egui::Rect)> = output
            .shapes
            .iter()
            .filter_map(|clipped| match &clipped.shape {
                egui::epaint::Shape::Text(shape) => Some((
                    shape.galley.text(),
                    egui::Rect::from_min_size(shape.pos, shape.galley.size()),
                )),
                _ => None,
            })
            .collect();
        let chip_text = texts
            .iter()
            .find(|(text, _)| *text == "Hugging Face")
            .map(|(_, rect)| *rect)
            .expect("platform chip text should render");
        let combo_text = texts
            .iter()
            .filter(|(text, _)| *text == "Civitai")
            .map(|(_, rect)| *rect)
            .max_by(|a, b| a.min.x.total_cmp(&b.min.x))
            .expect("priority combo text should render");
        let frames: Vec<egui::Rect> = output
            .shapes
            .iter()
            .filter_map(|clipped| match &clipped.shape {
                egui::epaint::Shape::Rect(rect) if rect.stroke.width > 0.0 => Some(rect.rect),
                _ => None,
            })
            .collect();
        let enclosing = |text: egui::Rect| -> egui::Rect {
            frames
                .iter()
                .copied()
                .filter(|frame| frame.contains_rect(text))
                .min_by(|a, b| (a.width() * a.height()).total_cmp(&(b.width() * b.height())))
                .expect("text should sit inside a stroked frame")
        };
        let chip = enclosing(chip_text);
        let combo = enclosing(combo_text);
        assert!(
            (chip.height() - combo.height()).abs() <= 2.0,
            "combo height {} should match chip height {}",
            combo.height(),
            chip.height()
        );
        assert!(
            (chip.center().y - combo.center().y).abs() <= 1.0,
            "combo center y {} should align with chip center y {}",
            combo.center().y,
            chip.center().y
        );
        for label_text in ["显示平台", "优先平台"] {
            let (_, rect) = texts
                .iter()
                .find(|(text, _)| *text == label_text)
                .expect("filter label should render");
            assert!(
                (rect.center().y - chip.center().y).abs() <= 1.0,
                "{label_text} center y {} should align with chip center y {}",
                rect.center().y,
                chip.center().y
            );
        }
        assert!(
            (combo_text.center().y - chip_text.center().y).abs() <= 1.0,
            "combo text center y {} should align with chip text center y {}",
            combo_text.center().y,
            chip_text.center().y
        );
    }

    #[test]
    fn platform_preferences_filter_results() {
        let mut settings = crate::settings::Settings {
            search_modelscope: false,
            ..Default::default()
        };
        assert!(source_enabled(Source::HuggingFace, &settings));
        assert!(!source_enabled(Source::ModelScope, &settings));
        assert!(source_enabled(Source::Civitai, &settings));
        assert_eq!(
            enabled_repository_sources(&settings),
            vec![Source::HuggingFace]
        );
        settings.search_modelscope = true;
        assert_eq!(
            enabled_repository_sources(&settings),
            vec![Source::HuggingFace, Source::ModelScope]
        );
    }

    #[test]
    fn empty_results_render_in_both_states() {
        let ctx = egui::Context::default();
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(900.0, 600.0));
        for initial in [true, false] {
            let mut height = 0.0;
            let output = ctx.run(
                egui::RawInput {
                    screen_rect: Some(screen),
                    ..Default::default()
                },
                |ctx| {
                    egui::CentralPanel::default().show(ctx, |ui| {
                        let top = ui.cursor().min.y;
                        empty_results(ui, "搜索结果", initial);
                        height = ui.cursor().min.y - top;
                    });
                },
            );
            assert!(!output.shapes.is_empty());
            assert!(
                height <= 56.0,
                "empty state should stay compact, got {height}px"
            );
        }
    }

    #[test]
    fn search_input_text_is_vertically_centered_within_field() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut settings = crate::settings::Settings::default();
        let credentials = crate::search::Credentials::default();
        let mut search = SearchUi {
            query: "anima gjpqy".into(),
            submitted: "z".into(),
            ..Default::default()
        };
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(1280.0, 500.0));
        let output = ctx.run(
            egui::RawInput {
                screen_rect: Some(screen),
                ..Default::default()
            },
            |ctx| {
                egui::CentralPanel::default().show(ctx, |ui| {
                    search.show(ui, &mut settings, &credentials);
                });
            },
        );
        let frame = output
            .shapes
            .iter()
            .find_map(|clipped| match &clipped.shape {
                egui::epaint::Shape::Rect(rect)
                    if rect.stroke.width > 0.0
                        && rect.rect.width() > 400.0
                        && rect.rect.top() < 100.0 =>
                {
                    Some(rect.rect)
                }
                _ => None,
            })
            .expect("search field frame should render");
        let (pos, size) = output
            .shapes
            .iter()
            .find_map(|clipped| {
                if let egui::epaint::Shape::Text(shape) = &clipped.shape {
                    (shape.galley.text() == "anima gjpqy").then(|| (shape.pos, shape.galley.size()))
                } else {
                    None
                }
            })
            .expect("search query text should render");
        let center = pos.y + size.y / 2.0;
        assert!(
            (center - frame.center().y).abs() < 1.0,
            "search text center {center} should align with field center {}",
            frame.center().y
        );
        assert!(
            pos.y >= frame.top() + 4.0 && pos.y + size.y <= frame.bottom() - 4.0,
            "search text {pos:?} size {size:?} should sit inside field {frame:?} without clipping"
        );
    }

    #[test]
    fn search_input_click_places_cursor_at_clicked_character() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut settings = crate::settings::Settings::default();
        let credentials = crate::search::Credentials::default();
        let mut search = SearchUi {
            query: "abcdef".into(),
            ..Default::default()
        };
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(1280.0, 500.0));
        let mut render = |search: &mut SearchUi, events: Vec<egui::Event>| {
            ctx.run(
                egui::RawInput {
                    screen_rect: Some(screen),
                    events,
                    ..Default::default()
                },
                |ctx| {
                    egui::CentralPanel::default().show(ctx, |ui| {
                        search.show(ui, &mut settings, &credentials);
                    });
                },
            )
        };
        let output = render(&mut search, Vec::new());
        let (pos, galley) = output
            .shapes
            .iter()
            .find_map(|clipped| match &clipped.shape {
                egui::epaint::Shape::Text(shape) if shape.galley.text() == "abcdef" => {
                    Some((shape.pos, shape.galley.clone()))
                }
                _ => None,
            })
            .expect("search query text rendered");
        // 在文字行偏下处点击第 3 个字符（'c'）左侧，光标应落在索引 2。
        let cursor_before = galley.pos_from_ccursor(egui::text::CCursor::new(2));
        let click = egui::pos2(
            pos.x + cursor_before.min.x + 1.0,
            pos.y + galley.size().y - 1.0,
        );
        let button = |pressed| egui::Event::PointerButton {
            pos: click,
            button: egui::PointerButton::Primary,
            pressed,
            modifiers: egui::Modifiers::default(),
        };
        for events in [
            vec![egui::Event::PointerMoved(click)],
            vec![button(true)],
            vec![button(false)],
        ] {
            let _ = render(&mut search, events);
        }
        let id = ctx
            .memory(|memory| memory.focused())
            .expect("search input focused");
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
    }

    #[test]
    fn displays_filename_for_slash_and_backslash_paths() {
        assert_eq!(
            display_file_name("split_files/diffusion_models/anima-aesthetic.safetensors"),
            "anima-aesthetic.safetensors"
        );
        assert_eq!(
            display_file_name(r"split_files\diffusion_models\anima-aesthetic.safetensors"),
            "anima-aesthetic.safetensors"
        );
    }

    #[test]
    fn context_download_includes_selected_auxiliary_files() {
        let files = vec![
            ModelFile {
                source: Source::ModelScope,
                model: "model".into(),
                repository: "org/model".into(),
                path: "model.safetensors".into(),
                size: Some(1),
                sha256: None,
                downloads: 0,
                url: "https://example.com/model.safetensors".into(),
                relevance: 100,
                target_subdir: None,
            },
            ModelFile {
                source: Source::ModelScope,
                model: "model".into(),
                repository: "org/model".into(),
                path: "config.json".into(),
                size: Some(1),
                sha256: None,
                downloads: 0,
                url: "https://example.com/config.json".into(),
                relevance: 100,
                target_subdir: None,
            },
            ModelFile {
                source: Source::HuggingFace,
                model: "model".into(),
                repository: "org/model".into(),
                path: "second.gguf".into(),
                size: Some(1),
                sha256: None,
                downloads: 0,
                url: "https://example.com/second.gguf".into(),
                relevance: 100,
                target_subdir: None,
            },
        ];
        assert_eq!(
            files_for_context_download(&files, &HashSet::from([0, 1]), 0)
                .iter()
                .map(|file| file.path.as_str())
                .collect::<Vec<_>>(),
            vec!["model.safetensors", "config.json"]
        );
        assert_eq!(
            files_for_context_download(&files, &HashSet::from([0, 2]), 0)
                .iter()
                .map(|file| file.path.as_str())
                .collect::<Vec<_>>(),
            vec!["model.safetensors", "second.gguf"]
        );
    }

    #[test]
    fn repository_file_links_keep_directories_and_encode_spaces() {
        assert_eq!(
            encode_path("loras/Yohibi Noir Light.safetensors"),
            "loras/Yohibi%20Noir%20Light.safetensors"
        );
        assert_eq!(
            encode_path("model-00001-of-00033.safetensors"),
            "model-00001-of-00033.safetensors"
        );
    }

    #[test]
    fn cache_groups_files_by_directory() {
        let files: Vec<_> = ["root.gguf", "a/model.gguf", "a/b/other.gguf"]
            .into_iter()
            .map(|path| ModelFile {
                source: Source::HuggingFace,
                model: String::new(),
                repository: String::new(),
                path: path.into(),
                size: None,
                sha256: None,
                downloads: 0,
                url: String::new(),
                relevance: 0,
                target_subdir: None,
            })
            .collect();
        let cache = build_directory_cache(&files);
        assert_eq!(cache[""].0, vec![0]);
        assert!(cache[""].1.contains("a"));
        assert_eq!(cache["a"].0, vec![1]);
        assert!(cache["a"].1.contains("b"));
        assert_eq!(cache["a/b"].0, vec![2]);
    }

    #[test]
    fn directory_children_require_path_boundary() {
        assert_eq!(
            child_name("weights/sub/model.gguf", "weights"),
            Some("sub/model.gguf")
        );
        assert_eq!(child_name("weights2/model.gguf", "weights"), None);
        assert_eq!(child_name("model.gguf", ""), Some("model.gguf"));
    }

    #[test]
    fn size_labels() {
        assert_eq!(format_size(None), "未知");
        assert_eq!(format_size(Some(1 << 30)), "1.00 GB");
        assert_eq!(format_size(Some(1 << 20)), "1.00 MB");
    }

    fn sample_search_file(name: &str) -> ModelFile {
        ModelFile {
            source: Source::HuggingFace,
            model: "qwen".into(),
            repository: "org/qwen".into(),
            path: name.into(),
            size: Some(2 << 20),
            sha256: None,
            downloads: 0,
            url: format!("https://example.com/{name}"),
            relevance: 90,
            target_subdir: None,
        }
    }

    fn find_text_center(output: &egui::FullOutput, text: &str) -> Option<egui::Pos2> {
        output.shapes.iter().find_map(|clipped| {
            if let egui::epaint::Shape::Text(shape) = &clipped.shape {
                (shape.galley.text() == text).then(|| shape.pos + shape.galley.size() / 2.0)
            } else {
                None
            }
        })
    }

    fn has_filled_rect(output: &egui::FullOutput, color: Color32) -> bool {
        output.shapes.iter().any(|clipped| {
            matches!(&clipped.shape, egui::epaint::Shape::Rect(rect) if rect.fill == color)
        })
    }

    fn text_shapes(output: &egui::FullOutput, text: &str) -> Vec<(f32, f32, egui::Pos2)> {
        output
            .shapes
            .iter()
            .filter_map(|clipped| {
                if let egui::epaint::Shape::Text(shape) = &clipped.shape {
                    (shape.galley.text() == text)
                        .then(|| (shape.pos.x, shape.galley.size().x, shape.pos))
                } else {
                    None
                }
            })
            .collect()
    }

    #[test]
    fn search_filename_cells_are_left_aligned_and_columns_stay_on_grid() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut settings = crate::settings::Settings::default();
        let credentials = crate::search::Credentials::default();
        let short = sample_search_file("a.safetensors");
        let long = sample_search_file(
            "a-very-long-file-name-that-pushes-past-the-column-edge.safetensors",
        );
        let mut search = SearchUi {
            submitted: "qwen".into(),
            files: vec![short, long],
            ..Default::default()
        };
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(1000.0, 700.0));
        let output = ctx.run(
            egui::RawInput {
                screen_rect: Some(screen),
                ..Default::default()
            },
            |ctx| {
                egui::CentralPanel::default().show(ctx, |ui| {
                    search.show(ui, &mut settings, &credentials);
                });
            },
        );
        let header = |title: &str| {
            let (x, width, _) = text_shapes(&output, title)
                .into_iter()
                .next()
                .unwrap_or_else(|| panic!("header {title} should render"));
            x + width / 2.0
        };
        let filename_x = |output: &egui::FullOutput, prefix: &str| {
            output
                .shapes
                .iter()
                .find_map(|clipped| {
                    if let egui::epaint::Shape::Text(shape) = &clipped.shape {
                        shape
                            .galley
                            .text()
                            .starts_with(prefix)
                            .then_some((shape.pos.x, shape.pos.y))
                    } else {
                        None
                    }
                })
                .unwrap_or_else(|| panic!("filename {prefix} should render"))
        };
        let header_y = text_shapes(&output, "文件名")[0].2.y;
        for prefix in ["a.safetensors", "a-very-long-file-name"] {
            let (x, y) = filename_x(&output, prefix);
            assert!(
                x < 60.0 && x < header("文件名") - 80.0,
                "filename cell should hug the left edge, got x={x}"
            );
            assert!(y > header_y, "filename should be below header");
        }
        let short_x = filename_x(&output, "a.safetensors").0;
        let long_x = filename_x(&output, "a-very-long-file-name").0;
        assert!(
            (short_x - long_x).abs() < 0.5,
            "filename cells should start at the same x, got {short_x} and {long_x}"
        );
        for title in ["模型 / 仓库", "来源", "大小", "匹配"] {
            let center = header(title);
            let shapes: Vec<_> = match title {
                "模型 / 仓库" => text_shapes(&output, "qwen · org/qwen"),
                "来源" => text_shapes(&output, "Hugging Face"),
                "大小" => text_shapes(&output, "2.00 MB"),
                _ => text_shapes(&output, "90%"),
            }
            .into_iter()
            .filter(|(_, _, pos)| pos.y > header_y)
            .collect();
            assert_eq!(shapes.len(), 2, "column {title} should render in both rows");
            let first_x = shapes[0].0;
            assert!(
                (shapes[1].0 - first_x).abs() < 0.5,
                "column {title} should start at the same x in every row, got {first_x} and {}",
                shapes[1].0
            );
            for (x, width, pos) in shapes {
                let cell_center = x + width / 2.0;
                assert!(
                    (cell_center - center).abs() < 1.5,
                    "column {title} cell center {cell_center} (y={}) should match header center {center}",
                    pos.y
                );
            }
        }
    }

    #[test]
    fn file_rows_toggle_selection_on_row_click_without_selection_column() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut settings = crate::settings::Settings::default();
        let credentials = crate::search::Credentials::default();
        let mut search = SearchUi {
            submitted: "qwen".into(),
            files: vec![sample_search_file("qwen.safetensors")],
            ..Default::default()
        };
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(1000.0, 700.0));
        let mut run = |search: &mut SearchUi, events: Vec<egui::Event>| {
            ctx.run(
                egui::RawInput {
                    screen_rect: Some(screen),
                    events,
                    ..Default::default()
                },
                |ctx| {
                    egui::CentralPanel::default().show(ctx, |ui| {
                        search.show(ui, &mut settings, &credentials);
                    });
                },
            )
        };
        let output = run(&mut search, vec![]);
        assert!(!output.shapes.is_empty());
        assert!(
            find_text_center(&output, "选择").is_none(),
            "results table must not render a selection column header"
        );
        assert!(!has_filled_rect(
            &output,
            crate::theme::table_selected(false)
        ));
        assert!(
            !has_filled_rect(&output, crate::theme::table_stripe(false)),
            "result rows should share one background instead of zebra stripes"
        );
        let point = find_text_center(&output, "qwen.safetensors").expect("filename rendered");

        let click = |point: egui::Pos2| {
            vec![
                egui::Event::PointerButton {
                    pos: point,
                    button: egui::PointerButton::Primary,
                    pressed: true,
                    modifiers: egui::Modifiers::default(),
                },
                egui::Event::PointerButton {
                    pos: point,
                    button: egui::PointerButton::Primary,
                    pressed: false,
                    modifiers: egui::Modifiers::default(),
                },
            ]
        };
        run(&mut search, vec![egui::Event::PointerMoved(point)]);
        for _ in 0..3 {
            run(&mut search, click(point));
            if search.selected.contains(&0) {
                break;
            }
        }
        assert!(
            search.selected.contains(&0),
            "clicking the row should select it"
        );
        let selected_output = run(&mut search, vec![]);
        assert!(
            has_filled_rect(&selected_output, crate::theme::table_selected(false)),
            "selected row should paint whole-row highlight"
        );

        for _ in 0..3 {
            run(&mut search, click(point));
            if search.selected.is_empty() {
                let cleared_output = run(&mut search, vec![]);
                assert!(!has_filled_rect(
                    &cleared_output,
                    crate::theme::table_selected(false)
                ));
                return;
            }
        }
        panic!("clicking the selected row again should clear selection");
    }

    fn click_events(point: egui::Pos2) -> Vec<egui::Event> {
        let button = |pressed| egui::Event::PointerButton {
            pos: point,
            button: egui::PointerButton::Primary,
            pressed,
            modifiers: egui::Modifiers::default(),
        };
        vec![
            egui::Event::PointerMoved(point),
            button(true),
            button(false),
        ]
    }

    #[test]
    fn select_all_in_repository_browse_mode_includes_auxiliary_files() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut settings = crate::settings::Settings::default();
        let credentials = crate::search::Credentials::default();
        let mut files = vec![
            sample_search_file("model.safetensors"),
            sample_search_file("config.json"),
            sample_search_file("sub/extra.safetensors"),
        ];
        for file in &mut files {
            file.repository = "lzt987/Qwen2.5B".into();
        }
        let mut search = SearchUi {
            submitted: "lzt987/Qwen2.5B".into(),
            browse_mode: true,
            show_auxiliary: true,
            directory_cache: build_directory_cache(&files),
            files,
            ..Default::default()
        };
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(1000.0, 700.0));
        let mut returned = None;
        let mut run = |search: &mut SearchUi, events: Vec<egui::Event>| {
            let mut out = None;
            let output = ctx.run(
                egui::RawInput {
                    screen_rect: Some(screen),
                    events,
                    ..Default::default()
                },
                |ctx| {
                    egui::CentralPanel::default().show(ctx, |ui| {
                        out = search.show(ui, &mut settings, &credentials);
                    });
                },
            );
            if out.is_some() {
                returned = out;
            }
            output
        };
        let output = run(&mut search, vec![]);
        let select_all = find_text_center(&output, "全选").expect("select all button rendered");
        run(&mut search, click_events(select_all));
        assert_eq!(
            search.selected,
            HashSet::from([0, 1, 2]),
            "select all in browse mode should include auxiliary and nested files"
        );
        let output = run(&mut search, vec![]);
        let enqueue = find_text_center(&output, "加入下载队列（3）")
            .expect("enqueue button should count all selected files");
        run(&mut search, click_events(enqueue));
        let files = returned.expect("enqueue should return selected files");
        assert_eq!(files.len(), 3);
        for file in &files {
            assert_eq!(file.target_subdir.as_deref(), Some("Qwen2.5B"));
        }
    }

    #[test]
    fn select_all_in_repository_browse_mode_keeps_weights_only_when_auxiliary_hidden() {
        let ctx = egui::Context::default();
        ctx.set_style(crate::theme::style(&ctx, false));
        let mut settings = crate::settings::Settings::default();
        let credentials = crate::search::Credentials::default();
        let mut files = vec![
            sample_search_file("model.safetensors"),
            sample_search_file("config.json"),
            sample_search_file("sub/extra.safetensors"),
        ];
        for file in &mut files {
            file.repository = "lzt987/Qwen2.5B".into();
        }
        let mut search = SearchUi {
            submitted: "lzt987/Qwen2.5B".into(),
            browse_mode: true,
            show_auxiliary: false,
            directory_cache: build_directory_cache(&files),
            files,
            ..Default::default()
        };
        let screen = egui::Rect::from_min_size(egui::Pos2::ZERO, egui::vec2(1000.0, 700.0));
        let mut run = |search: &mut SearchUi, events: Vec<egui::Event>| {
            ctx.run(
                egui::RawInput {
                    screen_rect: Some(screen),
                    events,
                    ..Default::default()
                },
                |ctx| {
                    egui::CentralPanel::default().show(ctx, |ui| {
                        let _ = search.show(ui, &mut settings, &credentials);
                    });
                },
            )
        };
        let output = run(&mut search, vec![]);
        let select_all = find_text_center(&output, "全选").expect("select all button rendered");
        run(&mut search, click_events(select_all));
        assert_eq!(
            search.selected,
            HashSet::from([0, 2]),
            "hidden auxiliary files should not be selected by select all"
        );
    }
}
