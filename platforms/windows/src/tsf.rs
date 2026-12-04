// VietFlow Windows - Text Services Framework (TSF) Manager & Cross-Process IPC
// Licensed under GNU General Public License v3.0 (GPLv3)

use crate::config::AppConfig;
use crate::tray::to_wide;
use std::ffi::c_void;
use std::os::windows::process::CommandExt;
use std::path::PathBuf;
use std::sync::atomic::{AtomicU32, Ordering};
use std::sync::Mutex;
use windows_sys::Win32::Foundation::{
    CloseHandle, FreeLibrary, GetLastError, ERROR_CANCELLED, HANDLE, INVALID_HANDLE_VALUE,
    WAIT_OBJECT_0,
};
use windows_sys::Win32::Security::SECURITY_ATTRIBUTES;

#[link(name = "advapi32")]
extern "system" {
    fn OpenProcessToken(process: HANDLE, desired: u32, token: *mut HANDLE) -> i32;
    fn GetTokenInformation(
        token: HANDLE,
        info_class: i32,
        buffer: *mut c_void,
        size: u32,
        needed: *mut u32,
    ) -> i32;
    fn ConvertSidToStringSidW(sid: *mut c_void, sid_string: *mut *mut u16) -> i32;
    fn ConvertStringSecurityDescriptorToSecurityDescriptorW(
        string_sd: *const u16,
        revision: u32,
        security_descriptor: *mut *mut c_void,
        length: *mut u32,
    ) -> i32;
}
#[link(name = "kernel32")]
extern "system" {
    fn GetCurrentProcess() -> HANDLE;
    fn LocalFree(memory: *mut c_void) -> *mut c_void;
}

#[repr(C)]
#[derive(Clone, Copy)]
struct SidAndAttributes {
    sid: *mut c_void,
    attributes: u32,
}
fn current_user_sid() -> Option<String> {
    unsafe {
        let mut token: HANDLE = std::ptr::null_mut();
        if OpenProcessToken(GetCurrentProcess(), 0x0008, &mut token) == 0 {
            return None;
        }
        let result = (|| {
            let mut required = 0u32;
            GetTokenInformation(token, 1, std::ptr::null_mut(), 0, &mut required);
            if required == 0 || required > 64 * 1024 {
                return None;
            }
            let mut data = vec![0u8; required as usize];
            if GetTokenInformation(token, 1, data.as_mut_ptr().cast(), required, &mut required) == 0
            {
                return None;
            }
            let entry = std::ptr::read_unaligned(data.as_ptr().cast::<SidAndAttributes>());
            let mut text: *mut u16 = std::ptr::null_mut();
            if entry.sid.is_null() || ConvertSidToStringSidW(entry.sid, &mut text) == 0 {
                return None;
            }
            let mut len = 0;
            while *text.add(len) != 0 && len < 256 {
                len += 1;
            }
            let sid = String::from_utf16_lossy(std::slice::from_raw_parts(text, len));
            LocalFree(text.cast());
            if sid.starts_with("S-1-") {
                Some(sid)
            } else {
                None
            }
        })();
        CloseHandle(token);
        result
    }
}

use windows_sys::Win32::System::LibraryLoader::{GetProcAddress, LoadLibraryW};
use windows_sys::Win32::System::Memory::{
    CreateFileMappingW, MapViewOfFile, UnmapViewOfFile, FILE_MAP_ALL_ACCESS,
    MEMORY_MAPPED_VIEW_ADDRESS, PAGE_READWRITE,
};
use windows_sys::Win32::System::Registry::{
    RegCloseKey, RegOpenKeyExW, HKEY, HKEY_CLASSES_ROOT, HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE,
    KEY_READ,
};
use windows_sys::Win32::System::Threading::{GetExitCodeProcess, WaitForSingleObject};
use windows_sys::Win32::UI::Shell::{ShellExecuteExW, SEE_MASK_NOCLOSEPROCESS, SHELLEXECUTEINFOW};
use windows_sys::Win32::UI::WindowsAndMessaging::SW_HIDE;

// Separate owner-controlled read-mostly configuration from the untrusted
// per-foreground focus signal. AppContainers can READ config, but can WRITE
// only the focus map. Versioned names avoid old 56-byte v1 mappings.
const CONFIG_MAP_NAME: &str = "Local\\VietFlow_TSF_Config_v2";
const FOCUS_MAP_NAME: &str = "Local\\VietFlow_TSF_Focus_v2";

#[repr(C)]
#[derive(Clone, Copy, Debug)]
pub struct TsfSharedConfig {
    pub enabled: u32,
    pub method: u32,
    pub charset: u32,
    pub modern_style: u32,
    pub spell_check: u32,
    pub free_marking: u32,
    pub auto_restore: u32,
    pub auto_switch_by_typing: u32,
    pub enable_macro: u32,
    pub version: u32,
    pub sequence: u32, // even=stable, odd=writer is publishing
    pub reserved: u32,
}
impl Default for TsfSharedConfig {
    fn default() -> Self {
        Self {
            enabled: 1,
            method: 0,
            charset: 0,
            modern_style: 1,
            spell_check: 1,
            free_marking: 1,
            auto_restore: 1,
            auto_switch_by_typing: 1,
            enable_macro: 1,
            version: 2,
            sequence: 0,
            reserved: 0,
        }
    }
}
/// Only publish values representable by the versioned native IPC contract.
/// Malformed user JSON or a caller's raw u32 must not wrap on the C++ FFI side.
/// Keep this deliberately aligned with the InputMethod and CharsetId enums.
fn normalized_tsf_ipc_config(source: &TsfSharedConfig) -> TsfSharedConfig {
    let mut cfg = *source;
    cfg.method = if cfg.method <= 5 { cfg.method } else { 0 };
    cfg.charset = if cfg.charset <= 4 { cfg.charset } else { 0 };
    fn flag(value: u32) -> u32 {
        if value <= 1 {
            value
        } else {
            0
        }
    }
    cfg.enabled = flag(cfg.enabled);
    cfg.modern_style = flag(cfg.modern_style);
    cfg.spell_check = flag(cfg.spell_check);
    cfg.free_marking = flag(cfg.free_marking);
    cfg.auto_restore = flag(cfg.auto_restore);
    cfg.auto_switch_by_typing = flag(cfg.auto_switch_by_typing);
    cfg.enable_macro = flag(cfg.enable_macro);
    cfg.version = 2;
    cfg.reserved = 0;
    cfg
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Default)]
pub struct TsfFocusState {
    pub last_active_tick: u64,
    pub last_active_pid: u32,
    pub is_composing: u32,
}

pub struct SharedConfigWriter {
    mapping: HANDLE,
    view: *mut TsfSharedConfig,
    focus_mapping: HANDLE,
    focus_view: *mut TsfFocusState,
}
unsafe impl Send for SharedConfigWriter {}
unsafe impl Sync for SharedConfigWriter {}

/// Create a mapping whose DACL grants the exact current user, SYSTEM and
/// Administrators full access. AppContainers get config READ only, or focus
/// READ/WRITE so the TIP may report thread focus without changing settings.
unsafe fn create_secure_mapping(
    name: &str,
    size: u32,
    appcontainer_can_write: bool,
) -> Option<(HANDLE, *mut c_void)> {
    let user_sid = current_user_sid()?;
    let package_rights = if appcontainer_can_write { "GRGW" } else { "GR" };
    // Focus reports from UWP/AppContainer run at low integrity. Only this
    // small advisory map gets a low mandatory label; the config remains
    // a medium-integrity, owner-writable mapping.
    let label = if appcontainer_can_write {
        "S:(ML;;NW;;;LW)"
    } else {
        ""
    };
    let sddl =
        format!("D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;{user_sid})(A;;{package_rights};;;AC){label}");
    let mut sd: *mut c_void = std::ptr::null_mut();
    let wide_sd = to_wide(&sddl);
    if ConvertStringSecurityDescriptorToSecurityDescriptorW(
        wide_sd.as_ptr(),
        1,
        &mut sd,
        std::ptr::null_mut(),
    ) == 0
        || sd.is_null()
    {
        return None;
    }
    let attrs = SECURITY_ATTRIBUTES {
        nLength: std::mem::size_of::<SECURITY_ATTRIBUTES>() as u32,
        lpSecurityDescriptor: sd,
        bInheritHandle: 0,
    };
    let wide_name = to_wide(name);
    let mapping = CreateFileMappingW(
        INVALID_HANDLE_VALUE,
        &attrs,
        PAGE_READWRITE,
        0,
        size,
        wide_name.as_ptr(),
    );
    LocalFree(sd);
    if mapping.is_null() {
        return None;
    }
    let mapped = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, size as usize);
    if mapped.Value.is_null() {
        CloseHandle(mapping);
        return None;
    }
    Some((mapping, mapped.Value))
}

/// Atomically claim the odd seqlock epoch, even if another VietFlow daemon
/// process has opened the same session-local mapping. A load-then-store
/// sequence would allow both writers to publish simultaneously.
fn try_claim_config_write(sequence: &AtomicU32) -> Option<u32> {
    // Bounded retry: sync_tsf_config can run from the keyboard hot path.
    // Never wait indefinitely for a stalled/untrusted second process.
    for _ in 0..16 {
        let old = sequence.load(Ordering::Acquire);
        if old & 1 != 0 {
            std::hint::spin_loop();
            continue;
        }
        if sequence
            .compare_exchange(
                old,
                old.wrapping_add(1),
                Ordering::SeqCst,
                Ordering::Acquire,
            )
            .is_ok()
        {
            return Some(old);
        }
        std::hint::spin_loop();
    }
    None
}

impl SharedConfigWriter {
    pub fn new() -> Option<Self> {
        unsafe {
            let (mapping, ptr) = create_secure_mapping(
                CONFIG_MAP_NAME,
                std::mem::size_of::<TsfSharedConfig>() as u32,
                false,
            )?;
            let (focus_mapping, focus_ptr) = match create_secure_mapping(
                FOCUS_MAP_NAME,
                std::mem::size_of::<TsfFocusState>() as u32,
                true,
            ) {
                Some(v) => v,
                None => {
                    UnmapViewOfFile(MEMORY_MAPPED_VIEW_ADDRESS { Value: ptr });
                    CloseHandle(mapping);
                    return None;
                }
            };
            let view = ptr.cast::<TsfSharedConfig>();
            if (*view).version != 2 {
                std::ptr::write(view, TsfSharedConfig::default());
            }
            let focus_view = focus_ptr.cast::<TsfFocusState>();
            // Focus is owned and published by the C++ TIP, not the daemon.
            Some(Self {
                mapping,
                view,
                focus_mapping,
                focus_view,
            })
        }
    }
    pub fn update(&mut self, cfg: &TsfSharedConfig) {
        if self.view.is_null() {
            return;
        }
        let cfg = normalized_tsf_ipc_config(cfg);
        unsafe {
            let ptr = self.view;
            let sequence = &*std::ptr::addr_of!((*ptr).sequence).cast::<AtomicU32>();
            let Some(old) = try_claim_config_write(sequence) else {
                return; // Failed to claim this update; do not tear another writer's snapshot.
            };
            // The odd marker must become visible before any shared field is
            // modified, including on ARM64's weaker memory-ordering model.
            std::sync::atomic::fence(Ordering::SeqCst);
            std::ptr::write_volatile(std::ptr::addr_of_mut!((*ptr).enabled), cfg.enabled);
            std::ptr::write_volatile(std::ptr::addr_of_mut!((*ptr).method), cfg.method);
            std::ptr::write_volatile(std::ptr::addr_of_mut!((*ptr).charset), cfg.charset);
            std::ptr::write_volatile(
                std::ptr::addr_of_mut!((*ptr).modern_style),
                cfg.modern_style,
            );
            std::ptr::write_volatile(std::ptr::addr_of_mut!((*ptr).spell_check), cfg.spell_check);
            std::ptr::write_volatile(
                std::ptr::addr_of_mut!((*ptr).free_marking),
                cfg.free_marking,
            );
            std::ptr::write_volatile(
                std::ptr::addr_of_mut!((*ptr).auto_restore),
                cfg.auto_restore,
            );
            std::ptr::write_volatile(
                std::ptr::addr_of_mut!((*ptr).auto_switch_by_typing),
                cfg.auto_switch_by_typing,
            );
            std::ptr::write_volatile(
                std::ptr::addr_of_mut!((*ptr).enable_macro),
                cfg.enable_macro,
            );
            std::ptr::write_volatile(std::ptr::addr_of_mut!((*ptr).version), cfg.version);
            std::ptr::write_volatile(std::ptr::addr_of_mut!((*ptr).reserved), cfg.reserved);
            // Publish all fields before making the sequence even again.
            std::sync::atomic::fence(Ordering::SeqCst);
            sequence.store(old.wrapping_add(2), Ordering::SeqCst);
        }
    }
}
impl Drop for SharedConfigWriter {
    fn drop(&mut self) {
        unsafe {
            if !self.view.is_null() {
                UnmapViewOfFile(MEMORY_MAPPED_VIEW_ADDRESS {
                    Value: self.view.cast(),
                });
            }
            if !self.focus_view.is_null() {
                UnmapViewOfFile(MEMORY_MAPPED_VIEW_ADDRESS {
                    Value: self.focus_view.cast(),
                });
            }
            if !self.mapping.is_null() {
                CloseHandle(self.mapping);
            }
            if !self.focus_mapping.is_null() {
                CloseHandle(self.focus_mapping);
            }
        }
    }
}

static SHARED_WRITER: Mutex<Option<SharedConfigWriter>> = Mutex::new(None);

/// A nonblocking read of TSF focus from the shared config mapping.
/// This is used by the low-level keyboard hook: it must not wait for mutex
/// contention or do registry/disk probes on the keystroke hot path.
fn try_get_tsf_active_pid() -> Option<u32> {
    let lock = SHARED_WRITER.try_lock().ok()?;
    let writer = match lock.as_ref() {
        Some(writer) if !writer.focus_view.is_null() => writer,
        _ => return Some(0),
    };
    Some(unsafe {
        std::ptr::read_volatile(std::ptr::addr_of!((*writer.focus_view).last_active_pid))
    })
}

/// Returns the active TSF process ID, or 0 if unavailable.
pub fn get_tsf_active_pid() -> u32 {
    try_get_tsf_active_pid().unwrap_or(0)
}

#[inline]
fn tip_owns_foreground(foreground_pid: u32, active_pid: u32) -> bool {
    foreground_pid != 0 && foreground_pid == active_pid
}

/// The hook already caches whether the TIP is registered; check only its
/// published focus PID here. On a concurrent configuration update, yield the
/// current event instead of risking a double insertion into a TSF text field.
pub fn is_tsf_active_for_pid(pid: u32) -> bool {
    if pid == 0 {
        return false;
    }
    try_get_tsf_active_pid()
        .map(|active_pid| tip_owns_foreground(pid, active_pid))
        .unwrap_or(true)
}

#[cfg(test)]
mod focus_tests {
    use super::tip_owns_foreground;

    #[test]
    fn only_matching_nonzero_foreground_pid_is_owned_by_tsf() {
        assert!(tip_owns_foreground(101, 101));
        assert!(!tip_owns_foreground(101, 102));
        assert!(!tip_owns_foreground(101, 0));
        assert!(!tip_owns_foreground(0, 101));
    }
}

/// TSF mode is defined solely by the Windows registration of the TIP. Once
/// registered, the in-process TIP owns typing and Windows language switching
/// (Win+Space) controls V/E state.
pub fn is_tsf_mode_active() -> bool {
    is_tsf_registered() && is_tsf_dll_present()
}

/// Publishes engine options to the in-process TIP instances.
///
/// `enabled` is written as 1 only while TSF mode is active and Vietnamese input
/// is currently enabled. When the user switches to English or an excluded app is
/// focused, `enabled` is 0 so the TIP passes all keystrokes untouched.
pub fn sync_tsf_config(config: &AppConfig, enabled: bool) {
    sync_tsf_config_with_profile(config, None, enabled);
}

/// Publishes engine options (with optional foreground per-app profile overrides)
/// to the in-process TIP instances.
pub fn sync_tsf_config_with_profile(
    config: &AppConfig,
    profile: Option<&crate::config::AppProfile>,
    enabled: bool,
) {
    let tip_enabled = is_tsf_mode_active() && enabled;
    let mut lock = match SHARED_WRITER.lock() {
        Ok(l) => l,
        Err(_) => return,
    };

    if lock.is_none() {
        *lock = SharedConfigWriter::new();
    }

    if let Some(writer) = lock.as_mut() {
        let method = profile.and_then(|p| p.method).unwrap_or(config.method) as u32;
        let charset = profile.and_then(|p| p.charset).unwrap_or(config.charset) as u32;
        let macro_ok =
            config.enable_macro && profile.and_then(|p| p.allow_macro).unwrap_or(true);
        let tsf_cfg = TsfSharedConfig {
            enabled: if tip_enabled { 1 } else { 0 },
            method,
            charset,
            modern_style: if config.modern_style { 1 } else { 0 },
            spell_check: if config.spell_check { 1 } else { 0 },
            free_marking: if config.free_marking { 1 } else { 0 },
            auto_restore: if config.auto_restore { 1 } else { 0 },
            auto_switch_by_typing: if config.auto_switch_by_typing { 1 } else { 0 },
            enable_macro: if macro_ok { 1 } else { 0 },
            version: 2,
            sequence: 0,
            reserved: 0,
        };
        writer.update(&tsf_cfg);
    }
}

pub const CLSID_STR: &str = "{02B8B9EC-2D3E-42B6-97C0-26043A29BFCB}";
pub const PROFILE_STR: &str = "{FBA81B7C-5EAD-454F-9F81-413780E9A0BA}";

pub const LEGACY_CLSID_STR: &str = "{7C2B5E10-9A31-4B8F-B623-192E48270101}";
pub const LEGACY_PROFILE_STR: &str = "{7C2B5E11-9A31-4B8F-B623-192E48270102}";

/// Locates the `vietflow_tsf.dll` (or legacy `vietflow_tip.dll`) file.
/// First checks the same directory as the executable, then working directory and target dirs.
pub fn tsf_dll_path() -> Option<PathBuf> {
    let dll_names = ["vietflow_tsf.dll", "vietflow_tip.dll"];
    if let Ok(exe) = std::env::current_exe() {
        if let Some(parent) = exe.parent() {
            for name in &dll_names {
                let direct = parent.join(name);
                if direct.is_file() {
                    return Some(direct);
                }
            }
            if let Some(grandparent) = parent.parent() {
                for name in &dll_names {
                    let in_profile = grandparent.join(name);
                    if in_profile.is_file() {
                        return Some(in_profile);
                    }
                }
                if let Some(great) = grandparent.parent() {
                    for name in &dll_names {
                        let in_release = great.join("release").join(name);
                        if in_release.is_file() {
                            return Some(in_release);
                        }
                        let in_debug = great.join("debug").join(name);
                        if in_debug.is_file() {
                            return Some(in_debug);
                        }
                    }
                }
            }
        }
    }
    if let Ok(mut dir) = std::env::current_dir() {
        for _ in 0..4 {
            for name in &dll_names {
                let direct = dir.join(name);
                if direct.is_file() {
                    return Some(direct);
                }
                let target_rel = dir.join("target").join("release").join(name);
                if target_rel.is_file() {
                    return Some(target_rel);
                }
                let dist_rel = dir.join("dist").join(name);
                if dist_rel.is_file() {
                    return Some(dist_rel);
                }
            }
            if !dir.pop() {
                break;
            }
        }
    }
    None
}

/// Returns true if `vietflow_tsf.dll` (or `vietflow_tip.dll`) is present on the system.
/// If false, any TSF IME options must be completely hidden from user.
pub fn is_tsf_dll_present() -> bool {
    tsf_dll_path().is_some()
}

/// Checks whether the VietFlow TIP COM CLSID and LanguageProfile are genuinely registered.
/// Validates both the COM InprocServer32 registration and HKLM CTF profile, and checks
/// HKCU to ensure the profile is not disabled (Enable == 0).
pub fn is_tsf_registered() -> bool {
    unsafe {
        // 1. Verify COM InprocServer32 exists. Without COM registration, Windows cannot load the TIP.
        let clsid_subkey = to_wide(&format!(
            "SOFTWARE\\Classes\\CLSID\\{CLSID_STR}\\InprocServer32\0"
        ));
        let mut hkey: HKEY = std::ptr::null_mut();
        let mut com_registered = RegOpenKeyExW(
            HKEY_LOCAL_MACHINE,
            clsid_subkey.as_ptr(),
            0,
            KEY_READ,
            &mut hkey,
        ) == 0;
        if com_registered {
            RegCloseKey(hkey);
        } else {
            let clsid_hkcr = to_wide(&format!("CLSID\\{CLSID_STR}\\InprocServer32\0"));
            if RegOpenKeyExW(
                HKEY_CLASSES_ROOT,
                clsid_hkcr.as_ptr(),
                0,
                KEY_READ,
                &mut hkey,
            ) == 0
            {
                com_registered = true;
                RegCloseKey(hkey);
            }
        }
        if !com_registered {
            return false;
        }

        // 2. Verify CTF TIP LanguageProfile exists in HKLM or HKCU (0x0000042a primary, 0x00000409 legacy fallback)
        let check_profile = |hive: HKEY, prefix: &str, lang: &str| -> bool {
            let subkey = to_wide(&format!(
                "{prefix}\\Microsoft\\CTF\\TIP\\{CLSID_STR}\\LanguageProfile\\{lang}\\{PROFILE_STR}\0"
            ));
            let mut hk: HKEY = std::ptr::null_mut();
            let ok = RegOpenKeyExW(hive, subkey.as_ptr(), 0, KEY_READ, &mut hk) == 0;
            if ok {
                RegCloseKey(hk);
            }
            ok
        };

        let hklm_profile_ok = check_profile(HKEY_LOCAL_MACHINE, "SOFTWARE", "0x0000042a")
            || check_profile(HKEY_LOCAL_MACHINE, "SOFTWARE", "0x00000409");
        let hkcu_profile_ok = check_profile(HKEY_CURRENT_USER, "Software", "0x0000042a")
            || check_profile(HKEY_CURRENT_USER, "Software", "0x00000409");

        if !hklm_profile_ok && !hkcu_profile_ok {
            return false;
        }

        // 3. If present in HKCU, make sure Enable != 0
        for lang in ["0x0000042a", "0x00000409"] {
            let hkcu_subkey = to_wide(&format!(
                "Software\\Microsoft\\CTF\\TIP\\{CLSID_STR}\\LanguageProfile\\{lang}\\{PROFILE_STR}\0"
            ));
            let mut hkey_hkcu: HKEY = std::ptr::null_mut();
            if RegOpenKeyExW(
                HKEY_CURRENT_USER,
                hkcu_subkey.as_ptr(),
                0,
                KEY_READ,
                &mut hkey_hkcu,
            ) == 0
            {
                let mut enable_val: u32 = 0;
                let mut val_type: u32 = 0;
                let mut val_size: u32 = std::mem::size_of::<u32>() as u32;
                let enable_name = to_wide("Enable\0");
                let query_res = windows_sys::Win32::System::Registry::RegQueryValueExW(
                    hkey_hkcu,
                    enable_name.as_ptr(),
                    std::ptr::null_mut(),
                    &mut val_type,
                    &mut enable_val as *mut u32 as *mut u8,
                    &mut val_size,
                );
                RegCloseKey(hkey_hkcu);
                if query_res == 0 && enable_val == 0 {
                    return false;
                }
            }
        }

        true
    }
}

/// Note: SetDefaultLayoutOrTip is deliberately not called at runtime. It makes
/// Explorer synchronously tear down and reload every input stack, which hangs
/// the shell. Runtime state reaches the TIP through shared memory instead.
pub fn call_set_default_layout_or_tip(layout_str: &str) -> bool {
    unsafe {
        let input_mod = LoadLibraryW(to_wide("input.dll\0").as_ptr());
        if input_mod.is_null() {
            return false;
        }
        let proc = GetProcAddress(input_mod, c"SetDefaultLayoutOrTip".as_ptr() as *const _);
        let mut ok = false;
        if let Some(func) = proc {
            type FnSetDefaultLayoutOrTip =
                unsafe extern "system" fn(*const u16, u32) -> windows_sys::core::BOOL;
            let func: FnSetDefaultLayoutOrTip = std::mem::transmute(func);
            let wide = to_wide(&format!("{layout_str}\0"));
            ok = func(wide.as_ptr(), 0) != 0;
        }
        FreeLibrary(input_mod);
        ok
    }
}

const ILOT_UNINSTALL: u32 = 0x00000001;
const ILOT_DEFPROFILE: u32 = 0x00000002;

pub fn call_install_layout_or_tip(layout_str: &str, uninstall: bool) -> bool {
    unsafe {
        let input_mod = LoadLibraryW(to_wide("input.dll\0").as_ptr());
        if input_mod.is_null() {
            return false;
        }
        let proc = GetProcAddress(input_mod, c"InstallLayoutOrTip".as_ptr() as *const _);
        let mut ok = false;
        if let Some(func) = proc {
            type FnInstallLayoutOrTip =
                unsafe extern "system" fn(*const u16, u32) -> windows_sys::core::BOOL;
            let func: FnInstallLayoutOrTip = std::mem::transmute(func);
            let wide = to_wide(&format!("{layout_str}\0"));
            let flags = if uninstall {
                ILOT_UNINSTALL
            } else {
                ILOT_DEFPROFILE
            };
            ok = func(wide.as_ptr(), flags) != 0;
        }
        FreeLibrary(input_mod);
        ok
    }
}

fn run_elevated_wait(file: &str, params: &str) -> Result<(), String> {
    unsafe {
        #[link(name = "shell32")]
        extern "system" {
            fn IsUserAnAdmin() -> windows_sys::core::BOOL;
        }

        // If the current process is already elevated (e.g. running under Administrator or SYSTEM during MSI setup),
        // spawn directly using Command to avoid UAC prompt failure in non-interactive/SYSTEM contexts.
        if IsUserAnAdmin() != 0 {
            let mut cmd = std::process::Command::new(file);
            cmd.raw_arg(params);
            match cmd.status() {
                Ok(status) if status.success() => return Ok(()),
                Ok(status) => {
                    return Err(format!(
                        "Tiến trình hoàn tất với mã lỗi: {:?}",
                        status.code()
                    ))
                }
                Err(e) => return Err(format!("Không thể khởi chạy {file}: {e}")),
            }
        }

        let file_wide = to_wide(&format!("{file}\0"));
        let params_wide = to_wide(&format!("{params}\0"));
        let verb_wide = to_wide("runas\0");

        let mut sei: SHELLEXECUTEINFOW = std::mem::zeroed();
        sei.cbSize = std::mem::size_of::<SHELLEXECUTEINFOW>() as u32;
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.lpVerb = verb_wide.as_ptr();
        sei.lpFile = file_wide.as_ptr();
        sei.lpParameters = params_wide.as_ptr();
        sei.nShow = SW_HIDE;

        let ret = ShellExecuteExW(&mut sei);
        if ret == 0 {
            let err = GetLastError();
            if err == ERROR_CANCELLED {
                return Err(
                    "Thao tác bị hủy bởi người dùng (yêu cầu quyền Administrator).".to_string(),
                );
            }
            return Err(format!("ShellExecuteExW thất bại (mã lỗi: {err})"));
        }

        if !sei.hProcess.is_null() && sei.hProcess != INVALID_HANDLE_VALUE {
            let wait_res = WaitForSingleObject(sei.hProcess, 30_000);
            let mut exit_code: u32 = 0;
            GetExitCodeProcess(sei.hProcess, &mut exit_code);
            CloseHandle(sei.hProcess);

            if wait_res == WAIT_OBJECT_0 && exit_code == 0 {
                Ok(())
            } else {
                Err(format!("Tiến trình hoàn tất với mã lỗi: {exit_code}"))
            }
        } else {
            Ok(())
        }
    }
}

unsafe fn delete_hkcu_tree(subkey: &str) {
    let wide = to_wide(&format!("{subkey}\0"));
    #[link(name = "advapi32")]
    extern "system" {
        fn RegDeleteTreeW(hKey: HKEY, lpSubKey: *const u16) -> i32;
    }
    let _ = RegDeleteTreeW(HKEY_CURRENT_USER, wide.as_ptr());
}

// Test binaries may run on developer machines with a registered, live TIP.
// Never alter TSF registrations, HKCU layouts or machine-wide COM from
// cargo test; explicit VM acceptance must use a non-test executable.
#[cfg(test)]
fn require_tsf_mutation_outside_test() -> Result<(), String> {
    Err("TSF registration changes are disabled in Rust test builds".into())
}

#[cfg(not(test))]
fn require_tsf_mutation_outside_test() -> Result<(), String> {
    Ok(())
}

/// Removes redundant plain Vietnamese keyboard layouts (`042A:0000042A` "VIE - Vietnamese"
/// and `042A:00000409` "VIE - US") so Windows `Win + Space` shows only `ENG` and `VietFlow TSF`.
pub fn cleanup_redundant_vietnamese_layouts() {
    call_install_layout_or_tip("042A:0000042A", true);
    call_install_layout_or_tip("042A:00000409", true);
    unsafe {
        #[link(name = "advapi32")]
        extern "system" {
            fn RegDeleteValueW(hKey: HKEY, lpValueName: *const u16) -> i32;
            fn RegEnumValueW(
                hKey: HKEY,
                dwIndex: u32,
                lpValueName: *mut u16,
                lpcchValueName: *mut u32,
                lpReserved: *mut u32,
                lpType: *mut u32,
                lpData: *mut u8,
                lpcbData: *mut u32,
            ) -> i32;
        }
        #[link(name = "user32")]
        extern "system" {
            fn UnloadKeyboardLayout(hkl: *mut c_void) -> i32;
        }
        let mut hsub: HKEY = std::ptr::null_mut();
        let sub_path = to_wide("Keyboard Layout\\Substitutes\0");
        if RegOpenKeyExW(HKEY_CURRENT_USER, sub_path.as_ptr(), 0, 0x0002 /* KEY_SET_VALUE */, &mut hsub) == 0 && !hsub.is_null() {
            for name in ["0000042a\0", "0000042A\0", "d001042a\0", "d001042A\0"] {
                let w = to_wide(name);
                let _ = RegDeleteValueW(hsub, w.as_ptr());
            }
            RegCloseKey(hsub);
        }

        let mut hpreload: HKEY = std::ptr::null_mut();
        let preload_path = to_wide("Keyboard Layout\\Preload\0");
        if RegOpenKeyExW(
            HKEY_CURRENT_USER,
            preload_path.as_ptr(),
            0,
            KEY_READ | 0x0002,
            &mut hpreload,
        ) == 0
            && !hpreload.is_null()
        {
            let mut to_delete: Vec<Vec<u16>> = Vec::new();
            let mut idx = 0u32;
            loop {
                let mut name_buf = [0u16; 64];
                let mut name_len = name_buf.len() as u32;
                let mut val_type = 0u32;
                let mut data_buf = [0u16; 64];
                let mut data_bytes = (data_buf.len() * 2) as u32;
                let rc = RegEnumValueW(
                    hpreload,
                    idx,
                    name_buf.as_mut_ptr(),
                    &mut name_len,
                    std::ptr::null_mut(),
                    &mut val_type,
                    data_buf.as_mut_ptr().cast(),
                    &mut data_bytes,
                );
                if rc != 0 {
                    break;
                }
                idx += 1;
                if val_type == 1 /* REG_SZ */ {
                    let s_len = data_buf.iter().position(|&c| c == 0).unwrap_or(data_buf.len());
                    let val = String::from_utf16_lossy(&data_buf[..s_len]).to_ascii_lowercase();
                    if val == "0000042a" || val == "d001042a" {
                        to_delete.push(name_buf[..=name_len as usize].to_vec());
                    }
                }
            }
            for name in to_delete {
                let _ = RegDeleteValueW(hpreload, name.as_ptr());
            }
            RegCloseKey(hpreload);
        }

        let mut hvi: HKEY = std::ptr::null_mut();
        let vi_path = to_wide("Control Panel\\International\\User Profile\\vi\0");
        if RegOpenKeyExW(HKEY_CURRENT_USER, vi_path.as_ptr(), 0, 0x0002, &mut hvi) == 0 && !hvi.is_null() {
            for name in ["042A:00000409\0", "042A:0000042A\0", "042a:00000409\0", "042a:0000042a\0"] {
                let w = to_wide(name);
                let _ = RegDeleteValueW(hvi, w.as_ptr());
            }
            RegCloseKey(hvi);
        }

        for hkl_val in [0x0409_042Ausize, 0x042A_042Ausize, 0xD001_042Ausize, 0xF001_042Ausize] {
            let _ = UnloadKeyboardLayout(hkl_val as *mut c_void);
        }
    }
}

/// After unregistering VietFlow TSF, remove the auto-added `vi` language entry from
/// `Control Panel\International\User Profile` if no other Vietnamese TIPs remain
/// and the user has at least one other language (e.g. `en-US`), preventing a stuck
/// unremovable `VIE - US keyboard` entry in `Win + Space`.
unsafe fn remove_vietnamese_profile_if_empty() {
    #[link(name = "advapi32")]
    extern "system" {
        fn RegEnumValueW(
            hKey: HKEY,
            dwIndex: u32,
            lpValueName: *mut u16,
            lpcchValueName: *mut u32,
            lpReserved: *mut u32,
            lpType: *mut u32,
            lpData: *mut u8,
            lpcbData: *mut u32,
        ) -> i32;
        fn RegSetValueExW(
            hKey: HKEY,
            lpValueName: *const u16,
            reserved: u32,
            dwType: u32,
            lpData: *const u8,
            cbData: u32,
        ) -> i32;
    }

    let mut has_other_tips = false;
    let mut hvi: HKEY = std::ptr::null_mut();
    let vi_path = to_wide("Control Panel\\International\\User Profile\\vi\0");
    if RegOpenKeyExW(HKEY_CURRENT_USER, vi_path.as_ptr(), 0, KEY_READ, &mut hvi) == 0 && !hvi.is_null() {
        let mut idx = 0u32;
        loop {
            let mut name_buf = [0u16; 128];
            let mut name_len = name_buf.len() as u32;
            let rc = RegEnumValueW(
                hvi,
                idx,
                name_buf.as_mut_ptr(),
                &mut name_len,
                std::ptr::null_mut(),
                std::ptr::null_mut(),
                std::ptr::null_mut(),
                std::ptr::null_mut(),
            );
            if rc != 0 {
                break;
            }
            idx += 1;
            let name = String::from_utf16_lossy(&name_buf[..name_len as usize]).to_ascii_lowercase();
            if name != "cachedlanguagename" && !name.is_empty() {
                has_other_tips = true;
                break;
            }
        }
        RegCloseKey(hvi);
    }

    if has_other_tips {
        return;
    }

    let mut hprof: HKEY = std::ptr::null_mut();
    let prof_path = to_wide("Control Panel\\International\\User Profile\0");
    if RegOpenKeyExW(
        HKEY_CURRENT_USER,
        prof_path.as_ptr(),
        0,
        KEY_READ | 0x0002,
        &mut hprof,
    ) == 0
        && !hprof.is_null()
    {
        let langs_name = to_wide("Languages\0");
        let mut val_type = 0u32;
        let mut buf = [0u16; 512];
        let mut bytes = (buf.len() * 2) as u32;
        if windows_sys::Win32::System::Registry::RegQueryValueExW(
            hprof,
            langs_name.as_ptr(),
            std::ptr::null_mut(),
            &mut val_type,
            buf.as_mut_ptr().cast(),
            &mut bytes,
        ) == 0
            && val_type == 7
        /* REG_MULTI_SZ */
        {
            let units = (bytes as usize) / 2;
            let mut langs: Vec<String> = Vec::new();
            let mut start = 0usize;
            for i in 0..units {
                if buf[i] == 0 {
                    if i > start {
                        langs.push(String::from_utf16_lossy(&buf[start..i]));
                    }
                    start = i + 1;
                }
            }
            let filtered: Vec<String> = langs
                .into_iter()
                .filter(|l| !l.eq_ignore_ascii_case("vi") && !l.eq_ignore_ascii_case("vi-vn"))
                .collect();
            if !filtered.is_empty() {
                let mut multi: Vec<u16> = Vec::new();
                for l in &filtered {
                    multi.extend(l.encode_utf16());
                    multi.push(0);
                }
                multi.push(0);
                let _ = RegSetValueExW(
                    hprof,
                    langs_name.as_ptr(),
                    0,
                    7,
                    multi.as_ptr().cast(),
                    (multi.len() * 2) as u32,
                );
                delete_hkcu_tree("Control Panel\\International\\User Profile\\vi");
            }
        }
        RegCloseKey(hprof);
    }
}

fn run_hidden_powershell(script: &str) {
    use std::os::windows::process::CommandExt;
    const CREATE_NO_WINDOW: u32 = 0x0800_0000;
    let _ = std::process::Command::new("powershell.exe")
        .args([
            "-NoProfile",
            "-NonInteractive",
            "-ExecutionPolicy",
            "Bypass",
            "-WindowStyle",
            "Hidden",
            "-Command",
            script,
        ])
        .creation_flags(CREATE_NO_WINDOW)
        .status();
}

/// Ensures Windows `WinUserLanguageList` has `vi` configured with ONLY VietFlow TSF
/// (plus any other third-party TIPs), stripping auto-added `042A:00000409` / `042A:0000042A`.
fn sync_win_user_language_list_on_register() {
    let tip = format!("042A:{CLSID_STR}{PROFILE_STR}");
    let script = format!(
        "$tip = '{tip}'; \
         $list = Get-WinUserLanguageList; \
         $vi = $list | Where-Object {{ $_.LanguageTag -match '^vi(-|$)' }} | Select-Object -First 1; \
         if ($null -eq $vi) {{ \
             $vi = New-WinUserLanguageList 'vi' | Select-Object -First 1; \
             if ($null -ne $vi) {{ $vi.InputMethodTips.Clear(); $vi.InputMethodTips.Add($tip); $list.Add($vi) }} \
         }} else {{ \
             $kept = @($vi.InputMethodTips | Where-Object {{ $_ -notmatch '^042[aA]:00000409$' -and $_ -notmatch '^042[aA]:0000042[aA]$' -and $_ -ne $tip }}); \
             $vi.InputMethodTips.Clear(); \
             $vi.InputMethodTips.Add($tip); \
             foreach ($k in $kept) {{ $vi.InputMethodTips.Add($k) }} \
         }}; \
         if ($list.Count -gt 0) {{ Set-WinUserLanguageList $list -Force }}"
    );
    run_hidden_powershell(&script);
}

/// Removes VietFlow TSF and plain `042A:00000409` / `042A:0000042A` layouts from
/// `WinUserLanguageList`, dropping `vi` altogether when no other TIPs remain and
/// at least one other language exists so `Win + Space` updates immediately.
fn sync_win_user_language_list_on_unregister() {
    let script = format!(
        "$list = Get-WinUserLanguageList; \
         $kept = New-Object 'System.Collections.Generic.List[Microsoft.InternationalSettings.Commands.WinUserLanguage]'; \
         foreach ($lang in $list) {{ \
             if ($lang.LanguageTag -match '^vi(-|$)') {{ \
                 $tips = @($lang.InputMethodTips | Where-Object {{ \
                     $_ -notmatch '^042[aA]:00000409$' -and \
                     $_ -notmatch '^042[aA]:0000042[aA]$' -and \
                     $_ -notmatch ('^042[aA]:' + [regex]::Escape('{CLSID_STR}')) -and \
                     $_ -notmatch ('^042[aA]:' + [regex]::Escape('{LEGACY_CLSID_STR}')) \
                 }}); \
                 if ($tips.Count -eq 0) {{ continue }}; \
                 $lang.InputMethodTips.Clear(); \
                 foreach ($t in $tips) {{ $lang.InputMethodTips.Add($t) }} \
             }}; \
             $kept.Add($lang) \
         }}; \
         if ($kept.Count -gt 0 -and $kept.Count -ne $list.Count) {{ Set-WinUserLanguageList $kept -Force }}"
    );
    run_hidden_powershell(&script);
}

/// Registers the VietFlow TSF in-process COM DLL via regsvr32 with elevation.
pub fn register_tsf() -> Result<(), String> {
    require_tsf_mutation_outside_test()?;
    let dll = tsf_dll_path().ok_or_else(|| "vietflow_tsf.dll không tồn tại.".to_string())?;

    // 0. Remove legacy layouts and purge legacy HKCU entries
    call_install_layout_or_tip(
        &format!("0409:{LEGACY_CLSID_STR}{LEGACY_PROFILE_STR}"),
        true,
    );
    call_install_layout_or_tip(
        &format!("042a:{LEGACY_CLSID_STR}{LEGACY_PROFILE_STR}"),
        true,
    );
    unsafe {
        delete_hkcu_tree(&format!(
            "Software\\Microsoft\\CTF\\TIP\\{LEGACY_CLSID_STR}"
        ));
        delete_hkcu_tree(&format!(
            "Software\\Microsoft\\CTF\\SortOrder\\Language\\00000409\\{LEGACY_CLSID_STR}"
        ));
        delete_hkcu_tree(&format!("Software\\Classes\\CLSID\\{LEGACY_CLSID_STR}"));
    }

    // 1. Run elevated regsvr32 to register COM server and HKLM CTF TIP entries
    let params = format!("/s \"{}\"", dll.to_string_lossy());
    run_elevated_wait("regsvr32.exe", &params)?;

    // 2. Add layout to active user keyboard layout list via input.dll (Vietnamese 042A, remove old 0409 & plain VIE HKLs)
    call_install_layout_or_tip(&format!("0409:{CLSID_STR}{PROFILE_STR}"), true);
    call_install_layout_or_tip(&format!("042A:{CLSID_STR}{PROFILE_STR}"), false);
    cleanup_redundant_vietnamese_layouts();
    sync_win_user_language_list_on_register();

    Ok(())
}

/// Remove machine-wide COM/TSF integration on FINAL MSI uninstall only.
/// Called by an installer custom action using the SYSTEM identity.
///
/// Never invoke the interactive unregister_tsf path from MSI: it updates
/// HKCU keyboard layouts and persists a changed use_tsf user preference.
/// Per-user TIP registrations in other profiles still need VM acceptance.
pub fn unregister_tsf_from_msi_final_uninstall() -> Result<(), String> {
    require_tsf_mutation_outside_test()?;
    // The MSI-owned DLL must be beside the executing MSI-owned EXE.
    // Do NOT use the interactive tsf_dll_path() fallback search over CWD,
    // parents, debug or dist; that could unregister an unrelated dev DLL.
    let exe =
        std::env::current_exe().map_err(|err| format!("Cannot locate MSI executable: {err}"))?;
    let dll = exe
        .parent()
        .ok_or_else(|| "MSI executable has no parent directory".to_string())?
        .join("vietflow_tsf.dll");
    if !dll.is_file() {
        return Err("MSI-owned TSF DLL missing beside executable".to_string());
    }
    let params = format!("/u /s \"{}\"", dll.to_string_lossy());
    run_elevated_wait("regsvr32.exe", &params)
}

/// Unregisters the VietFlow TSF in-process COM DLL via regsvr32 with elevation.
pub fn unregister_tsf() -> Result<(), String> {
    require_tsf_mutation_outside_test()?;
    // 1. Remove layout from active user keyboard layout list so Windows immediately deactivates it
    call_install_layout_or_tip(&format!("0409:{CLSID_STR}{PROFILE_STR}"), true);
    call_install_layout_or_tip(&format!("042a:{CLSID_STR}{PROFILE_STR}"), true);
    call_install_layout_or_tip(
        &format!("0409:{LEGACY_CLSID_STR}{LEGACY_PROFILE_STR}"),
        true,
    );
    call_install_layout_or_tip(
        &format!("042a:{LEGACY_CLSID_STR}{LEGACY_PROFILE_STR}"),
        true,
    );

    // 2. Wipe HKCU entries directly in current user hive so is_tsf_registered() does not report false positive
    unsafe {
        delete_hkcu_tree(&format!("Software\\Microsoft\\CTF\\TIP\\{CLSID_STR}"));
        delete_hkcu_tree(&format!(
            "Software\\Microsoft\\CTF\\TIP\\{LEGACY_CLSID_STR}"
        ));
        delete_hkcu_tree(&format!(
            "Software\\Microsoft\\CTF\\SortOrder\\Language\\00000409\\{CLSID_STR}"
        ));
        delete_hkcu_tree(&format!(
            "Software\\Microsoft\\CTF\\SortOrder\\Language\\0000042a\\{CLSID_STR}"
        ));
        delete_hkcu_tree("Software\\Microsoft\\CTF\\SortOrder\\AssemblyItem\\0x0000042a");
        delete_hkcu_tree("Software\\Microsoft\\CTF\\SortOrder\\AssemblyItem\\0x0000042A");
        delete_hkcu_tree("Software\\Microsoft\\CTF\\Assemblies\\0x0000042a");
        delete_hkcu_tree("Software\\Microsoft\\CTF\\Assemblies\\0x0000042A");
        delete_hkcu_tree(&format!(
            "Software\\Microsoft\\CTF\\SortOrder\\Language\\00000409\\{LEGACY_CLSID_STR}"
        ));
        delete_hkcu_tree(&format!("Software\\Classes\\CLSID\\{CLSID_STR}"));
        delete_hkcu_tree(&format!("Software\\Classes\\CLSID\\{LEGACY_CLSID_STR}"));
    }

    // 3. Run elevated regsvr32 /u to wipe COM and HKLM CTF TIP registrations
    if let Some(dll) = tsf_dll_path() {
        let params = format!("/u /s \"{}\"", dll.to_string_lossy());
        let _ = run_elevated_wait("regsvr32.exe", &params);
    }

    // 4. Clean up any auto-spawned VIE - US / VIE - Vietnamese layouts and empty `vi` User Profile
    // after regsvr32 /u so UnregisterServer's InstallLayoutOrTip calls cannot re-populate them.
    cleanup_redundant_vietnamese_layouts();
    sync_win_user_language_list_on_unregister();
    cleanup_redundant_vietnamese_layouts();
    unsafe {
        remove_vietnamese_profile_if_empty();
    }

    Ok(())
}

/// Self-heals orphaned `042a` Preload/CTF AssemblyItem entries on startup when VietFlow TSF
/// is NOT registered and Windows `User Profile\Languages` does not include `vi`.
pub fn cleanup_orphaned_vietnamese_remnants_if_unregistered() {
    if is_tsf_registered() {
        return;
    }
    unsafe {
        let mut hprof: HKEY = std::ptr::null_mut();
        let prof_path = to_wide("Control Panel\\International\\User Profile\0");
        let mut has_vi = false;
        if RegOpenKeyExW(HKEY_CURRENT_USER, prof_path.as_ptr(), 0, KEY_READ, &mut hprof) == 0
            && !hprof.is_null()
        {
            let langs_name = to_wide("Languages\0");
            let mut val_type = 0u32;
            let mut buf = [0u16; 512];
            let mut bytes = (buf.len() * 2) as u32;
            if windows_sys::Win32::System::Registry::RegQueryValueExW(
                hprof,
                langs_name.as_ptr(),
                std::ptr::null_mut(),
                &mut val_type,
                buf.as_mut_ptr().cast(),
                &mut bytes,
            ) == 0
                && val_type == 7
            {
                let units = (bytes as usize) / 2;
                let mut start = 0usize;
                for i in 0..units {
                    if buf[i] == 0 {
                        if i > start {
                            let lang = String::from_utf16_lossy(&buf[start..i]);
                            if lang.eq_ignore_ascii_case("vi") || lang.eq_ignore_ascii_case("vi-vn") {
                                has_vi = true;
                                break;
                            }
                        }
                        start = i + 1;
                    }
                }
            }
            RegCloseKey(hprof);
        }
        if !has_vi {
            delete_hkcu_tree("Software\\Microsoft\\CTF\\SortOrder\\AssemblyItem\\0x0000042a");
            delete_hkcu_tree("Software\\Microsoft\\CTF\\SortOrder\\AssemblyItem\\0x0000042A");
            delete_hkcu_tree("Software\\Microsoft\\CTF\\Assemblies\\0x0000042a");
            delete_hkcu_tree("Software\\Microsoft\\CTF\\Assemblies\\0x0000042A");
            cleanup_redundant_vietnamese_layouts();
        }
    }
}

/// Reinstalls (unregisters and re-registers) the VietFlow TSF COM TIP DLL.
pub fn reinstall_tsf() -> Result<(), String> {
    require_tsf_mutation_outside_test()?;
    let _ = unregister_tsf();
    std::thread::sleep(std::time::Duration::from_millis(300));
    register_tsf()?;
    let config = AppConfig::load();
    sync_tsf_config(&config, config.enabled);
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn ipc_config_normalization_clamps_invalid_fields_without_losing_valid_enums() {
        let valid = TsfSharedConfig {
            method: 5,  // Telex + VNI hybrid
            charset: 4, // VIQR output charset
            ..Default::default()
        };
        assert_eq!(normalized_tsf_ipc_config(&valid).method, 5);
        assert_eq!(normalized_tsf_ipc_config(&valid).charset, 4);
        assert_eq!(
            normalized_tsf_ipc_config(&TsfSharedConfig { method: 6, ..valid }).method,
            0
        );

        let mut invalid = valid;
        invalid.enabled = u32::MAX;
        invalid.method = u32::MAX;
        invalid.charset = 5;
        invalid.modern_style = 2;
        invalid.spell_check = 3;
        invalid.free_marking = 7;
        invalid.auto_restore = 9;
        invalid.auto_switch_by_typing = 100;
        invalid.enable_macro = 42;
        invalid.version = 99;
        invalid.reserved = 0xdead_beef;
        let sanitized = normalized_tsf_ipc_config(&invalid);
        assert_eq!(sanitized.enabled, 0);
        assert_eq!(sanitized.method, 0);
        assert_eq!(sanitized.charset, 0);
        assert_eq!(sanitized.modern_style, 0);
        assert_eq!(sanitized.spell_check, 0);
        assert_eq!(sanitized.free_marking, 0);
        assert_eq!(sanitized.auto_restore, 0);
        assert_eq!(sanitized.auto_switch_by_typing, 0);
        assert_eq!(sanitized.enable_macro, 0);
        assert_eq!(sanitized.version, 2);
        assert_eq!(sanitized.reserved, 0);
        // The raw config value remains available to the caller for reporting;
        // normalizing a snapshot must not change the user's settings in place.
        assert_eq!(invalid.method, u32::MAX);
    }

    #[test]
    fn seqlock_claim_rejects_busy_writer_and_handles_wraparound() {
        let seq = AtomicU32::new(0);
        assert_eq!(try_claim_config_write(&seq), Some(0));
        assert_eq!(seq.load(Ordering::Acquire), 1);
        assert_eq!(try_claim_config_write(&seq), None);
        seq.store(2, Ordering::Release);
        assert_eq!(try_claim_config_write(&seq), Some(2));
        assert_eq!(seq.load(Ordering::Acquire), 3);

        let wrap = AtomicU32::new(u32::MAX - 1);
        assert_eq!(try_claim_config_write(&wrap), Some(u32::MAX - 1));
        assert_eq!(wrap.load(Ordering::Acquire), u32::MAX);
        wrap.store(0, Ordering::SeqCst);
        assert_eq!(try_claim_config_write(&wrap), Some(0));
    }

    #[test]
    fn seqlock_concurrent_writers_never_overlap() {
        use std::sync::atomic::AtomicUsize;
        let sequence = AtomicU32::new(0);
        let active_writers = AtomicUsize::new(0);
        let completed = AtomicUsize::new(0);
        const WRITERS: usize = 8;
        const UPDATES: usize = 300;
        std::thread::scope(|scope| {
            for _ in 0..WRITERS {
                let sequence = &sequence;
                let active_writers = &active_writers;
                let completed = &completed;
                scope.spawn(move || {
                    for _ in 0..UPDATES {
                        loop {
                            let Some(old) = try_claim_config_write(sequence) else {
                                std::thread::yield_now();
                                continue;
                            };
                            assert_eq!(active_writers.fetch_add(1, Ordering::SeqCst), 0);
                            std::thread::yield_now();
                            assert_eq!(active_writers.fetch_sub(1, Ordering::SeqCst), 1);
                            sequence.store(old.wrapping_add(2), Ordering::SeqCst);
                            completed.fetch_add(1, Ordering::SeqCst);
                            break;
                        }
                    }
                });
            }
        });
        assert_eq!(active_writers.load(Ordering::SeqCst), 0);
        assert_eq!(completed.load(Ordering::SeqCst), WRITERS * UPDATES);
        assert_eq!(
            sequence.load(Ordering::SeqCst),
            (WRITERS * UPDATES * 2) as u32
        );
    }

    #[test]
    fn seqlock_claim_works_across_independent_views_of_windows_shared_mapping() {
        // Isolated ephemeral mapping. Do not touch production TSF or COM.
        let suffix = format!(
            "{}_{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        );
        let name = format!("Local\\VietFlow_Seqlock_QA_{suffix}");
        let size = std::mem::size_of::<TsfSharedConfig>();
        let (mapping, first) = unsafe { create_secure_mapping(&name, size as u32, false) }
            .expect("isolated config mapping");
        let second = unsafe { MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, size) };
        assert!(!second.Value.is_null(), "second view of same named mapping");

        unsafe {
            std::ptr::write(first.cast::<TsfSharedConfig>(), TsfSharedConfig::default());
            let first_cfg = first.cast::<TsfSharedConfig>();
            let second_cfg = second.Value.cast::<TsfSharedConfig>();
            let first_seq = &*std::ptr::addr_of!((*first_cfg).sequence).cast::<AtomicU32>();
            let second_seq = &*std::ptr::addr_of!((*second_cfg).sequence).cast::<AtomicU32>();

            assert_eq!(try_claim_config_write(first_seq), Some(0));
            assert_eq!(second_seq.load(Ordering::SeqCst), 1);
            assert_eq!(try_claim_config_write(second_seq), None);
            std::ptr::write_volatile(std::ptr::addr_of_mut!((*first_cfg).method), 5);
            std::sync::atomic::fence(Ordering::SeqCst);
            first_seq.store(2, Ordering::SeqCst);
            assert_eq!(
                std::ptr::read_volatile(std::ptr::addr_of!((*second_cfg).method)),
                5
            );

            assert_eq!(try_claim_config_write(second_seq), Some(2));
            second_seq.store(4, Ordering::SeqCst);
            assert_eq!(first_seq.load(Ordering::SeqCst), 4);

            UnmapViewOfFile(second);
            UnmapViewOfFile(MEMORY_MAPPED_VIEW_ADDRESS { Value: first });
            CloseHandle(mapping);
        }
    }

    #[test]
    fn seqlock_write_claim_is_exclusive_across_windows_processes() {
        const NAME_ENV: &str = "VIETFLOW_TSFCAS_QA_MAP";
        const MODE_ENV: &str = "VIETFLOW_TSFCAS_QA_MODE";
        const TEST_NAME: &str =
            "tsf::tests::seqlock_write_claim_is_exclusive_across_windows_processes";

        // The spawned child runs this same one test in a separate process.
        // Only a private named mapping is opened; no TSF registration, real
        // keyboard state, production mapping or other project is affected.
        if let Some(mode) = std::env::var_os(MODE_ENV) {
            let name = std::env::var(NAME_ENV).expect("parent mapping name");
            let wide_name = to_wide(&name);
            unsafe {
                let handle = windows_sys::Win32::System::Memory::OpenFileMappingW(
                    FILE_MAP_ALL_ACCESS,
                    0,
                    wide_name.as_ptr(),
                );
                assert!(!handle.is_null(), "child can open isolated mapping");
                let view = MapViewOfFile(
                    handle,
                    FILE_MAP_ALL_ACCESS,
                    0,
                    0,
                    std::mem::size_of::<TsfSharedConfig>(),
                );
                assert!(!view.Value.is_null(), "child can map same config");
                let config = view.Value.cast::<TsfSharedConfig>();
                let sequence = &*std::ptr::addr_of!((*config).sequence).cast::<AtomicU32>();
                let claim = try_claim_config_write(sequence);
                if mode == "busy" {
                    assert_eq!(claim, None, "second process must not enter held epoch");
                    assert_eq!(sequence.load(Ordering::SeqCst), 1);
                } else {
                    assert_eq!(mode, "free");
                    assert_eq!(claim, Some(2), "second process can claim released epoch");
                    sequence.store(4, Ordering::SeqCst);
                }
                UnmapViewOfFile(view);
                CloseHandle(handle);
            }
            return;
        }

        let suffix = format!(
            "{}_{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        );
        let name = format!("Local\\VietFlow_CAS_Child_QA_{suffix}");
        let (mapping, view) = unsafe {
            create_secure_mapping(&name, std::mem::size_of::<TsfSharedConfig>() as u32, false)
        }
        .expect("private test mapping");
        let seq = unsafe {
            std::ptr::write(view.cast::<TsfSharedConfig>(), TsfSharedConfig::default());
            &*std::ptr::addr_of!((*view.cast::<TsfSharedConfig>()).sequence).cast::<AtomicU32>()
        };
        assert_eq!(try_claim_config_write(seq), Some(0));

        let exe = std::env::current_exe().expect("current Rust test binary");
        for mode in ["busy", "free"] {
            let output = std::process::Command::new(&exe)
                .args(["--exact", TEST_NAME, "--nocapture"])
                .env(NAME_ENV, &name)
                .env(MODE_ENV, mode)
                .output()
                .expect("spawn isolated second process");
            assert!(
                output.status.success(),
                "second process {mode} failed: stdout={} stderr={}",
                String::from_utf8_lossy(&output.stdout),
                String::from_utf8_lossy(&output.stderr),
            );
            if mode == "busy" {
                assert_eq!(seq.load(Ordering::SeqCst), 1);
                seq.store(2, Ordering::SeqCst);
            } else {
                assert_eq!(seq.load(Ordering::SeqCst), 4);
            }
        }
        unsafe {
            UnmapViewOfFile(MEMORY_MAPPED_VIEW_ADDRESS { Value: view });
            CloseHandle(mapping);
        }
    }

    #[test]
    fn seqlock_parallel_windows_processes_publish_only_coherent_snapshots() {
        use std::sync::atomic::fence;
        use std::time::{Duration, Instant};

        const NAME_ENV: &str = "VIETFLOW_TSF_STRESS_QA_MAP";
        const PROFILE_ENV: &str = "VIETFLOW_TSF_STRESS_QA_PROFILE";
        const TEST_NAME: &str =
            "tsf::tests::seqlock_parallel_windows_processes_publish_only_coherent_snapshots";
        const WRITERS: usize = 3;
        const UPDATES: usize = 600;

        if let Some(profile) = std::env::var_os(PROFILE_ENV) {
            let profile: u32 = profile.to_string_lossy().parse().expect("writer profile");
            assert!((1..=WRITERS as u32).contains(&profile));
            let map_name = std::env::var(NAME_ENV).expect("ephemeral parent mapping");
            let wide_name = to_wide(&map_name);
            unsafe {
                let handle = windows_sys::Win32::System::Memory::OpenFileMappingW(
                    FILE_MAP_ALL_ACCESS,
                    0,
                    wide_name.as_ptr(),
                );
                assert!(!handle.is_null(), "child opened private map");
                let view = MapViewOfFile(
                    handle,
                    FILE_MAP_ALL_ACCESS,
                    0,
                    0,
                    std::mem::size_of::<TsfSharedConfig>(),
                );
                assert!(!view.Value.is_null(), "child mapped private config");
                let cfg = view.Value.cast::<TsfSharedConfig>();
                let seq = &*std::ptr::addr_of!((*cfg).sequence).cast::<AtomicU32>();
                let deadline = Instant::now() + Duration::from_secs(20);
                for i in 0..UPDATES {
                    let old = loop {
                        if let Some(old) = try_claim_config_write(seq) {
                            break old;
                        }
                        assert!(Instant::now() < deadline, "stalled writer epoch");
                        std::thread::yield_now();
                    };
                    fence(Ordering::SeqCst);
                    std::ptr::write_volatile(std::ptr::addr_of_mut!((*cfg).method), profile);
                    if i % 7 == 0 {
                        std::thread::yield_now(); // Force interleaved partial publication.
                    }
                    std::ptr::write_volatile(std::ptr::addr_of_mut!((*cfg).charset), profile);
                    std::ptr::write_volatile(std::ptr::addr_of_mut!((*cfg).enabled), profile & 1);
                    fence(Ordering::SeqCst);
                    seq.store(old.wrapping_add(2), Ordering::SeqCst);
                }
                UnmapViewOfFile(view);
                CloseHandle(handle);
            }
            return;
        }

        let suffix = format!(
            "{}_{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        );
        let map_name = format!("Local\\VietFlow_TSF_Concurrent_QA_{suffix}");
        let (mapping, view) = unsafe {
            create_secure_mapping(
                &map_name,
                std::mem::size_of::<TsfSharedConfig>() as u32,
                false,
            )
        }
        .expect("isolated mapping for multiprocess writer stress");
        let cfg = view.cast::<TsfSharedConfig>();
        let seq = unsafe {
            std::ptr::write(cfg, TsfSharedConfig::default());
            &*std::ptr::addr_of!((*cfg).sequence).cast::<AtomicU32>()
        };
        let exe = std::env::current_exe().expect("current test executable");
        let mut children = Vec::new();
        for profile in 1..=WRITERS {
            children.push(
                std::process::Command::new(&exe)
                    .args(["--exact", TEST_NAME, "--nocapture"])
                    .env(NAME_ENV, &map_name)
                    .env(PROFILE_ENV, profile.to_string())
                    .stdout(std::process::Stdio::null())
                    .stderr(std::process::Stdio::null())
                    .spawn()
                    .expect("spawn independent writer process"),
            );
        }

        let deadline = Instant::now() + Duration::from_secs(30);
        let mut stable_reads = 0usize;
        let mut exited = [false; WRITERS];
        while exited.iter().any(|&done| !done) {
            let before = seq.load(Ordering::SeqCst);
            if before != 0 && before & 1 == 0 {
                fence(Ordering::SeqCst);
                let method = unsafe { std::ptr::read_volatile(std::ptr::addr_of!((*cfg).method)) };
                let charset =
                    unsafe { std::ptr::read_volatile(std::ptr::addr_of!((*cfg).charset)) };
                let enabled =
                    unsafe { std::ptr::read_volatile(std::ptr::addr_of!((*cfg).enabled)) };
                fence(Ordering::SeqCst);
                let after = seq.load(Ordering::SeqCst);
                if before == after && after & 1 == 0 {
                    assert!((1..=WRITERS as u32).contains(&method));
                    assert_eq!(method, charset, "torn multi-field TSF IPC snapshot");
                    assert_eq!(enabled, method & 1, "torn TSF enabled/profile field");
                    stable_reads += 1;
                }
            }
            for (idx, child) in children.iter_mut().enumerate() {
                if !exited[idx] {
                    if let Some(status) = child.try_wait().expect("poll child process") {
                        assert!(
                            status.success(),
                            "independent writer process {idx} failed: {status}"
                        );
                        exited[idx] = true;
                    }
                }
            }
            if Instant::now() >= deadline {
                for (idx, child) in children.iter_mut().enumerate() {
                    if !exited[idx] {
                        let _ = child.kill();
                        let _ = child.wait();
                    }
                }
                panic!("multiprocess seqlock writers exceeded 30 seconds");
            }
            std::thread::yield_now();
        }

        assert!(stable_reads > 0, "parent observed no stable IPC snapshots");
        assert_eq!(seq.load(Ordering::SeqCst), (WRITERS * UPDATES * 2) as u32);
        unsafe {
            UnmapViewOfFile(MEMORY_MAPPED_VIEW_ADDRESS { Value: view });
            CloseHandle(mapping);
        }
    }

    #[test]
    fn test_tsf_shared_config_layout() {
        assert_eq!(std::mem::size_of::<TsfSharedConfig>(), 48);
        assert_eq!(std::mem::size_of::<TsfFocusState>(), 16);
        let cfg = TsfSharedConfig::default();
        assert_eq!(cfg.enabled, 1);
        assert_eq!(cfg.method, 0);
        assert_eq!(cfg.auto_switch_by_typing, 1);
        assert_eq!(cfg.enable_macro, 1);
        assert_eq!(cfg.version, 2);
        assert_eq!(cfg.sequence, 0);
        assert_eq!(TsfFocusState::default().last_active_pid, 0);
    }

    #[test]
    fn secure_config_and_focus_mappings_are_independent() {
        let suffix = format!(
            "{}_{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        );
        let config_name = format!("Local\\VietFlow_Config_QA_{suffix}");
        let focus_name = format!("Local\\VietFlow_Focus_QA_{suffix}");
        let (mapping, cfg_ptr) = unsafe {
            create_secure_mapping(
                &config_name,
                std::mem::size_of::<TsfSharedConfig>() as u32,
                false,
            )
        }
        .expect("current-user config DACL and mapping");
        let (focus_mapping, focus_ptr) = unsafe {
            create_secure_mapping(
                &focus_name,
                std::mem::size_of::<TsfFocusState>() as u32,
                true,
            )
        }
        .expect("appcontainer-writable focus DACL and mapping");
        let mut writer = SharedConfigWriter {
            mapping,
            view: cfg_ptr.cast(),
            focus_mapping,
            focus_view: focus_ptr.cast(),
        };
        unsafe {
            std::ptr::write(writer.view, TsfSharedConfig::default());
            std::ptr::write(writer.focus_view, TsfFocusState::default());
            (*writer.focus_view).last_active_pid = 8527;
        }
        let next = TsfSharedConfig {
            enabled: 0,
            method: 2,
            ..Default::default()
        };
        writer.update(&next);
        unsafe {
            assert_eq!((*writer.view).enabled, 0);
            assert_eq!((*writer.view).method, 2);
            assert_eq!((*writer.view).version, 2);
            assert_eq!((*writer.view).sequence & 1, 0);
            assert_eq!((*writer.focus_view).last_active_pid, 8527);
        }
    }

    #[test]
    fn low_integrity_token_cannot_write_tsf_config_but_can_write_focus() {
        use windows_sys::Win32::Security::Authorization::ConvertStringSidToSidW;
        use windows_sys::Win32::Security::{
            DuplicateTokenEx, GetLengthSid, ImpersonateLoggedOnUser, RevertToSelf,
            SecurityImpersonation, SetTokenInformation, TokenImpersonation, TokenIntegrityLevel,
            SID_AND_ATTRIBUTES, TOKEN_ADJUST_DEFAULT, TOKEN_DUPLICATE, TOKEN_IMPERSONATE,
            TOKEN_MANDATORY_LABEL, TOKEN_QUERY,
        };
        use windows_sys::Win32::System::Memory::{OpenFileMappingW, FILE_MAP_READ, FILE_MAP_WRITE};

        let suffix = format!(
            "{}_{}",
            std::process::id(),
            std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .unwrap()
                .as_nanos()
        );
        let config_name = format!("Local\\VietFlow_LowIL_Config_QA_{suffix}");
        let focus_name = format!("Local\\VietFlow_LowIL_Focus_QA_{suffix}");
        let (config_map, config_view) = unsafe {
            create_secure_mapping(
                &config_name,
                std::mem::size_of::<TsfSharedConfig>() as u32,
                false,
            )
        }
        .expect("create isolated owner-writable config mapping");
        let (focus_map, focus_view) = unsafe {
            create_secure_mapping(
                &focus_name,
                std::mem::size_of::<TsfFocusState>() as u32,
                true,
            )
        }
        .expect("create isolated low-integrity-writable focus mapping");

        struct MappingCleanup(HANDLE, *mut c_void, HANDLE, *mut c_void);
        impl Drop for MappingCleanup {
            fn drop(&mut self) {
                unsafe {
                    UnmapViewOfFile(MEMORY_MAPPED_VIEW_ADDRESS { Value: self.1 });
                    CloseHandle(self.0);
                    UnmapViewOfFile(MEMORY_MAPPED_VIEW_ADDRESS { Value: self.3 });
                    CloseHandle(self.2);
                }
            }
        }
        let _mapping_cleanup = MappingCleanup(config_map, config_view, focus_map, focus_view);

        unsafe {
            let mut primary: HANDLE = std::ptr::null_mut();
            assert_ne!(
                OpenProcessToken(
                    GetCurrentProcess(),
                    TOKEN_DUPLICATE | TOKEN_QUERY,
                    &mut primary
                ),
                0,
                "open current test process token"
            );
            let mut impersonation: HANDLE = std::ptr::null_mut();
            let duplicated = DuplicateTokenEx(
                primary,
                TOKEN_ADJUST_DEFAULT | TOKEN_IMPERSONATE | TOKEN_QUERY,
                std::ptr::null(),
                SecurityImpersonation,
                TokenImpersonation,
                &mut impersonation,
            );
            CloseHandle(primary);
            assert_ne!(
                duplicated, 0,
                "duplicate isolated low-IL impersonation token"
            );
            assert!(!impersonation.is_null());

            let mut low_sid = std::ptr::null_mut();
            let sid_text = to_wide("S-1-16-4096"); // Mandatory Low integrity SID
            let sid_created = ConvertStringSidToSidW(sid_text.as_ptr(), &mut low_sid);
            assert_ne!(sid_created, 0, "create low integrity SID");
            let mandatory = TOKEN_MANDATORY_LABEL {
                Label: SID_AND_ATTRIBUTES {
                    Sid: low_sid,
                    Attributes: 0x20, // SE_GROUP_INTEGRITY
                },
            };
            let applied = SetTokenInformation(
                impersonation,
                TokenIntegrityLevel,
                (&raw const mandatory).cast(),
                (std::mem::size_of::<TOKEN_MANDATORY_LABEL>() as u32) + GetLengthSid(low_sid),
            );
            LocalFree(low_sid.cast());
            assert_ne!(applied, 0, "restrict impersonation token to Low integrity");

            struct RevertToken(HANDLE);
            impl Drop for RevertToken {
                fn drop(&mut self) {
                    unsafe {
                        RevertToSelf();
                        CloseHandle(self.0);
                    }
                }
            }
            let _token_cleanup = RevertToken(impersonation);
            assert_ne!(
                ImpersonateLoggedOnUser(impersonation),
                0,
                "impersonate low-integrity token"
            );

            let config_name_w = to_wide(&config_name);
            let focus_name_w = to_wide(&focus_name);
            let config_read = OpenFileMappingW(FILE_MAP_READ, 0, config_name_w.as_ptr());
            let config_write = OpenFileMappingW(FILE_MAP_WRITE, 0, config_name_w.as_ptr());
            let focus_write = OpenFileMappingW(FILE_MAP_WRITE, 0, focus_name_w.as_ptr());

            if !config_read.is_null() {
                CloseHandle(config_read);
            }
            if !config_write.is_null() {
                CloseHandle(config_write);
            }
            if !focus_write.is_null() {
                CloseHandle(focus_write);
            }
            assert!(
                !config_read.is_null(),
                "Low integrity should read the versioned config map"
            );
            assert!(
                config_write.is_null(),
                "Low integrity MUST NOT acquire config write access"
            );
            assert!(
                !focus_write.is_null(),
                "Low integrity should write only the advisory focus map"
            );
        }
    }

    #[test]
    fn test_tsf_dll_path_search() {
        let _ = tsf_dll_path();
    }

    #[test]
    fn test_tsf_registration_mutations_are_blocked_in_unit_tests() {
        // Must fail before touching HKCU, keyboard layouts, COM or elevation.
        for action in [
            register_tsf,
            unregister_tsf,
            unregister_tsf_from_msi_final_uninstall,
            reinstall_tsf,
        ] {
            assert!(action().is_err());
        }
    }

    #[test]
    fn test_tsf_registration_probe_is_read_only() {
        // cargo test can run on a machine with VietFlow installed. Never
        // unregister an existing TIP or alter HKCU/COM from a unit test.
        // Full lifecycle validation belongs to an explicitly approved VM E2E.
        let before = is_tsf_registered();
        let after = is_tsf_registered();
        assert_eq!(before, after, "TSF registration probe must be stable");
    }
}
