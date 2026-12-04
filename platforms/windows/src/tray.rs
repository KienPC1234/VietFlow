// VietFlow Windows - System Tray Manager
// Licensed under GNU General Public License v3.0 (GPLv3)

use std::mem::zeroed;
use std::ptr::null_mut;
use windows_sys::Win32::Foundation::{HWND, POINT, RECT};
use windows_sys::Win32::Graphics::Gdi::{
    GetMonitorInfoW, MonitorFromPoint, MONITORINFO, MONITOR_DEFAULTTONEAREST,
};
use windows_sys::Win32::UI::Shell::{
    Shell_NotifyIconW, NIF_ICON, NIF_MESSAGE, NIF_TIP, NIM_ADD, NIM_DELETE, NIM_MODIFY,
    NOTIFYICONDATAW,
};
use windows_sys::Win32::UI::WindowsAndMessaging::{
    AppendMenuW, CreatePopupMenu, DestroyIcon, DestroyMenu, GetCursorPos,
    PostMessageW, SetForegroundWindow, TrackPopupMenuEx,
    HICON, TPM_BOTTOMALIGN, TPM_LEFTALIGN,
    TPM_RIGHTALIGN, TPM_TOPALIGN, TPMPARAMS,
    MF_CHECKED, MF_POPUP, MF_SEPARATOR, MF_STRING, MF_UNCHECKED, WM_NULL,
};

pub use crate::constants::*;

pub struct TrayIcon {
    pub hwnd: HWND,
    nid: NOTIFYICONDATAW,
    icon_v: HICON,
    icon_e: HICON,
    icon_app: HICON,
    icon_tsf: HICON,
    pub is_tsf_mode: bool,
    pub ui_language: u8,
}

impl TrayIcon {
    pub unsafe fn new(
        hwnd: HWND,
        icon_v: HICON,
        icon_e: HICON,
        icon_app: HICON,
        icon_tsf: HICON,
        is_tsf_mode: bool,
        ui_language: u8,
    ) -> Self {
        let mut nid: NOTIFYICONDATAW = zeroed();
        nid.cbSize = std::mem::size_of::<NOTIFYICONDATAW>() as u32;
        nid.hWnd = hwnd;
        nid.uID = 1;
        nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        nid.uCallbackMessage = WM_TRAYICON;
        nid.hIcon = if is_tsf_mode { icon_tsf } else { icon_v };

        let is_en = ui_language == 1;
        let tip = if is_tsf_mode {
            if is_en { "VietFlow - Settings [TSF IME]\0" } else { "VietFlow - Cài đặt [TSF IME]\0" }
        } else {
            if is_en { "VietFlow - Vietnamese IME\0" } else { "VietFlow - Bộ gõ tiếng Việt\0" }
        };
        let mut tip_buf = [0u16; 128];
        for (i, c) in tip.encode_utf16().take(127).enumerate() {
            tip_buf[i] = c;
        }
        std::ptr::copy_nonoverlapping(
            tip_buf.as_ptr(),
            std::ptr::addr_of_mut!(nid.szTip) as *mut u16,
            128,
        );

        Shell_NotifyIconW(NIM_ADD, &nid);

        Self {
            hwnd,
            nid,
            icon_v,
            icon_e,
            icon_app,
            icon_tsf,
            is_tsf_mode,
            ui_language,
        }
    }

    pub unsafe fn re_add(&mut self) -> bool {
        Shell_NotifyIconW(NIM_ADD, &self.nid) != 0
    }

    pub unsafe fn set_icons(
        &mut self,
        icon_v: HICON,
        icon_e: HICON,
        icon_app: HICON,
        icon_tsf: HICON,
    ) {
        let old_v = self.icon_v;
        let old_e = self.icon_e;
        let old_app = self.icon_app;
        let old_tsf = self.icon_tsf;
        self.icon_v = icon_v;
        self.icon_e = icon_e;
        self.icon_app = icon_app;
        self.icon_tsf = icon_tsf;
        if !old_v.is_null() && old_v != icon_v {
            DestroyIcon(old_v);
        }
        if !old_e.is_null() && old_e != icon_e {
            DestroyIcon(old_e);
        }
        if !old_app.is_null() && old_app != icon_app {
            DestroyIcon(old_app);
        }
        if !old_tsf.is_null() && old_tsf != icon_tsf {
            DestroyIcon(old_tsf);
        }
    }

    pub unsafe fn set_tsf_mode(&mut self, is_tsf: bool) {
        self.is_tsf_mode = is_tsf;
    }

    pub unsafe fn update_status(&mut self, is_vietnamese: bool) {
        let is_en = self.ui_language == 1;
        if self.is_tsf_mode {
            self.nid.hIcon = self.icon_tsf;
            let tip_str = if is_en {
                "VietFlow - Settings [TSF IME]\0"
            } else {
                "VietFlow - Cài đặt [TSF IME]\0"
            };
            let mut tip_buf = [0u16; 128];
            for (i, c) in tip_str.encode_utf16().take(127).enumerate() {
                tip_buf[i] = c;
            }
            std::ptr::copy_nonoverlapping(
                tip_buf.as_ptr(),
                std::ptr::addr_of_mut!(self.nid.szTip) as *mut u16,
                128,
            );
        } else {
            self.nid.hIcon = if is_vietnamese { self.icon_v } else { self.icon_e };
            let tip_str = if is_vietnamese {
                if is_en { "VietFlow - Vietnamese [V]\0" } else { "VietFlow - Tiếng Việt [V]\0" }
            } else {
                "VietFlow - English [E]\0"
            };
            let mut tip_buf = [0u16; 128];
            for (i, c) in tip_str.encode_utf16().take(127).enumerate() {
                tip_buf[i] = c;
            }
            std::ptr::copy_nonoverlapping(
                tip_buf.as_ptr(),
                std::ptr::addr_of_mut!(self.nid.szTip) as *mut u16,
                128,
            );
        }
        Shell_NotifyIconW(NIM_MODIFY, &self.nid);
    }

    #[allow(clippy::too_many_arguments)]
    pub unsafe fn show_context_menu(
        &self,
        is_vietnamese: bool,
        method: u8,
        charset: u8,
        enable_macro: bool,
        spell_check: bool,
        start_with_windows: bool,
        hotkey_mode: &str,
        hotkey_settings: &str,
        tsf_present: bool,
        tsf_registered: bool,
        ui_language: u8,
    ) {
        let is_en = ui_language == 1;
        let tr = |vi: &'static str, en: &'static str| if is_en { en } else { vi };
        let hmenu = CreatePopupMenu();
        let hmenu_method = CreatePopupMenu();
        let hmenu_charset = CreatePopupMenu();

        let check_flag = |cond: bool| if cond { MF_CHECKED } else { MF_UNCHECKED };

        let hotkey_label = match hotkey_mode {
            "CtrlShift" => "Ctrl + Shift",
            "AltZ" => "Alt + Z",
            "CtrlSpace" => "Ctrl + Space",
            "ShiftSpace" => "Shift + Space",
            "AltShift" => "Alt + Shift",
            "CapsLock" => "Caps Lock",
            "WinSpace" => "Win + Space",
            other => other,
        };
        let settings_hint = if hotkey_settings.trim().is_empty() {
            String::new()
        } else {
            format!(" [{}]", hotkey_settings)
        };

        // Toggle item
        if tsf_present && tsf_registered {
            AppendMenuW(
                hmenu,
                MF_STRING,
                IDM_SETTINGS,
                to_wide(tr(
                    "Bảng điều khiển VietFlow [TSF IME]",
                    "VietFlow Control Panel [TSF IME]",
                ))
                .as_ptr(),
            );
        } else {
            let toggle_text = if is_vietnamese {
                to_wide(&format!(
                    "{} [{hotkey_label}]",
                    tr("Chuyển sang English", "Switch to English")
                ))
            } else {
                to_wide(&format!(
                    "{} [{hotkey_label}]",
                    tr("Chuyển sang Tiếng Việt", "Switch to Vietnamese")
                ))
            };
            AppendMenuW(hmenu, MF_STRING, IDM_TOGGLE, toggle_text.as_ptr());
        }
        AppendMenuW(hmenu, MF_SEPARATOR, 0, null_mut());

        // Method submenu
        AppendMenuW(
            hmenu_method,
            MF_STRING | check_flag(method == 0),
            IDM_METHOD_TELEX,
            to_wide("Telex").as_ptr(),
        );
        AppendMenuW(
            hmenu_method,
            MF_STRING | check_flag(method == 1),
            IDM_METHOD_VNI,
            to_wide("VNI").as_ptr(),
        );
        AppendMenuW(
            hmenu_method,
            MF_STRING | check_flag(method == 2),
            IDM_METHOD_VIQR,
            to_wide("VIQR").as_ptr(),
        );
        AppendMenuW(
            hmenu_method,
            MF_STRING | check_flag(method == 3),
            IDM_METHOD_SIMPLE_TELEX,
            to_wide(tr("Telex đơn giản", "Simple Telex")).as_ptr(),
        );
        AppendMenuW(
            hmenu_method,
            MF_STRING | check_flag(method == 4),
            IDM_METHOD_SIMPLE_TELEX2,
            to_wide(tr("Telex đơn giản 2", "Simple Telex 2")).as_ptr(),
        );
        AppendMenuW(
            hmenu_method,
            MF_STRING | check_flag(method == 5),
            IDM_METHOD_TELEX_VNI,
            to_wide("Telex + VNI").as_ptr(),
        );
        AppendMenuW(
            hmenu,
            MF_POPUP,
            hmenu_method as usize,
            to_wide(tr("Kiểu gõ", "Input Method")).as_ptr(),
        );

        // Charset submenu
        AppendMenuW(
            hmenu_charset,
            MF_STRING | check_flag(charset == 0),
            IDM_CHARSET_UNICODE,
            to_wide(tr("Unicode dựng sẵn", "Unicode (Precomposed)")).as_ptr(),
        );
        AppendMenuW(
            hmenu_charset,
            MF_STRING | check_flag(charset == 1),
            IDM_CHARSET_COMPOSITE,
            to_wide(tr("Unicode tổ hợp", "Unicode (Composite)")).as_ptr(),
        );
        AppendMenuW(
            hmenu_charset,
            MF_STRING | check_flag(charset == 2),
            IDM_CHARSET_TCVN3,
            to_wide("TCVN3 (ABC)").as_ptr(),
        );
        AppendMenuW(
            hmenu_charset,
            MF_STRING | check_flag(charset == 3),
            IDM_CHARSET_VNI,
            to_wide("VNI Windows").as_ptr(),
        );
        AppendMenuW(
            hmenu,
            MF_POPUP,
            hmenu_charset as usize,
            to_wide(tr("Bảng mã", "Charset")).as_ptr(),
        );

        AppendMenuW(hmenu, MF_SEPARATOR, 0, null_mut());

        // Quick feature toggles
        AppendMenuW(
            hmenu,
            MF_STRING | check_flag(enable_macro),
            IDM_TOGGLE_MACRO,
            to_wide(tr("Bật gõ tắt (Macro)", "Enable Macros")).as_ptr(),
        );
        AppendMenuW(
            hmenu,
            MF_STRING | check_flag(spell_check),
            IDM_TOGGLE_SPELL,
            to_wide(tr("Kiểm tra chính tả", "Spell Check")).as_ptr(),
        );
        AppendMenuW(
            hmenu,
            MF_STRING | check_flag(start_with_windows),
            IDM_TOGGLE_STARTUP,
            to_wide(tr("Khởi động cùng Windows", "Start with Windows")).as_ptr(),
        );

        if tsf_present {
            let hmenu_tsf = CreatePopupMenu();
            let reg_label = if tsf_registered {
                tr("Hủy đăng ký TSF TIP (Unregister)...", "Unregister TSF TIP...")
            } else {
                tr("Cài đặt / Đăng ký TSF TIP (Register)...", "Install / Register TSF TIP...")
            };
            AppendMenuW(
                hmenu_tsf,
                MF_STRING,
                IDM_TSF_REGISTER,
                to_wide(reg_label).as_ptr(),
            );
            AppendMenuW(
                hmenu,
                MF_POPUP,
                hmenu_tsf as usize,
                to_wide(tr("Chế độ TSF IME", "TSF IME Mode")).as_ptr(),
            );
        }

        let hmenu_lang = CreatePopupMenu();
        AppendMenuW(
            hmenu_lang,
            MF_STRING | check_flag(!is_en),
            IDM_LANG_VI,
            to_wide("Tiếng Việt").as_ptr(),
        );
        AppendMenuW(
            hmenu_lang,
            MF_STRING | check_flag(is_en),
            IDM_LANG_EN,
            to_wide("English").as_ptr(),
        );
        AppendMenuW(
            hmenu,
            MF_POPUP,
            hmenu_lang as usize,
            to_wide(tr("Ngôn ngữ (Language)", "Language")).as_ptr(),
        );

        AppendMenuW(hmenu, MF_SEPARATOR, 0, null_mut());
        AppendMenuW(
            hmenu,
            MF_STRING,
            IDM_SETTINGS,
            to_wide(&format!("{}{settings_hint}", tr("Bảng điều khiển...", "Control Panel..."))).as_ptr(),
        );
        AppendMenuW(hmenu, MF_SEPARATOR, 0, null_mut());
        AppendMenuW(
            hmenu,
            MF_STRING,
            IDM_RESTART_ADMIN,
            to_wide(tr("Chạy lại với quyền quản trị...", "Restart as Administrator...")).as_ptr(),
        );
        AppendMenuW(
            hmenu,
            MF_STRING,
            IDM_CHECK_UPDATE,
            to_wide(tr("Kiểm tra cập nhật...", "Check for Updates...")).as_ptr(),
        );
        AppendMenuW(
            hmenu,
            MF_STRING,
            IDM_ABOUT,
            to_wide(tr("Thông tin (About)...", "About...")).as_ptr(),
        );
        AppendMenuW(hmenu, MF_SEPARATOR, 0, null_mut());
        AppendMenuW(
            hmenu,
            MF_STRING,
            IDM_EXIT,
            to_wide(tr("Kết thúc (Thoát)", "Exit")).as_ptr(),
        );

        let mut pt: POINT = zeroed();
        GetCursorPos(&mut pt);
        SetForegroundWindow(self.hwnd);
        // Anchor the popup inside the monitor work area so the taskbar
        // (any edge, multi-monitor aware) never covers the menu.
        let mut align = TPM_LEFTALIGN | TPM_BOTTOMALIGN;
        let mut tpmp: TPMPARAMS = zeroed();
        tpmp.cbSize = std::mem::size_of::<TPMPARAMS>() as u32;
        let mut tpmp_arg = null_mut();
        let hmon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
        if !hmon.is_null() {
            let mut mi: MONITORINFO = zeroed();
            mi.cbSize = std::mem::size_of::<MONITORINFO>() as u32;
            if GetMonitorInfoW(hmon, &mut mi) != 0 {
                let m = mi.rcMonitor;
                let w = mi.rcWork;
                // Taskbar strip = monitor rect minus work area.
                let exclude = if w.bottom < m.bottom {
                    RECT { left: w.left, top: w.bottom, right: w.right, bottom: m.bottom }
                } else if w.top > m.top {
                    RECT { left: w.left, top: m.top, right: w.right, bottom: w.top }
                } else if w.right < m.right {
                    RECT { left: w.right, top: w.top, right: m.right, bottom: w.bottom }
                } else if w.left > m.left {
                    RECT { left: m.left, top: w.top, right: w.left, bottom: w.bottom }
                } else {
                    RECT { left: 0, top: 0, right: 0, bottom: 0 }
                };
                if exclude.right > exclude.left && exclude.bottom > exclude.top {
                    tpmp.rcExclude = exclude;
                    tpmp_arg = &mut tpmp;
                }
                // Clamp the anchor into the work area.
                if pt.x < w.left {
                    pt.x = w.left;
                } else if pt.x >= w.right {
                    pt.x = w.right - 1;
                }
                if pt.y < w.top {
                    pt.y = w.top;
                } else if pt.y >= w.bottom {
                    pt.y = w.bottom - 1;
                }
                // Flip alignment when there is not enough room.
                // Menu is ~220px wide and ~370px tall.
                if pt.x + 240 > w.right {
                    align = (align & !TPM_LEFTALIGN) | TPM_RIGHTALIGN;
                }
                if pt.y - w.top < 400 {
                    align = (align & !TPM_BOTTOMALIGN) | TPM_TOPALIGN;
                }
            }
        }
        TrackPopupMenuEx(hmenu, align, pt.x, pt.y, self.hwnd, tpmp_arg);
        PostMessageW(self.hwnd, WM_NULL, 0, 0);
        DestroyMenu(hmenu);
    }
}

impl Drop for TrayIcon {
    fn drop(&mut self) {
        unsafe {
            Shell_NotifyIconW(NIM_DELETE, &self.nid);
            if !self.icon_v.is_null() {
                DestroyIcon(self.icon_v);
            }
            if !self.icon_e.is_null() {
                DestroyIcon(self.icon_e);
            }
            if !self.icon_app.is_null() {
                DestroyIcon(self.icon_app);
            }
            if !self.icon_tsf.is_null() {
                DestroyIcon(self.icon_tsf);
            }
        }
    }
}

pub fn to_wide(s: &str) -> Vec<u16> {
    s.encode_utf16().chain(std::iter::once(0)).collect()
}
