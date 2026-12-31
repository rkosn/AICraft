//! 启动时把主窗口居中到当前显示器的工作区（不含任务栏）。

use eframe::CreationContext;

/// 虚拟屏幕坐标系下的矩形区域（物理像素）。
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct ScreenRect {
    pub left: i32,
    pub top: i32,
    pub width: i32,
    pub height: i32,
}

impl ScreenRect {
    pub fn from_bounds(left: i32, top: i32, right: i32, bottom: i32) -> Self {
        Self {
            left,
            top,
            width: (right - left).max(0),
            height: (bottom - top).max(0),
        }
    }
}

/// 计算窗口左上角在工作区内居中后的坐标。
///
/// 如果窗口比工作区还大，则贴齐工作区左上角，避免标题栏被挤到屏幕外。
pub fn centered_origin(work: ScreenRect, window_width: i32, window_height: i32) -> (i32, i32) {
    let x = work.left + (work.width - window_width).max(0) / 2;
    let y = work.top + (work.height - window_height).max(0) / 2;
    (x, y)
}

/// 在窗口首次创建、显示之前将其居中到所在显示器的工作区。
///
/// 依赖 eframe 已创建的窗口句柄；非 Windows 平台为空操作。
pub fn center_on_startup(cc: &CreationContext<'_>) {
    #[cfg(windows)]
    {
        use raw_window_handle::{HasWindowHandle, RawWindowHandle};
        let Ok(handle) = cc.window_handle() else {
            return;
        };
        if let RawWindowHandle::Win32(win32) = handle.as_raw() {
            center_win32_window(win32.hwnd.get());
        }
    }
    #[cfg(not(windows))]
    {
        let _ = cc;
    }
}

#[cfg(windows)]
fn center_win32_window(hwnd: isize) {
    use std::mem::size_of;

    #[repr(C)]
    #[derive(Clone, Copy, Default)]
    struct WinRect {
        left: i32,
        top: i32,
        right: i32,
        bottom: i32,
    }

    #[repr(C)]
    #[allow(dead_code)]
    struct MonitorInfo {
        cb_size: u32,
        rc_monitor: WinRect,
        rc_work: WinRect,
        dw_flags: u32,
    }

    #[link(name = "user32")]
    extern "system" {
        #[link_name = "GetWindowRect"]
        fn get_window_rect(hwnd: isize, rect: *mut WinRect) -> i32;
        #[link_name = "MonitorFromWindow"]
        fn monitor_from_window(hwnd: isize, flags: u32) -> isize;
        #[link_name = "GetMonitorInfoW"]
        fn get_monitor_info_w(monitor: isize, info: *mut MonitorInfo) -> i32;
        #[link_name = "SetWindowPos"]
        fn set_window_pos(
            hwnd: isize,
            insert_after: isize,
            x: i32,
            y: i32,
            cx: i32,
            cy: i32,
            flags: u32,
        ) -> i32;
    }

    const MONITOR_DEFAULTTONEAREST: u32 = 2;
    const SWP_NOSIZE: u32 = 0x0001;
    const SWP_NOZORDER: u32 = 0x0004;
    const SWP_NOACTIVATE: u32 = 0x0010;

    let mut window = WinRect::default();
    // SAFETY: hwnd 是 eframe 刚创建的顶层窗口句柄，输出指针指向栈上的有效矩形。
    let has_window = unsafe { get_window_rect(hwnd, &mut window) != 0 };
    if !has_window {
        return;
    }
    let width = window.right - window.left;
    let height = window.bottom - window.top;
    if width <= 0 || height <= 0 {
        return;
    }

    // SAFETY: hwnd 有效；MONITOR_DEFAULTTONEAREST 保证返回窗口最近的显示器句柄。
    let monitor = unsafe { monitor_from_window(hwnd, MONITOR_DEFAULTTONEAREST) };
    if monitor == 0 {
        return;
    }
    let mut info = MonitorInfo {
        cb_size: size_of::<MonitorInfo>() as u32,
        rc_monitor: WinRect::default(),
        rc_work: WinRect::default(),
        dw_flags: 0,
    };
    // SAFETY: monitor 是有效的显示器句柄，info 已按约定填写 cbSize。
    let has_info = unsafe { get_monitor_info_w(monitor, &mut info) != 0 };
    if !has_info {
        return;
    }
    let work = ScreenRect::from_bounds(
        info.rc_work.left,
        info.rc_work.top,
        info.rc_work.right,
        info.rc_work.bottom,
    );
    let (x, y) = centered_origin(work, width, height);
    // SAFETY: hwnd 有效；仅移动窗口位置，保持大小、Z 序与激活状态不变。
    unsafe {
        set_window_pos(
            hwnd,
            0,
            x,
            y,
            0,
            0,
            SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE,
        );
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn centers_window_inside_work_area() {
        let work = ScreenRect {
            left: 0,
            top: 0,
            width: 1920,
            height: 1040,
        };
        assert_eq!(centered_origin(work, 1160, 760), (380, 140));
    }

    #[test]
    fn respects_work_area_origin_on_secondary_monitors() {
        let left = ScreenRect {
            left: -1920,
            top: 0,
            width: 1920,
            height: 1040,
        };
        assert_eq!(centered_origin(left, 1160, 760), (-1540, 140));
        let below = ScreenRect {
            left: 0,
            top: 1080,
            width: 2560,
            height: 1400,
        };
        assert_eq!(centered_origin(below, 1160, 760), (700, 1400));
    }

    #[test]
    fn oversized_window_sticks_to_work_area_origin() {
        let work = ScreenRect {
            left: 100,
            top: 50,
            width: 800,
            height: 600,
        };
        assert_eq!(centered_origin(work, 1200, 900), (100, 50));
    }

    #[test]
    fn from_bounds_clamps_negative_size() {
        let rect = ScreenRect::from_bounds(10, 20, 5, 10);
        assert_eq!(rect.width, 0);
        assert_eq!(rect.height, 0);
    }
}
