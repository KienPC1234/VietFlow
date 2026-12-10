// VietFlow Windows - Browser Address Bar (Omnibox) Autocomplete Detector
// Licensed under GNU General Public License v3.0 (GPLv3)

use std::ffi::c_void;
use std::ptr::null_mut;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{mpsc, OnceLock};

static IS_FOREGROUND_BROWSER: AtomicBool = AtomicBool::new(false);
static IS_BROWSER_ADDRESS_BAR: AtomicBool = AtomicBool::new(false);
static PROBE_TX: OnceLock<Option<mpsc::SyncSender<()>>> = OnceLock::new();

#[repr(C)]
struct Guid {
    data1: u32,
    data2: u16,
    data3: u16,
    data4: [u8; 8],
}

const CLSID_CUI_AUTOMATION: Guid = Guid {
    data1: 0xFF48DBA4,
    data2: 0x60EF,
    data3: 0x4201,
    data4: [0xAA, 0x87, 0x54, 0x10, 0x3E, 0xEF, 0x59, 0x4E],
};

const IID_IUI_AUTOMATION: Guid = Guid {
    data1: 0x30CBE57D,
    data2: 0xD9D0,
    data3: 0x452A,
    data4: [0xAB, 0x13, 0x7A, 0xC5, 0xAC, 0x48, 0x25, 0xEE],
};

#[link(name = "ole32")]
extern "system" {
    fn CoInitializeEx(pv_reserved: *mut c_void, dw_co_init: u32) -> i32;
    fn CoCreateInstance(
        rclsid: *const Guid,
        p_unk_outer: *mut c_void,
        dw_cls_context: u32,
        riid: *const Guid,
        ppv: *mut *mut c_void,
    ) -> i32;
}

#[link(name = "oleaut32")]
extern "system" {
    fn SysStringLen(bstr: *const u16) -> u32;
    fn SysFreeString(bstr: *mut u16);
}

#[inline]
pub fn is_browser_process(proc_name: Option<&str>) -> bool {
    let Some(name) = proc_name else {
        return false;
    };
    matches!(
        name.to_ascii_lowercase().as_str(),
        "chrome.exe"
            | "msedge.exe"
            | "brave.exe"
            | "browser.exe"
            | "opera.exe"
            | "opera_gx.exe"
            | "vivaldi.exe"
            | "firefox.exe"
            | "zen.exe"
            | "arc.exe"
            | "thorium.exe"
            | "chromium.exe"
            | "comet.exe"
            | "coccoc.exe"
            | "dia.exe"
            | "helium.exe"
            | "floorp.exe"
            | "waterfox.exe"
            | "librewolf.exe"
            | "yandex.exe"
    )
}

#[inline]
pub fn is_omnibox_control(class_name: &str, automation_id: &str) -> bool {
    class_name.contains("OmniboxViewViews")
        || automation_id == "urlbar-input"
        || automation_id.contains("OmniboxViewViews")
}

#[inline]
pub fn is_browser_address_bar_focused() -> bool {
    IS_FOREGROUND_BROWSER.load(Ordering::Relaxed) && IS_BROWSER_ADDRESS_BAR.load(Ordering::Relaxed)
}

unsafe fn com_release(obj: *mut c_void) {
    if obj.is_null() {
        return;
    }
    let vtbl = *(obj as *const *const usize);
    let release: unsafe extern "system" fn(*mut c_void) -> u32 =
        std::mem::transmute(*vtbl.add(2));
    let _ = release(obj);
}

unsafe fn read_bstr_and_free(bstr: *mut u16) -> String {
    if bstr.is_null() {
        return String::new();
    }
    let len = SysStringLen(bstr) as usize;
    let out = if len > 0 {
        String::from_utf16_lossy(std::slice::from_raw_parts(bstr, len))
    } else {
        String::new()
    };
    SysFreeString(bstr);
    out
}

unsafe fn probe_focused_omnibox(uia: *mut c_void) -> bool {
    if uia.is_null() {
        return false;
    }
    let vtbl = *(uia as *const *const usize);
    // IUIAutomation::GetFocusedElement = vtable slot 8
    let get_focused: unsafe extern "system" fn(*mut c_void, *mut *mut c_void) -> i32 =
        std::mem::transmute(*vtbl.add(8));
    let mut elem: *mut c_void = null_mut();
    if get_focused(uia, &mut elem) < 0 || elem.is_null() {
        return false;
    }

    let elem_vtbl = *(elem as *const *const usize);
    // IUIAutomationElement::get_CurrentAutomationId = slot 29, get_CurrentClassName = slot 30
    let get_auto_id: unsafe extern "system" fn(*mut c_void, *mut *mut u16) -> i32 =
        std::mem::transmute(*elem_vtbl.add(29));
    let get_class: unsafe extern "system" fn(*mut c_void, *mut *mut u16) -> i32 =
        std::mem::transmute(*elem_vtbl.add(30));

    let mut auto_bstr: *mut u16 = null_mut();
    let mut class_bstr: *mut u16 = null_mut();
    let _ = get_auto_id(elem, &mut auto_bstr);
    let _ = get_class(elem, &mut class_bstr);
    let auto_id = read_bstr_and_free(auto_bstr);
    let class_name = read_bstr_and_free(class_bstr);
    com_release(elem);

    is_omnibox_control(&class_name, &auto_id)
}

pub fn prewarm_omnibox_probe() {
    let _ = PROBE_TX.get_or_init(|| {
        let (tx, rx) = mpsc::sync_channel::<()>(1);
        match std::thread::Builder::new()
            .name("vf-omnibox-probe".to_string())
            .spawn(move || unsafe {
                const COINIT_MULTITHREADED: u32 = 0x0;
                const CLSCTX_INPROC_SERVER: u32 = 0x1;
                let _ = CoInitializeEx(null_mut(), COINIT_MULTITHREADED);
                let mut uia: *mut c_void = null_mut();
                let hr = CoCreateInstance(
                    &CLSID_CUI_AUTOMATION,
                    null_mut(),
                    CLSCTX_INPROC_SERVER,
                    &IID_IUI_AUTOMATION,
                    &mut uia,
                );
                if hr < 0 || uia.is_null() {
                    return;
                }
                while rx.recv().is_ok() {
                    while rx.try_recv().is_ok() {}
                    if !IS_FOREGROUND_BROWSER.load(Ordering::Acquire) {
                        IS_BROWSER_ADDRESS_BAR.store(false, Ordering::Release);
                        continue;
                    }
                    let focused_omnibox = probe_focused_omnibox(uia);
                    if IS_FOREGROUND_BROWSER.load(Ordering::Acquire) {
                        IS_BROWSER_ADDRESS_BAR.store(focused_omnibox, Ordering::Release);
                    }
                }
                com_release(uia);
            }) {
            Ok(_) => Some(tx),
            Err(_) => None,
        }
    });
}

#[inline]
fn trigger_probe() {
    if let Some(Some(tx)) = PROBE_TX.get() {
        let _ = tx.try_send(());
    }
}

pub fn on_foreground_changed(proc_name: Option<&str>) {
    let is_browser = is_browser_process(proc_name);
    IS_FOREGROUND_BROWSER.store(is_browser, Ordering::Release);
    if !is_browser {
        IS_BROWSER_ADDRESS_BAR.store(false, Ordering::Release);
    } else {
        trigger_probe();
    }
}

pub fn on_object_focus_event() {
    if IS_FOREGROUND_BROWSER.load(Ordering::Acquire) {
        trigger_probe();
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn recognizes_browsers_and_omnibox_controls() {
        assert!(is_browser_process(Some("chrome.exe")));
        assert!(is_browser_process(Some("MSEdge.exe")));
        assert!(is_browser_process(Some("browser.exe")));
        assert!(is_browser_process(Some("firefox.exe")));
        assert!(!is_browser_process(Some("notepad.exe")));
        assert!(!is_browser_process(None));

        assert!(is_omnibox_control("OmniboxViewViews", ""));
        assert!(is_omnibox_control("BraveOmniboxViewViews", ""));
        assert!(is_omnibox_control("MozillaWindowClass", "urlbar-input"));
        assert!(!is_omnibox_control("Chrome_RenderWidgetHostHWND", ""));
    }
}
