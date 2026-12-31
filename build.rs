fn main() {
    println!("cargo:rerun-if-changed=aiji.png");
    #[cfg(windows)]
    embed_icon();
}

#[cfg(windows)]
fn embed_icon() {
    use std::{env, fs::File, path::PathBuf};

    let icon_path = PathBuf::from(env::var_os("OUT_DIR").unwrap()).join("aicraft.ico");
    let source =
        image::load_from_memory(include_bytes!("aiji.png")).expect("invalid application icon");
    let mut icon = ico::IconDir::new(ico::ResourceType::Icon);
    for size in [16, 32, 48, 256] {
        let rgba = source
            .resize_exact(size, size, image::imageops::FilterType::Lanczos3)
            .to_rgba8();
        let entry = ico::IconImage::from_rgba_data(size, size, rgba.into_raw());
        icon.add_entry(ico::IconDirEntry::encode(&entry).expect("could not encode icon"));
    }
    icon.write(File::create(&icon_path).expect("could not create icon"))
        .expect("could not write icon");
    winresource::WindowsResource::new()
        .set_icon(icon_path.to_str().expect("invalid icon path"))
        .compile()
        .expect("could not embed Windows icon");
}
