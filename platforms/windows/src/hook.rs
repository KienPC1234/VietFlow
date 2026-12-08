// VietFlow Windows - Low-Level Keyboard Hook (WH_KEYBOARD_LL) & App Exclusion
// Licensed under GNU General Public License v3.0 (GPLv3)

use std::collections::HashMap;
use std::sync::atomic::{AtomicBool, AtomicU8, Ordering};
use std::ptr::null_mut;
use std::sync::{mpsc, Mutex, OnceLock};
use vietflow_core::models::{CharsetId, EngineOptions, InputMethod};
use vietflow_core::{KeyText, VietFlowEngine};
use windows_sys::Win32::Foundation::{HMODULE, HWND, LPARAM, LRESULT, WPARAM};
use windows_sys::Win32::UI::Input::KeyboardAndMouse::{
    GetAsyncKeyState, GetKeyState, GetKeyboardLayout, MapVirtualKeyExW, ToUnicodeEx, VK_BACK,
    VK_CAPITAL, VK_CONTROL, VK_DOWN, VK_ESCAPE, VK_F1, VK_LCONTROL, VK_LEFT, VK_LMENU, VK_LSHIFT, VK_LWIN, VK_MENU,
    VK_OEM_1, VK_OEM_2, VK_OEM_3, VK_OEM_4, VK_OEM_5, VK_OEM_6, VK_OEM_7, VK_OEM_COMMA, VK_OEM_MINUS,
    VK_OEM_PERIOD, VK_OEM_PLUS, VK_RCONTROL, VK_RETURN, VK_RIGHT, VK_RMENU, VK_RSHIFT, VK_RWIN, VK_SHIFT,
    VK_SPACE, VK_TAB, VK_UP,
};
use windows_sys::Win32::UI::WindowsAndMessaging::{
    CallNextHookEx, GetClassNameW, GetForegroundWindow, GetWindowThreadProcessId,
    IsWindowUnicode, PostMessageW, SetWindowsHookExW, UnhookWindowsHookEx, HHOOK,
    KBDLLHOOKSTRUCT, LLKHF_INJECTED, WH_KEYBOARD_LL, WM_KEYDOWN, WM_KEYUP,
    WM_SYSKEYDOWN, WM_SYSKEYUP,
};

#[allow(clippy::upper_case_acronyms)]
pub type HWINEVENTHOOK = *mut std::ffi::c_void;
pub const EVENT_SYSTEM_FOREGROUND: u32 = 0x0003;
pub const EVENT_OBJECT_FOCUS: u32 = 0x8005;
pub const WINEVENT_OUTOFCONTEXT: u32 = 0x0000;

#[allow(clippy::upper_case_acronyms)]
pub type WINEVENTPROC = Option<
    unsafe extern "system" fn(
        h_win_event_hook: HWINEVENTHOOK,
        event: u32,
        hwnd: HWND,
        id_object: i32,
        id_child: i32,
        id_event_thread: u32,
        dwms_event_time: u32,
    ),
>;

#[link(name = "user32")]
extern "system" {
    fn MessageBeep(uType: u32) -> i32;
    fn SetWinEventHook(
        eventMin: u32,
        eventMax: u32,
        hmodWinEventProc: HMODULE,
        pfnWinEventProc: WINEVENTPROC,
        idProcess: u32,
        idThread: u32,
        dwFlags: u32,
    ) -> HWINEVENTHOOK;
    fn UnhookWinEvent(hWinEventHook: HWINEVENTHOOK) -> i32;
}

#[link(name = "winmm")]
extern "system" {
    fn PlaySoundW(pszSound: *const u16, hmod: HMODULE, fdwSound: u32) -> i32;
}

#[link(name = "kernel32")]
extern "system" {
    fn GetTickCount64() -> u64;
}

#[allow(dead_code)]
pub fn get_tick_count_64() -> u64 {
    unsafe { GetTickCount64() }
}

/// A short, clean uncompressed 16-bit 48kHz PCM notification chime.
/// Plays instantaneously with zero audio distortion, aliasing, or clicks
/// across all Windows versions and Bluetooth LE / A2DP audio endpoints.
const NOTIFICATION_SOUND: &[u8] = include_bytes!("../../../assets/notification.wav");
static SOUND_DATA: OnceLock<Vec<u8>> = OnceLock::new();

/// One worker per process. It serializes sounds so rapid V/E toggles cannot
/// overlap or cancel each other, and coalesces a burst into one sound.
static SOUND_TX: OnceLock<mpsc::SyncSender<()>> = OnceLock::new();

fn start_sound_worker() -> mpsc::SyncSender<()> {
    let (tx, rx) = mpsc::sync_channel::<()>(1);
    let _ = std::thread::Builder::new()
        .name("vf-notification-sound".to_string())
        .spawn(move || {
            while rx.recv().is_ok() {
                while rx.try_recv().is_ok() {}
                play_notification_sound_blocking();
                // Drop requests that arrived while the sound was playing so a
                // rapid V/E burst cannot produce a queue of overlapping tones.
                while rx.try_recv().is_ok() {}
            }
        });
    tx
}

/// Start the worker before installing WH_KEYBOARD_LL. A hotkey must never
/// create a thread from within the time-critical keyboard hook.
fn prewarm_notification_sound() {
    let _ = SOUND_TX.get_or_init(start_sound_worker);
}

fn queue_notification(sender: &mpsc::SyncSender<()>) {
    // Bounded non-blocking request. Drop rapid duplicate sounds rather than
    // allocating an unbounded queue or waiting for a slow audio endpoint.
    let _ = sender.try_send(());
}

/// Request a notification without blocking or allocating in the hook.
pub fn play_notification_sound() {
    if let Some(sender) = SOUND_TX.get() {
        queue_notification(sender);
    }
}

fn play_notification_sound_blocking() {
    const SND_SYNC: u32 = 0x0000;
    const SND_NODEFAULT: u32 = 0x0002;
    const SND_MEMORY: u32 = 0x0004;
    const MB_ICONASTERISK: u32 = 0x0000_0040;

    // Primary path: the embedded 16-bit 48kHz PCM chime.
    // Uncompressed PCM requires no external ACM codecs and maps 1:1
    // to Windows WASAPI and Bluetooth LE audio sample rates.
    let sound = SOUND_DATA.get_or_init(|| NOTIFICATION_SOUND.to_vec());
    let res = unsafe {
        PlaySoundW(
            sound.as_ptr() as *const u16,
            null_mut(),
            SND_MEMORY | SND_SYNC | SND_NODEFAULT,
        )
    };
    if res != 0 {
        return;
    }

    // Gentle fallback: standard system asterisk beep if audio device is unavailable.
    // Never invoke raw hardware buzzer.
    unsafe {
        MessageBeep(MB_ICONASTERISK);
    }
}

/// C ABI used by the ImGui UI so the settings preview uses the same sound path
/// as the actual V/E toggle.
#[no_mangle]
pub extern "C" fn vf_play_notification_sound() {
    prewarm_notification_sound(); // GUI preview may run without a keyboard hook.
    play_notification_sound();
}

#[no_mangle]
pub extern "C" fn vf_is_tsf_present() -> bool {
    crate::tsf::is_tsf_dll_present()
}

#[no_mangle]
pub extern "C" fn vf_is_tsf_registered() -> bool {
    crate::tsf::is_tsf_registered()
}

#[no_mangle]
pub extern "C" fn vf_register_tsf() -> bool {
    crate::tsf::register_tsf().is_ok()
}

#[no_mangle]
pub extern "C" fn vf_unregister_tsf() -> bool {
    crate::tsf::unregister_tsf().is_ok()
}

#[no_mangle]
pub extern "C" fn vf_reinstall_tsf() -> bool {
    crate::tsf::reinstall_tsf().is_ok()
}

use crate::config::{normalize_injection_mode, AppConfig, AppProfile};
use crate::inject::{send_atomic_batch_with_mode, VIETFLOW_MAGIC};
use crate::process::{get_process_name_for_window, is_app_excluded, is_auto_excluded_app, profile_for_app};
use crate::startup::set_start_with_windows;
use crate::tray::{WM_SETTINGS, WM_TRAYICON};

#[derive(Debug, Clone, Copy)]
pub struct GameDetectionTracker {
    pub recent_keys: [u16; 8],
    pub recent_timestamps: [u64; 8],
    pub index: usize,
    pub count: usize,
    pub key_down_time: [u64; 256],
}

impl GameDetectionTracker {
    pub const fn new() -> Self {
        Self {
            recent_keys: [0; 8],
            recent_timestamps: [0; 8],
            index: 0,
            count: 0,
            key_down_time: [0; 256],
        }
    }

    pub fn record_key(
        &mut self,
        vk: u16,
        now_ms: u64,
        held_vks: &[bool; 256],
    ) -> bool {
        const MOVEMENT_VKS: [u16; 4] = [0x57, 0x41, 0x53, 0x44]; // W, A, S, D
        let is_current_movement = MOVEMENT_VKS.contains(&vk);
        let is_current_aux = matches!(
            vk,
            VK_SPACE
                | VK_SHIFT
                | VK_LSHIFT
                | VK_RSHIFT
                | VK_CONTROL
                | VK_LCONTROL
                | VK_RCONTROL
        );
        let is_repeat = usize::from(vk) < 256 && held_vks[usize::from(vk)];

        // Signal 1a: Sustained Movement Chording (holding a WASD key for >= 250ms
        // while pressing another movement key or Jump/Sprint/Crouch).
        if is_current_movement || is_current_aux {
            for &m_vk in &MOVEMENT_VKS {
                if m_vk != vk && held_vks[usize::from(m_vk)] {
                    let down_t = self.key_down_time[usize::from(m_vk)];
                    if down_t > 0 && now_ms.saturating_sub(down_t) >= 250 {
                        self.reset();
                        return true;
                    }
                }
            }
        }

        // Signal 1b: Sustained Single-Key Hold Auto-Repeat (holding W/A/S/D
        // continuously for >= 350ms until Windows key-repeat fires).
        if is_current_movement && is_repeat {
            let down_t = self.key_down_time[usize::from(vk)];
            if down_t > 0 && now_ms.saturating_sub(down_t) >= 350 {
                self.reset();
                return true;
            }
            return false;
        }

        // Ignore non-movement auto-repeat events so holding Space/other keys doesn't
        // pollute the recent key ring buffer.
        if is_repeat {
            return false;
        }

        // Record fresh key-down to sequence ring buffer
        self.recent_keys[self.index] = vk;
        self.recent_timestamps[self.index] = now_ms;
        self.index = (self.index + 1) % 8;
        if self.count < 8 {
            self.count += 1;
        }

        // Signal 2: Rapid Arrow key sequence (>= 3 arrow keys within 1200ms)
        // Arrow keys are NEVER typing letters in Vietnamese Telex/VNI.
        let is_arrow = matches!(vk, VK_LEFT | VK_UP | VK_RIGHT | VK_DOWN);
        if is_arrow && self.count >= 3 {
            let mut arrow_count = 0;
            for i in 0..self.count.min(5) {
                let idx = (self.index + 8 - 1 - i) % 8;
                let k = self.recent_keys[idx];
                let ts = self.recent_timestamps[idx];
                if now_ms.saturating_sub(ts) > 1200 {
                    break;
                }
                if matches!(k, VK_LEFT | VK_UP | VK_RIGHT | VK_DOWN) {
                    arrow_count += 1;
                }
            }
            if arrow_count >= 3 {
                self.reset();
                return true;
            }
        }

        // Signal 3: Rapid WASD strafing/dodging without long holds:
        // - 4+ alternating opposite-axis taps (A<->D or W<->S) within 1000ms, OR
        // - 5+ consecutive WASD taps within 1200ms without a Vietnamese 'dd' prefix.
        if is_current_movement && self.count >= 4 {
            let mut wasd_seq = [0u16; 8];
            let mut seq_len = 0usize;
            for i in 0..self.count {
                let idx = (self.index + 8 - 1 - i) % 8;
                let k = self.recent_keys[idx];
                let ts = self.recent_timestamps[idx];
                if now_ms.saturating_sub(ts) > 1200 || !MOVEMENT_VKS.contains(&k) {
                    break;
                }
                wasd_seq[seq_len] = k;
                seq_len += 1;
            }

            if seq_len >= 4 {
                let newest_ts = now_ms;
                let fourth_ts = self.recent_timestamps[(self.index + 8 - 4) % 8];
                let within_1s = newest_ts.saturating_sub(fourth_ts) <= 1000;
                let is_ad_strafe = (wasd_seq[0] == 0x41 && wasd_seq[1] == 0x44
                    && wasd_seq[2] == 0x41 && wasd_seq[3] == 0x44)
                    || (wasd_seq[0] == 0x44 && wasd_seq[1] == 0x41
                        && wasd_seq[2] == 0x44 && wasd_seq[3] == 0x41);
                let is_ws_strafe = (wasd_seq[0] == 0x57 && wasd_seq[1] == 0x53
                    && wasd_seq[2] == 0x57 && wasd_seq[3] == 0x53)
                    || (wasd_seq[0] == 0x53 && wasd_seq[1] == 0x57
                        && wasd_seq[2] == 0x53 && wasd_seq[3] == 0x57);
                if within_1s && (is_ad_strafe || is_ws_strafe) {
                    self.reset();
                    return true;
                }
            }

            if seq_len >= 5 {
                let has_dd_prefix = (0..seq_len - 1)
                    .any(|i| wasd_seq[i] == 0x44 && wasd_seq[i + 1] == 0x44);
                if !has_dd_prefix || seq_len >= 6 {
                    self.reset();
                    return true;
                }
            }
        }

        false
    }

    pub fn reset(&mut self) {
        self.count = 0;
        self.index = 0;
    }
}

pub struct HookState {
    pub engine: VietFlowEngine,
    pub config: AppConfig,
    pub user_enabled: bool,
    pub ctrl_pressed: bool,
    pub shift_pressed: bool,
    pub alt_pressed: bool,
    pub win_pressed: bool,
    pub last_foreground: HWND,
    pub is_foreground_excluded: bool,
    /// True when the user temporarily enabled Vietnamese for one excluded app.
    /// It survives focus changes to the tray/shell, but resets when a different
    /// normal app becomes active.
    pub manual_override: bool,
    /// Excluded process that the temporary override applies to.
    pub override_process: Option<String>,
    /// Most recent excluded process, remembered through a tray/shell focus
    /// change so clicking the tray icon can still target the game/app.
    pub last_game_process: Option<String>,
    /// Currently focused process name for dynamic per-app mode tracking.
    pub current_process: Option<String>,
    /// Memory map of per-app mode settings (lowercase process name -> is_vietnamese).
    pub per_app_modes: HashMap<String, bool>,
    /// Once the user explicitly enabled temporary mode for an excluded app,
    /// the V/E hotkey may toggle it on and off until they leave that app.
    pub override_unlocked: bool,
    /// True when the foreground window's keyboard layout is not US-EN.
    pub non_us_layout: bool,
    /// True when the foreground window is ANSI-only and cannot render Unicode
    /// characters (for example the VBA IDE).
    pub non_unicode_window: bool,
    /// Per-app overrides resolved for the current foreground executable.
    pub active_profile: Option<AppProfile>,
    /// 0: Auto, 1: Unicode, 2: scan-code, 3: clipboard, 4: safe paced.
    pub injection_mode: u8,
    /// Raw characters typed while Vietnamese is disabled but macros are on.
    pub macro_buffer: String,
    /// Keystrokes buffered in English mode for automatic smart language switching.
    pub english_word_buffer: String,
    /// Whether the current English word started after a valid boundary (whitespace, quotes, opening bracket).
    pub english_word_valid: bool,
    /// Timestamp (GetTickCount64) until which AutoSwitch is paused after manual hotkey toggle.
    pub auto_pause_until_ms: u64,
    pub tray_hwnd: HWND,
    pub hook_handle: HHOOK,
    pub mouse_hook_handle: HHOOK,
    pub win_event_hook: HWINEVENTHOOK,
    pub focus_event_hook: HWINEVENTHOOK,
    pub tsf_registered: bool,
    pub held_vks: [bool; 256],
    pub foreground_pid: u32,
    pub foreground_tid: u32,
    pub game_detector: GameDetectionTracker,
    /// True when a modifier-only hotkey (Ctrl+Shift or Alt+Shift) chord is armed.
    pub modifier_chord_armed: bool,
    /// True when a third non-chord key was pressed while the chord was held.
    pub modifier_chord_dirtied: bool,
    /// True when the current chord press has already triggered a language toggle upon modifier release.
    pub modifier_chord_triggered: bool,
}

unsafe impl Send for HookState {}
unsafe impl Sync for HookState {}

impl HookState {
    #[inline]
    pub fn effective_enabled(&self) -> bool {
        (self.user_enabled || self.manual_override)
            && (!self.is_foreground_excluded || self.manual_override)
            && !(self.config.disable_on_non_us_layout && self.non_us_layout)
            && !(self.config.disable_on_non_unicode_window && self.non_unicode_window && self.config.charset == 0)
    }

    /// In TSF mode, Windows language selection (VIE vs ENG) controls V/E switching
    /// rather than the Hook-mode `user_enabled` flag; only app exclusions disable TIP.
    #[inline]
    pub fn effective_tsf_enabled(&self) -> bool {
        (!self.is_foreground_excluded || self.manual_override)
            && !(self.config.disable_on_non_unicode_window && self.non_unicode_window && self.config.charset == 0)
    }

    /// Macros are allowed when they are globally enabled and either the app
    /// profile explicitly allows them, the active mode is Vietnamese, or the
    /// user opted into macros while typing is disabled.
    #[inline]
    pub fn macros_allowed(&self) -> bool {
        if !self.config.enable_macro {
            return false;
        }
        if let Some(profile) = &self.active_profile {
            if profile.allow_macro == Some(false) {
                return false;
            }
            if profile.allow_macro == Some(true) {
                return true;
            }
        }
        self.effective_enabled() || self.config.allow_macro_when_disabled
    }

    /// True when only macro expansion should run: Vietnamese typing is off but
    /// macros are explicitly available.
    #[inline]
    pub fn macro_only(&self) -> bool {
        !self.effective_enabled() && self.macros_allowed()
    }

    /// Global hotkeys are normally locked in excluded apps so a game cannot
    /// accidentally toggle Vietnamese. Users can opt out in the exclusions
    /// page; the tray/menu override stays available either way.
    #[inline]
    pub fn hotkeys_locked(&self) -> bool {
        self.is_foreground_excluded && self.config.lock_hotkeys_in_excluded_apps
    }

    /// Keep or clear the temporary override when focus moves. Tray/shell
    /// windows are ignored so clicking the tray icon does not lose the target
    /// game; a different real app ends the override.
    fn update_override_for_foreground(
        &mut self,
        proc_name: Option<&str>,
        excluded: bool,
        shell: bool,
    ) {
        let same_override = excluded
            && self.override_process.as_deref().is_some()
            && self.override_process.as_deref() == proc_name;

        if excluded {
            let same_game = self.last_game_process.as_deref() == proc_name;
            if !same_game {
                self.override_unlocked = false;
            }
            self.last_game_process = proc_name.map(str::to_string);
            if self.manual_override && self.override_process.is_none() {
                self.override_process = proc_name.map(str::to_string);
            } else if self.manual_override && !same_override {
                self.manual_override = false;
                self.override_process = None;
                self.override_unlocked = false;
            }
        } else if !shell {
            // A real non-excluded app means the temporary game override is over.
            self.manual_override = false;
            self.override_process = None;
            self.last_game_process = None;
            self.override_unlocked = false;
        }
    }

    /// Toggle the temporary override for the last excluded app. The first
    /// toggle enables Vietnamese, the second returns to auto-disable.
    pub fn toggle_temporary_override(&mut self) -> bool {
        if self.manual_override {
            self.manual_override = false;
            self.override_process = None;
        } else if let Some(game) = self.last_game_process.clone() {
            self.manual_override = true;
            self.override_process = Some(game);
            self.override_unlocked = true;
        } else {
            return false;
        }
        self.engine.reset_word();
        self.english_word_buffer.clear();
        self.english_word_valid = true;
        self.macro_buffer.clear();
        true
    }

    /// Toggle the normal global V/E mode.
    pub fn toggle_language(&mut self) {
        self.user_enabled = !self.user_enabled;
        self.config.enabled = self.user_enabled;
        if self.config.remember_per_app_mode && !self.is_foreground_excluded {
            if let Some(proc) = &self.current_process {
                self.per_app_modes.insert(proc.to_lowercase(), self.user_enabled);
                self.config.per_app_modes = self.per_app_modes.clone();
            }
        }
        self.engine.reset_word();
        self.english_word_buffer.clear();
        self.english_word_valid = true;
        self.macro_buffer.clear();
    }

    #[inline]
    /// True means the replacement was accepted for dispatch and its original
    /// key may be consumed. False means the caller MUST pass through the key.
    pub fn send_engine_output(&mut self, backspaces: usize, text: &str) -> bool {
        if backspaces > 0 || !text.is_empty() {
            // Clipboard content can be much larger than the async payload
            // budget. Never clone it or wait for the cache mutex on the
            // low-level keyboard callback; allow the native key on rejection.
            let Some(text) = crate::clipboard::expand_clipboard_bounded(
                text,
                crate::inject::MAX_PENDING_TEXT_BYTES,
            ) else {
                return false;
            };
            return send_atomic_batch_with_mode(backspaces, text.as_ref(), self.injection_mode);
        }
        true
    }

    /// Recompute engine options and the output mode after a foreground,
    /// profile, or config change.
    pub fn apply_runtime_profile(&mut self) {
        self.engine.options =
            engine_options_from_config(&self.config, self.active_profile.as_ref());
        self.engine.charset = charset_from_config(&self.config, self.active_profile.as_ref());
        self.injection_mode = normalize_injection_mode(
            self.active_profile
                .as_ref()
                .and_then(|profile| profile.injection_mode)
                .unwrap_or(self.config.injection_mode),
        );
        self.engine.reset_word();
        self.english_word_buffer.clear();
        self.english_word_valid = true;
        self.macro_buffer.clear();
    }

    pub fn load_macros(&mut self) {
        self.engine.macros.clear();
        for (trigger, replacement) in &self.config.macros {
            self.engine.macros.insert(trigger, replacement);
        }
    }

    /// Detach `WH_MOUSE_LL` whenever TSF mode owns composition or an excluded
    /// game/app is focused without manual override. Eliminates 1000Hz-8000Hz
    /// mouse hook context switches during gaming.
    pub unsafe fn sync_mouse_hook(&mut self) {
        let need_mouse_hook =
            !self.tsf_registered && (!self.is_foreground_excluded || self.manual_override);
        if need_mouse_hook && self.mouse_hook_handle.is_null() && !self.hook_handle.is_null() {
            self.mouse_hook_handle =
                SetWindowsHookExW(WH_MOUSE_LL, Some(low_level_mouse_proc), 0 as HMODULE, 0);
        } else if !need_mouse_hook && !self.mouse_hook_handle.is_null() {
            UnhookWindowsHookEx(self.mouse_hook_handle);
            self.mouse_hook_handle = null_mut();
        }
    }
}

pub static STATE: Mutex<Option<HookState>> = Mutex::new(None);
/// Fast atomic guard so mouse clicks skip locking `STATE` when no typing buffer or chord is active.
static MOUSE_RESET_NEEDED: AtomicBool = AtomicBool::new(false);

// 0: idle, 1: a modifier hotkey whose physical key-up must pass, 2: a
// consumed hotkey whose key-up must also be suppressed. Keep this independent
// from STATE so key-up can release the latch even if the hook mutex is busy.
const HOTKEY_IDLE: u8 = 0;
const HOTKEY_MODIFIER: u8 = 1;
const HOTKEY_CONSUMED: u8 = 2;
static HOTKEY_PRESS_LATCH: [AtomicU8; 256] =
    [const { AtomicU8::new(HOTKEY_IDLE) }; 256];

/// Exactly one command per physical key press, even if Windows sends repeated
/// WM_KEYDOWN/WM_SYSKEYDOWN. Only the key that triggers the chord is latched.
fn claim_hotkey_press(latch: &AtomicU8, consume_native_key: bool) -> bool {
    let state = if consume_native_key {
        HOTKEY_CONSUMED
    } else {
        HOTKEY_MODIFIER
    };
    latch
        .compare_exchange(HOTKEY_IDLE, state, Ordering::AcqRel, Ordering::Acquire)
        .is_ok()
}

/// Release must run before trying STATE.try_lock. A consumed key's physical
/// key-up is suppressed to avoid an orphan key-up in the target application.
fn release_hotkey_press(latch: &AtomicU8) -> bool {
    latch.swap(HOTKEY_IDLE, Ordering::AcqRel) == HOTKEY_CONSUMED
}

/// All other physical events are untouched; only auto-repeat of a previously
/// consumed hotkey can be suppressed before trying the shared-state mutex.
fn repeated_hotkey_is_consumed(latch: &AtomicU8) -> bool {
    latch.load(Ordering::Acquire) == HOTKEY_CONSUMED
}

/// Record an initial physical key-down and classify subsequent auto-repeat.
/// Never index the 256-element key table with an unchecked VK (an unusual
/// device or malformed hook message must not panic across the system ABI).
fn track_held_key_repeat(held_vks: &mut [bool; 256], vk: u16, physically_down: bool) -> bool {
    let Some(held) = held_vks.get_mut(usize::from(vk)) else {
        return false;
    };
    // A missed release can be recovered when Windows reports key-up state.
    if !physically_down {
        *held = false;
    }
    let repeated = *held;
    *held = true;
    repeated
}


fn engine_options_from_config(
    config: &AppConfig,
    profile: Option<&AppProfile>,
) -> EngineOptions {
    let configured_method = profile
        .and_then(|profile| profile.method)
        .unwrap_or(config.method);
    let method = match configured_method {
        1 => InputMethod::Vni,
        2 => InputMethod::Viqr,
        3 => InputMethod::SimpleTelex,
        4 => InputMethod::TelexSimple2,
        5 => InputMethod::TelexVni,
        _ => InputMethod::Telex,
    };

    EngineOptions {
        method,
        spell_check: config.spell_check,
        modern_style: config.modern_style,
        free_marking: config.free_marking,
        auto_non_vn_restore: config.auto_restore,
        auto_switch_by_typing: config.auto_switch_by_typing,
        fix_shift_lag: config.fix_shift_lag,
        enable_macro: config.enable_macro
            && profile.and_then(|profile| profile.allow_macro).unwrap_or(true),
        allow_macro_when_disabled: config.allow_macro_when_disabled,
        // Legacy core field; clipboard injection has been removed.
        use_clipboard_for_unicode: false,
        typing_timeout_ms: config.typing_timeout_ms,
        foreign_initials: config.normalized_foreign_initials(),
        custom_english_keywords: config.normalized_english_keywords(),
        removed_english_keywords: config.normalized_removed_english_keywords(),
        can_rewrite_previous_word: true,
    }
}

fn charset_from_config(config: &AppConfig, profile: Option<&AppProfile>) -> CharsetId {
    let configured_charset = profile
        .and_then(|profile| profile.charset)
        .unwrap_or(config.charset);
    match configured_charset {
        1 => CharsetId::UnicodeComposite,
        2 => CharsetId::Tcvn3,
        3 => CharsetId::VniWindows,
        _ => CharsetId::Unicode,
    }
}

/// Check and react when the foreground active window changes.
/// If entering an excluded app: automatically flip to English [E].
/// When leaving back to normal app: automatically restore the user's selected mode.
unsafe fn is_shell_window(hwnd: HWND) -> bool {
    let mut buffer = [0u16; 64];
    let len = GetClassNameW(hwnd, buffer.as_mut_ptr(), buffer.len() as i32);
    if len <= 0 {
        return false;
    }
    let class = String::from_utf16_lossy(&buffer[..len as usize]);
    matches!(
        class.as_str(),
        "Shell_TrayWnd"
            | "Shell_SecondaryTrayWnd"
            | "NotifyIconOverflowWindow"
            | "TaskListThumbnailWnd"
            | "DV2ControlHost"
            | "TopLevelWindowForOverflowXamlIsland"
            | "XamlExplorerHostIslandWindow"
            | "VietFlowMessageWindowClass"
    )
}

unsafe fn is_non_unicode_window(hwnd: HWND) -> bool {
    if hwnd.is_null() {
        return false;
    }
    IsWindowUnicode(hwnd) == 0
}

unsafe fn is_non_us_layout(hwnd: HWND) -> bool {
    if hwnd.is_null() {
        return false;
    }
    let thread_id = GetWindowThreadProcessId(hwnd, null_mut());
    if thread_id == 0 {
        return false;
    }
    let layout = GetKeyboardLayout(thread_id);
    if layout.is_null() {
        return false;
    }
    let hkl_val = layout as usize;
    let lang_id = (hkl_val & 0xFFFF) as u16;
    let phys_id = ((hkl_val >> 16) & 0xFFFF) as u16;
    // Allow US (0x0409) and Vietnamese (0x042A) backed by US physical layout (0x0409).
    !(lang_id == 0x0409 || (lang_id == 0x042A && phys_id == 0x0409))
}

pub unsafe fn check_foreground_change(foreground: HWND) {
    if foreground.is_null() {
        return;
    }

    let mut lock = match STATE.try_lock() {
        Ok(l) => l,
        Err(_) => return,
    };
    let state = match lock.as_mut() {
        Some(s) => s,
        None => return,
    };

    if foreground == state.last_foreground {
        // The keyboard layout or window Unicode mode can change without a
        // foreground event. Only query the guards the user enabled.
        let non_us = state.config.disable_on_non_us_layout && is_non_us_layout(foreground);
        let non_unicode =
            state.config.disable_on_non_unicode_window && is_non_unicode_window(foreground);
        if non_us != state.non_us_layout || non_unicode != state.non_unicode_window {
            state.non_us_layout = non_us;
            state.non_unicode_window = non_unicode;
            state.apply_runtime_profile();
            let tray_hwnd = state.tray_hwnd;
            let effective = state.effective_enabled();
            drop(lock);
            PostMessageW(tray_hwnd, WM_TRAYICON, 0, if effective { 1 } else { 0 });
        }
        return;
    }

    let old_excluded = state.is_foreground_excluded;
    let old_non_us = state.non_us_layout;
    let old_non_unicode = state.non_unicode_window;
    let old_effective = state.effective_enabled();

    let proc_name = get_process_name_for_window(foreground);
    let mut excluded = is_app_excluded(
        proc_name.as_deref(),
        &state.config.excluded_apps,
        state.config.smart_prefix_matching,
    );
    if !excluded && state.config.auto_exclude_apps {
        if let Some(proc) = proc_name.as_deref() {
            if is_auto_excluded_app(proc) {
                excluded = true;
            }
        }
    }
    let shell = is_shell_window(foreground);

    let mut current_pid = 0u32;
    let current_tid = GetWindowThreadProcessId(foreground, &mut current_pid);
    state.foreground_pid = current_pid;
    state.foreground_tid = current_tid;

    state.last_foreground = foreground;
    state.engine.reset();
    state.macro_buffer.clear();
    state.english_word_buffer.clear();
    state.english_word_valid = true;
    MOUSE_RESET_NEEDED.store(false, Ordering::Release);
    state.update_override_for_foreground(proc_name.as_deref(), excluded, shell);
    crate::omnibox::on_foreground_changed(proc_name.as_deref());

    state.is_foreground_excluded = excluded;
    if !shell && proc_name.is_some() {
        state.current_process = proc_name.clone();
        if state.config.remember_per_app_mode && !excluded {
            if let Some(proc) = &proc_name {
                let key = proc.to_lowercase();
                if let Some(&saved_mode) = state.per_app_modes.get(&key) {
                    state.user_enabled = saved_mode;
                } else {
                    state.per_app_modes.insert(key, state.user_enabled);
                }
            }
        }
    }
    state.non_us_layout = state.config.disable_on_non_us_layout && is_non_us_layout(foreground);
    state.non_unicode_window =
        state.config.disable_on_non_unicode_window && is_non_unicode_window(foreground);
    state.active_profile = profile_for_app(
        proc_name.as_deref(),
        &state.config.app_profiles,
        state.config.smart_prefix_matching,
    )
    .cloned();
    state.apply_runtime_profile();
    state.sync_mouse_hook();

    let effective = state.effective_enabled();
    let tsf_effective = state.effective_tsf_enabled();
    crate::tsf::sync_tsf_config_with_profile(
        &state.config,
        state.active_profile.as_ref(),
        tsf_effective,
    );
    if old_excluded != state.is_foreground_excluded
        || old_non_us != state.non_us_layout
        || old_non_unicode != state.non_unicode_window
        || old_effective != effective
    {
        let tray_hwnd = state.tray_hwnd;
        drop(lock);
        PostMessageW(tray_hwnd, WM_TRAYICON, 0, if effective { 1 } else { 0 });
    }
}

unsafe extern "system" fn win_event_proc(
    _h_win_event_hook: HWINEVENTHOOK,
    event: u32,
    hwnd: HWND,
    _id_object: i32,
    _id_child: i32,
    _id_event_thread: u32,
    _dwms_event_time: u32,
) {
    if event == EVENT_SYSTEM_FOREGROUND {
        check_foreground_change(hwnd);
    } else if event == EVENT_OBJECT_FOCUS {
        crate::omnibox::on_object_focus_event();
    }
}

/// Apply a freshly loaded configuration to the running hook without restarting daemon.
pub unsafe fn apply_config(config: AppConfig) {
    let mut lock = match STATE.lock() {
        Ok(lock) => lock,
        Err(_) => return,
    };
    let state = match lock.as_mut() {
        Some(state) => state,
        None => return,
    };

    let foreground = state.last_foreground;
    let proc_name = if foreground.is_null() {
        None
    } else {
        get_process_name_for_window(foreground)
    };
    let active_profile =
        profile_for_app(proc_name.as_deref(), &config.app_profiles, config.smart_prefix_matching).cloned();
    let non_us = config.disable_on_non_us_layout
        && !foreground.is_null()
        && is_non_us_layout(foreground);
    let non_unicode = config.disable_on_non_unicode_window
        && !foreground.is_null()
        && is_non_unicode_window(foreground);
    let excluded = is_app_excluded(
        proc_name.as_deref(),
        &config.excluded_apps,
        config.smart_prefix_matching,
    );
    let shell = !foreground.is_null() && is_shell_window(foreground);
    let start_with_windows = config.start_with_windows;
    let startup_changed = state.config.start_with_windows != start_with_windows;

    state.update_override_for_foreground(proc_name.as_deref(), excluded, shell);

    state.user_enabled = config.enabled;
    state.is_foreground_excluded = excluded;
    state.non_us_layout = non_us;
    state.non_unicode_window = non_unicode;
    state.active_profile = active_profile;
    for (k, v) in &config.per_app_modes {
        state.per_app_modes.entry(k.clone()).or_insert(*v);
    }
    state.config = config;
    state.apply_runtime_profile();
    state.load_macros();

    let tray_hwnd = state.tray_hwnd;
    let effective = state.effective_enabled();
    let tsf_effective = state.effective_tsf_enabled();
    state.tsf_registered = crate::tsf::is_tsf_mode_active();
    state.sync_mouse_hook();
    crate::tsf::sync_tsf_config_with_profile(
        &state.config,
        state.active_profile.as_ref(),
        tsf_effective,
    );
    drop(lock);

    // The UI only writes the JSON file; apply the registry side-effect here so
    // "Khởi động cùng Windows" takes effect without restarting the daemon.
    if startup_changed {
        set_start_with_windows(start_with_windows);
    }

    PostMessageW(tray_hwnd, WM_TRAYICON, 0, if effective { 1 } else { 0 });
}

pub unsafe fn install_hook(tray_hwnd: HWND, config: AppConfig) {
    // A reconnect/reinstall must not inherit hotkey presses from a prior hook.
    for latch in &HOTKEY_PRESS_LATCH {
        latch.store(HOTKEY_IDLE, Ordering::Release);
    }
    let initial_foreground = GetForegroundWindow();
    let initial_proc = get_process_name_for_window(initial_foreground);
    let initial_excluded = is_app_excluded(
        initial_proc.as_deref(),
        &config.excluded_apps,
        config.smart_prefix_matching,
    );
    let mut user_enabled = config.enabled;
    let mut per_app_modes = config.per_app_modes.clone();
    if config.remember_per_app_mode {
        if let Some(proc) = &initial_proc {
            let key = proc.to_lowercase();
            if let Some(&saved_mode) = per_app_modes.get(&key) {
                user_enabled = saved_mode;
            } else if !initial_excluded {
                per_app_modes.insert(key, user_enabled);
            }
        }
    }
    let initial_non_us = config.disable_on_non_us_layout && is_non_us_layout(initial_foreground);
    let initial_non_unicode =
        config.disable_on_non_unicode_window && is_non_unicode_window(initial_foreground);
    let initial_profile = profile_for_app(
        initial_proc.as_deref(),
        &config.app_profiles,
        config.smart_prefix_matching,
    )
    .cloned();
    let options = engine_options_from_config(&config, initial_profile.as_ref());
    let charset = charset_from_config(&config, initial_profile.as_ref());
    let injection_mode = normalize_injection_mode(
        initial_profile
            .as_ref()
            .and_then(|profile| profile.injection_mode)
            .unwrap_or(config.injection_mode),
    );

    let mut engine = VietFlowEngine::new(options, charset);
    engine.macros.clear();
    for (k, v) in &config.macros {
        engine.macros.insert(k, v);
    }

    // Start the async worker before attaching keyboard hooks so the hook
    // callback never performs thread creation on a large macro.
    crate::inject::prewarm_async_injector();
    crate::omnibox::prewarm_omnibox_probe();
    crate::omnibox::on_foreground_changed(initial_proc.as_deref());
    prewarm_notification_sound();

    let tsf_registered = crate::tsf::is_tsf_mode_active();

    // Keep WH_KEYBOARD_LL installed in TSF mode for hotkeys and non-TSF fallback,
    // but skip WH_MOUSE_LL in TSF mode or excluded games so high-polling mice
    // incur zero kernel hook overhead.
    let hook_handle = SetWindowsHookExW(
        WH_KEYBOARD_LL,
        Some(low_level_keyboard_proc),
        0 as HMODULE,
        0,
    );
    let mouse_hook_handle = if !tsf_registered && !initial_excluded {
        SetWindowsHookExW(
            WH_MOUSE_LL,
            Some(low_level_mouse_proc),
            0 as HMODULE,
            0,
        )
    } else {
        null_mut()
    };
    let win_event_hook = SetWinEventHook(
        EVENT_SYSTEM_FOREGROUND,
        EVENT_SYSTEM_FOREGROUND,
        null_mut(),
        Some(win_event_proc),
        0,
        0,
        WINEVENT_OUTOFCONTEXT,
    );
    let focus_event_hook = SetWinEventHook(
        EVENT_OBJECT_FOCUS,
        EVENT_OBJECT_FOCUS,
        null_mut(),
        Some(win_event_proc),
        0,
        0,
        WINEVENT_OUTOFCONTEXT,
    );

    // Keep the Run key in sync even when the daemon starts after the UI saved
    // the setting while it was not running.
    set_start_with_windows(config.start_with_windows);

    let mut initial_pid = 0u32;
    let initial_tid = if !initial_foreground.is_null() {
        GetWindowThreadProcessId(initial_foreground, &mut initial_pid)
    } else {
        0
    };

    let mut lock = STATE.lock().unwrap();
    *lock = Some(HookState {
        engine,
        config,
        user_enabled,
        ctrl_pressed: false,
        shift_pressed: false,
        alt_pressed: false,
        win_pressed: false,
        last_foreground: initial_foreground,
        is_foreground_excluded: initial_excluded,
        manual_override: false,
        override_process: None,
        last_game_process: if initial_excluded { initial_proc.clone() } else { None },
        current_process: initial_proc.clone(),
        per_app_modes,
        override_unlocked: false,
        non_us_layout: initial_non_us,
        non_unicode_window: initial_non_unicode,
        active_profile: initial_profile,
        injection_mode,
        macro_buffer: String::new(),
        english_word_buffer: String::new(),
        english_word_valid: true,
        auto_pause_until_ms: 0,
        tray_hwnd,
        hook_handle,
        mouse_hook_handle,
        win_event_hook,
        focus_event_hook,
        tsf_registered,
        held_vks: [false; 256],
        foreground_pid: initial_pid,
        foreground_tid: initial_tid,
        game_detector: GameDetectionTracker::new(),
        modifier_chord_armed: false,
        modifier_chord_dirtied: false,
        modifier_chord_triggered: false,
    });
    drop(lock);
}

pub unsafe fn uninstall_hook() {
    let mut lock = STATE.lock().unwrap();
    if let Some(state) = lock.take() {
        if !state.win_event_hook.is_null() {
            UnhookWinEvent(state.win_event_hook);
        }
        if !state.focus_event_hook.is_null() {
            UnhookWinEvent(state.focus_event_hook);
        }
        if !state.hook_handle.is_null() {
            UnhookWindowsHookEx(state.hook_handle);
        }
        if !state.mouse_hook_handle.is_null() {
            UnhookWindowsHookEx(state.mouse_hook_handle);
        }
    }
}

pub const WH_MOUSE_LL: i32 = 14;
pub const WM_LBUTTONDOWN: u32 = 0x0201;
pub const WM_LBUTTONUP: u32 = 0x0202;
pub const WM_RBUTTONDOWN: u32 = 0x0204;
pub const WM_MBUTTONDOWN: u32 = 0x0207;

pub unsafe extern "system" fn low_level_mouse_proc(
    n_code: i32,
    w_param: WPARAM,
    l_param: LPARAM,
) -> LRESULT {
    if n_code >= 0 {
        let msg = w_param as u32;
        if (msg == WM_LBUTTONDOWN
            || msg == WM_LBUTTONUP
            || msg == WM_RBUTTONDOWN
            || msg == WM_MBUTTONDOWN)
            && MOUSE_RESET_NEEDED.load(Ordering::Acquire)
        {
            if let Ok(mut lock) = STATE.try_lock() {
                MOUSE_RESET_NEEDED.store(false, Ordering::Release);
                if let Some(state) = lock.as_mut() {
                    state.engine.reset();
                    state.macro_buffer.clear();
                    state.english_word_buffer.clear();
                    state.english_word_valid = true;
                    state.modifier_chord_armed = false;
                    state.modifier_chord_dirtied = true;
                    state.modifier_chord_triggered = false;
                }
            }
        }
    }
    CallNextHookEx(null_mut(), n_code, w_param, l_param)
}

#[inline]
unsafe fn is_vk_down(vk: u16) -> bool {
    (GetAsyncKeyState(vk as i32) as i16) < 0
}

#[inline]
pub fn is_whitespace_key(vk: u16) -> bool {
    matches!(vk, VK_SPACE | VK_RETURN | VK_TAB)
}

#[inline]
pub fn is_word_start_key(vk: u16, shift: bool) -> bool {
    is_whitespace_key(vk)
        || (shift && vk == 0x39) // '(' (Shift + 9)
        || (!shift && vk == VK_OEM_4) // '['
        || (shift && vk == VK_OEM_4) // '{'
        || vk == VK_OEM_7 // '\'' or '"'
        || (!shift && vk == VK_OEM_3) // '`'
        || (shift && vk == VK_OEM_COMMA) // '<'
}

#[inline]
pub fn is_word_break_key(vk: u16, shift: bool) -> bool {
    matches!(vk, VK_SPACE | VK_RETURN | VK_TAB)
        || (!shift && vk == VK_OEM_COMMA) // ','
        || (!shift && vk == VK_OEM_PERIOD) // '.'
        || (!shift && vk == VK_OEM_1) // ';'
        || (shift && vk == VK_OEM_1) // ':'
        || (shift && vk == VK_OEM_2) // '?'
        || (shift && vk == 0x31) // '!'
        || vk == VK_OEM_7 // '\'' or '"'
        || (shift && vk == 0x30) // ')'
        || (!shift && vk == VK_OEM_6) // ']'
        || (shift && vk == VK_OEM_6) // '}'
        || (shift && vk == VK_OEM_PERIOD) // '>'
}

#[inline]
pub fn is_identifier_separator(vk: u16, shift: bool) -> bool {
    (shift && vk == VK_OEM_MINUS) // '_'
        || (!shift && vk == VK_OEM_MINUS) // '-'
        || (!shift && vk == VK_OEM_2) // '/'
        || vk == VK_OEM_5 // '\' or '|'
        || (shift && vk == 0x32) // '@'
        || (shift && matches!(vk, 0x33..=0x38)) // '#', '$', '%', '^', '&', '*'
        || vk == VK_OEM_PLUS // '=' or '+'
        || (shift && vk == VK_OEM_3) // '~'
}

pub unsafe extern "system" fn low_level_keyboard_proc(
    n_code: i32,
    w_param: WPARAM,
    l_param: LPARAM,
) -> LRESULT {
    if n_code < 0 {
        return CallNextHookEx(null_mut(), n_code, w_param, l_param);
    }

    let kbd = *(l_param as *const KBDLLHOOKSTRUCT);

    // Skip all injected keys (prevents recursive loops when SendInput emits keys)
    if (kbd.flags & LLKHF_INJECTED) != 0 || kbd.dwExtraInfo == VIETFLOW_MAGIC {
        return CallNextHookEx(null_mut(), n_code, w_param, l_param);
    }

    // Track physical hotkey key-up even if STATE.try_lock fails. Otherwise
    // a held Ctrl+Space/Alt+Z repeats the toggle or leaks a native key-up
    // after VietFlow swallowed the corresponding key-down.
    let msg = w_param as u32;
    let vk = kbd.vkCode as u16;
    if vk < 256 {
        let latch = &HOTKEY_PRESS_LATCH[vk as usize];
        if matches!(msg, WM_KEYUP | WM_SYSKEYUP) && release_hotkey_press(latch) {
            return 1;
        }
        if matches!(msg, WM_KEYDOWN | WM_SYSKEYDOWN)
            && repeated_hotkey_is_consumed(latch)
        {
            return 1;
        }
    }

    let foreground = GetForegroundWindow();

    let mut lock = match STATE.try_lock() {
        Ok(l) => l,
        Err(_) => return CallNextHookEx(null_mut(), n_code, w_param, l_param),
    };

    let state = match lock.as_mut() {
        Some(s) => s,
        None => return CallNextHookEx(null_mut(), n_code, w_param, l_param),
    };

    // Only inspect foreground app if the window focus actually shifted
    if !foreground.is_null() && foreground != state.last_foreground {
        drop(lock);
        check_foreground_change(foreground);
        lock = match STATE.try_lock() {
            Ok(l) => l,
            Err(_) => return CallNextHookEx(null_mut(), n_code, w_param, l_param),
        };
        if lock.is_none() {
            return CallNextHookEx(null_mut(), n_code, w_param, l_param);
        }
    }

    let state = lock.as_mut().unwrap();

    let msg = w_param as u32;
    let is_key_down = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
    let is_key_up = msg == WM_KEYUP || msg == WM_SYSKEYUP;

    let vk = kbd.vkCode as u16;
    let scan_code = kbd.scanCode;

    // Synchronize modifiers with physical keyboard state via GetAsyncKeyState.
    // Generic VK_CONTROL / VK_SHIFT / VK_MENU already reflect either left or
    // right physical key in Win32, avoiding 6 redundant syscalls per key event.
    state.ctrl_pressed = is_vk_down(VK_CONTROL);
    state.shift_pressed = is_vk_down(VK_SHIFT);
    state.alt_pressed = is_vk_down(VK_MENU);
    state.win_pressed = is_vk_down(VK_LWIN) || is_vk_down(VK_RWIN);

    // Complement GetAsyncKeyState with the immediate hook event's VK, as WH_KEYBOARD_LL
    // executes before the OS asynchronously updates the GetAsyncKeyState table.
    if is_key_down {
        match vk {
            VK_CONTROL | VK_LCONTROL | VK_RCONTROL => state.ctrl_pressed = true,
            VK_SHIFT | VK_LSHIFT | VK_RSHIFT => state.shift_pressed = true,
            VK_MENU | VK_LMENU | VK_RMENU => state.alt_pressed = true,
            VK_LWIN | VK_RWIN => state.win_pressed = true,
            _ => {}
        }
    } else if is_key_up {
        match vk {
            VK_CONTROL => state.ctrl_pressed = false,
            VK_LCONTROL => state.ctrl_pressed = is_vk_down(VK_RCONTROL),
            VK_RCONTROL => state.ctrl_pressed = is_vk_down(VK_LCONTROL),
            VK_SHIFT => state.shift_pressed = false,
            VK_LSHIFT => state.shift_pressed = is_vk_down(VK_RSHIFT),
            VK_RSHIFT => state.shift_pressed = is_vk_down(VK_LSHIFT),
            VK_MENU => state.alt_pressed = false,
            VK_LMENU => state.alt_pressed = is_vk_down(VK_RMENU),
            VK_RMENU => state.alt_pressed = is_vk_down(VK_LMENU),
            VK_LWIN => state.win_pressed = is_vk_down(VK_RWIN),
            VK_RWIN => state.win_pressed = is_vk_down(VK_LWIN),
            _ => {}
        }
    }

    let hotkeys_locked = state.hotkeys_locked();
    let language_allowed =
        language_hotkey_allowed(hotkeys_locked, state.is_foreground_excluded, state.override_unlocked);

    if is_key_up {
        if vk < 256 {
            state.held_vks[vk as usize] = false;
            state.game_detector.key_down_time[vk as usize] = 0;
        }

        // Clean release of modifier-only hotkey chord (e.g. Ctrl+Shift, Alt+Shift).
        // Triggers toggle only when NO other key was pressed while the chord was held.
        if is_modifier_only_hotkey(&state.config.hotkey_mode)
            && modifier_chord_matches_vk(&state.config.hotkey_mode, vk)
        {
            if state.modifier_chord_armed
                && !state.modifier_chord_dirtied
                && !state.modifier_chord_triggered
                && language_allowed
                && !state.tsf_registered
            {
                if state.config.pause_auto_after_manual {
                    let now_tick = get_tick_count_64();
                    state.auto_pause_until_ms = now_tick + 5000;
                }

                if state.is_foreground_excluded {
                    state.toggle_temporary_override();
                    state.sync_mouse_hook();
                } else {
                    state.toggle_language();
                    crate::request_hotkey_mode_persist(state.tray_hwnd);
                }
                state.game_detector.reset();

                if state.config.notification_sound {
                    play_notification_sound();
                }

                let tray_hwnd = state.tray_hwnd;
                let effective = state.effective_enabled();
                crate::tsf::sync_tsf_config_with_profile(
                    &state.config,
                    state.active_profile.as_ref(),
                    effective,
                );

                PostMessageW(tray_hwnd, WM_TRAYICON, 0, if effective { 1 } else { 0 });
                state.modifier_chord_triggered = true;
            }

            if is_all_chord_released(
                &state.config.hotkey_mode,
                state.ctrl_pressed,
                state.alt_pressed,
                state.shift_pressed,
            ) {
                state.modifier_chord_armed = false;
                state.modifier_chord_dirtied = false;
                state.modifier_chord_triggered = false;
            }
        }
    }
    if is_key_down {
        MOUSE_RESET_NEEDED.store(true, Ordering::Relaxed);
        if vk < 256 && !state.held_vks[vk as usize] {
            state.game_detector.key_down_time[vk as usize] = get_tick_count_64();
        }

        // Track modifier chord state for modifier-only hotkeys
        if is_modifier_only_hotkey(&state.config.hotkey_mode) {
            let is_chord_vk = modifier_chord_matches_vk(&state.config.hotkey_mode, vk);
            if is_chord_vk {
                if is_modifier_chord_satisfied(
                    &state.config.hotkey_mode,
                    state.ctrl_pressed,
                    state.alt_pressed,
                    state.shift_pressed,
                    state.win_pressed,
                ) {
                    state.modifier_chord_armed = true;
                    state.modifier_chord_dirtied = false;
                    state.modifier_chord_triggered = false;
                }
            } else {
                // Any third non-chord key (e.g. 'X' in Ctrl+Shift+X, 'S' in Ctrl+Shift+S)
                // dirties the chord so releasing Ctrl/Shift later will NOT toggle language.
                let chord_active = is_chord_active(
                    &state.config.hotkey_mode,
                    state.ctrl_pressed,
                    state.alt_pressed,
                    state.shift_pressed,
                );
                if chord_active || state.modifier_chord_armed {
                    state.modifier_chord_dirtied = true;
                }
            }
        }
    }

    if is_key_down && language_allowed {
        let ctrl = state.ctrl_pressed;
        let alt = state.alt_pressed;
        let shift = state.shift_pressed;
        let win = state.win_pressed;

        if !hotkeys_locked {
            // Configurable global settings hotkey (default: Ctrl+Shift+F5).
            if check_custom_hotkey(&state.config.hotkey_settings, ctrl, alt, shift, win, vk) {
                state.modifier_chord_dirtied = true;
                // Do not open multiple settings windows when the shortcut
                // auto-repeats. Settings hotkeys consume their trigger key.
                if vk < 256
                    && claim_hotkey_press(&HOTKEY_PRESS_LATCH[vk as usize], true)
                {
                    PostMessageW(state.tray_hwnd, WM_SETTINGS, 0, 0);
                }
                return 1;
            }
        }

        // Language toggle check for non-modifier hotkeys
        let is_toggle = if is_modifier_only_hotkey(&state.config.hotkey_mode) {
            // Modifier-only hotkeys (Ctrl+Shift, Alt+Shift) NEVER trigger on key-down,
            // preventing accidental toggling when pressing 3-key shortcuts (e.g. Ctrl+Shift+X).
            false
        } else {
            match state.config.hotkey_mode.as_str() {
                "AltZ" => alt && (vk == b'Z' as u16),
                "CtrlSpace" => ctrl && vk == VK_SPACE,
                "ShiftSpace" => shift && vk == VK_SPACE,
                "CapsLock" => vk == VK_CAPITAL,
                "WinSpace" => win && vk == VK_SPACE,
                other => check_custom_hotkey(other, ctrl, alt, shift, win, vk),
            }
        };

        if is_toggle {
            if state.tsf_registered {
                // In TSF mode, V/E toggling is locked to Windows language manager
                return CallNextHookEx(null_mut(), n_code, w_param, l_param);
            }

            let is_mod = matches!(
                vk,
                VK_LCONTROL | VK_RCONTROL | VK_CONTROL |
                VK_LSHIFT | VK_RSHIFT | VK_SHIFT |
                VK_LMENU | VK_RMENU | VK_MENU |
                VK_LWIN | VK_RWIN
            );
            // A held physical shortcut is one action, not a sequence of
            // toggles. Modifier hotkeys retain the native key events; other
            // shortcuts consume their matched down/repeat/up symmetrically.
            if vk >= 256
                || !claim_hotkey_press(&HOTKEY_PRESS_LATCH[vk as usize], !is_mod)
            {
                if is_mod {
                    return CallNextHookEx(null_mut(), n_code, w_param, l_param);
                }
                return 1;
            }

            if state.config.pause_auto_after_manual {
                let now_tick = get_tick_count_64();
                state.auto_pause_until_ms = now_tick + 5000;
            }

            if state.is_foreground_excluded {
                state.toggle_temporary_override();
                state.sync_mouse_hook();
            } else {
                state.toggle_language();
                // Never serialize JSON or touch disk from WH_KEYBOARD_LL.
                // Main window handles this after the hook returns; its timer
                // also retries if PostMessage cannot be delivered.
                crate::request_hotkey_mode_persist(state.tray_hwnd);
            }
            state.game_detector.reset();

            if state.config.notification_sound {
                play_notification_sound();
            }

            let tray_hwnd = state.tray_hwnd;
            let effective = state.effective_enabled();
            crate::tsf::sync_tsf_config_with_profile(
                &state.config,
                state.active_profile.as_ref(),
                effective,
            );
            drop(lock);

            // Notify tray window
            PostMessageW(tray_hwnd, WM_TRAYICON, 0, if effective { 1 } else { 0 });

            // Non-modifier trigger keys are consumed through their key-up.
            if !is_mod {
                return 1;
            }
            return CallNextHookEx(null_mut(), n_code, w_param, l_param);
        }
    }

    // When TSF mode is registered, Windows Language Switcher (Win + Space between VIE and ENG)
    // owns Vietnamese/English input completely. Never run WH_KEYBOARD_LL typing or AutoSwitch
    // fallback in TSF mode, otherwise switching Windows to ENG still types Vietnamese via SendInput.
    if state.tsf_registered {
        state.engine.reset();
        state.macro_buffer.clear();
        state.english_word_buffer.clear();
        return CallNextHookEx(null_mut(), n_code, w_param, l_param);
    }

    // When Vietnamese typing is off, handle English keystroke buffering for smart
    // AutoSwitch detection and macro expansion.
    if !state.effective_enabled() {
        if is_key_down {
            if vk == VK_BACK {
                // Ctrl+Backspace deletes a whole word in many editors; popping
                // just one buffered character would leave stale macro and
                // AutoSwitch context that no longer matches the target text.
                reconcile_english_backspace(
                    &mut state.english_word_buffer,
                    &mut state.english_word_valid,
                    macro_only_route(
                        vk,
                        state.ctrl_pressed,
                        state.alt_pressed,
                        state.win_pressed,
                        state.shift_pressed,
                    ),
                );
                if state.macro_only() {
                    return handle_macro_only(state, vk, scan_code, n_code, w_param, l_param);
                }
                return CallNextHookEx(null_mut(), n_code, w_param, l_param);
            }

            let ctrl_down = state.ctrl_pressed;
            let alt_down = state.alt_pressed;
            let win_down = state.win_pressed;

            if ctrl_down || alt_down || win_down || matches!(vk, VK_ESCAPE | 0x21..=0x28 | 0x2E) {
                state.english_word_buffer.clear();
                state.english_word_valid = false;
                if state.macro_only() {
                    return handle_macro_only(state, vk, scan_code, n_code, w_param, l_param);
                }
                return CallNextHookEx(null_mut(), n_code, w_param, l_param);
            }

            // Identifier separator guard (D6): '.', '_', '-', '/', '\', '@', etc. invalidate word buffer
            if is_identifier_separator(vk, state.shift_pressed) {
                state.english_word_buffer.clear();
                state.english_word_valid = false;
                state.engine.push_english_word_lookback("");
                if state.macro_only() {
                    return handle_macro_only(state, vk, scan_code, n_code, w_param, l_param);
                }
                return CallNextHookEx(null_mut(), n_code, w_param, l_param);
            }

            let input_char =
                vk_to_char_with_layout(vk, scan_code, state.shift_pressed, state.foreground_tid);
            let active_method = state
                .active_profile
                .as_ref()
                .and_then(|p| p.method)
                .unwrap_or(state.config.method);
            let is_vni_digit =
                matches!(active_method, 1 | 5) && (0x30..=0x39).contains(&vk) && !state.shift_pressed;

            if !is_vni_digit && (0x30..=0x39).contains(&vk) && !state.shift_pressed {
                // Digits after a space begin a new word (e.g. 5trawm -> 5trăm, D33); glued to letters, an identifier
                state.english_word_valid = state.english_word_buffer.is_empty() && state.english_word_valid;
                state.english_word_buffer.clear();
                if state.macro_only() {
                    return handle_macro_only(state, vk, scan_code, n_code, w_param, l_param);
                }
                return CallNextHookEx(null_mut(), n_code, w_param, l_param);
            }

            if input_char.is_ascii_alphabetic() || is_vni_digit {
                if state.english_word_valid {
                    if state.english_word_buffer.len() < 32 {
                        state.english_word_buffer.push(input_char);
                    } else {
                        state.english_word_buffer.clear();
                        state.english_word_valid = false;
                    }
                }
            } else if is_word_break_key(vk, state.shift_pressed) {
                let is_enter = vk == VK_RETURN;
                let break_char = if is_enter || vk == VK_TAB {
                    '\0'
                } else if input_char != '\0' {
                    input_char
                } else {
                    ' '
                };
                let now_tick = get_tick_count_64();
                let auto_switch_allowed = state.config.auto_switch_by_typing
                    && !state.is_foreground_excluded
                    && now_tick >= state.auto_pause_until_ms
                    && state.english_word_valid
                    && state.english_word_buffer.len() >= 2;

                if auto_switch_allowed {
                    let word = KeyText::from_str(&state.english_word_buffer);
                    // Detection is speculative. Restore the lookback history
                    // if Windows does not accept the complete transformation.
                    let old_lookback = state.engine.lookback.clone();
                    if let Some((bs, text)) =
                        state.engine.check_english_word_at_break(word.as_str(), break_char)
                    {
                        // Never queue the rewrite and send Enter/Tab separately:
                        // the native word break could precede a delayed macro.
                        // A checked single SendInput batch preserves ordering.
                        let trailing_key = match vk {
                            VK_RETURN | VK_TAB => Some(vk),
                            _ => None, // Space/punctuation is already in text.
                        };
                        if !crate::inject::send_atomic_word_break(
                            bs,
                            text.as_str(),
                            trailing_key,
                            state.injection_mode,
                        ) {
                            // Keep the native break and English mode unchanged.
                            // No tentative lookback result may survive rejection.
                            state.engine.lookback = old_lookback;
                            let _ = state.engine.take_auto_switch_request();
                            state.engine.reset_word();
                            state.english_word_buffer.clear();
                            state.english_word_valid = true;
                            drop(lock);
                            return CallNextHookEx(null_mut(), n_code, w_param, l_param);
                        }
                        // This request was already applied by the break-path
                        // transition; do not replay it on the next typed key.
                        let _ = state.engine.take_auto_switch_request();
                        state.toggle_language();
                        let effective = state.effective_enabled();
                        crate::tsf::sync_tsf_config_with_profile(
                            &state.config,
                            state.active_profile.as_ref(),
                            effective,
                        );
                        let tray_hwnd = state.tray_hwnd;
                        let play_sound = state.config.notification_sound;
                        state.english_word_buffer.clear();
                        state.english_word_valid = is_word_start_key(vk, state.shift_pressed);
                        drop(lock);
                        PostMessageW(tray_hwnd, WM_TRAYICON, 0, if effective { 1 } else { 0 });
                        if play_sound {
                            play_notification_sound();
                        }
                        return 1;
                    }
                }

                if vk == VK_SPACE && state.english_word_valid && !state.english_word_buffer.is_empty() {
                    let word = KeyText::from_str(&state.english_word_buffer);
                    state.engine.push_english_word_lookback(word.as_str());
                } else {
                    state.engine.push_english_word_lookback("");
                }
                state.english_word_buffer.clear();
                state.english_word_valid = is_word_start_key(vk, state.shift_pressed);
            } else {
                state.english_word_buffer.clear();
                state.english_word_valid = is_word_start_key(vk, state.shift_pressed);
            }

            if state.macro_only() {
                return handle_macro_only(state, vk, scan_code, n_code, w_param, l_param);
            }
        }
        return CallNextHookEx(null_mut(), n_code, w_param, l_param);
    }

    // If the foreground application is actively handled by the in-process TSF TIP,
    // yield typing keystrokes so the low-level hook never races with TSF.
    // If the application is NOT handled by TSF (e.g. console, games, non-TSF apps),
    // let the hook handle it seamlessly as fallback.
    let foreground_pid = state.foreground_pid;
    if state.tsf_registered && crate::tsf::is_tsf_active_for_pid(foreground_pid) {
        state.engine.reset();
        state.macro_buffer.clear();
        return CallNextHookEx(null_mut(), n_code, w_param, l_param);
    }

    // Automatic Game Mode Detection: when repeated movement patterns (Arrow keys, held WASD,
    // or rapid WASD strafing) are detected, switch mode to English [E] automatically.
    // Runs even if the initial W/A/S/D key entered the engine buffer, because holding W
    // first puts 'w' into the buffer before A/D/Space or auto-repeat fires.
    if is_key_down
        && state.config.auto_detect_game_mode
        && state.user_enabled
    {
        let now_ms = get_tick_count_64();
        if state.game_detector.record_key(vk, now_ms, &state.held_vks) {
            state.user_enabled = false;
            state.config.enabled = false;
            if let Some(proc) = &state.current_process {
                state.per_app_modes.insert(proc.to_lowercase(), false);
            }
            state.engine.reset();
            state.macro_buffer.clear();
            state.english_word_buffer.clear();

            let effective = state.effective_enabled();
            crate::tsf::sync_tsf_config_with_profile(
                &state.config,
                state.active_profile.as_ref(),
                effective,
            );

            let tray_hwnd = state.tray_hwnd;
            if !tray_hwnd.is_null() {
                unsafe {
                    PostMessageW(tray_hwnd, WM_TRAYICON, 0, 0);
                }
            }
            if state.config.notification_sound {
                play_notification_sound();
            }
            return CallNextHookEx(null_mut(), n_code, w_param, l_param);
        }
    }

    // Reset keys: Esc, Enter, Tab, Navigation (PageUp, PageDown, End, Home, Arrows), Delete
    if is_key_down && matches!(vk, VK_ESCAPE | VK_RETURN | VK_TAB | 0x21..=0x28 | 0x2E) {
        if matches!(vk, VK_RETURN | VK_TAB)
            && !state.ctrl_pressed
            && !state.alt_pressed
            && !state.win_pressed
            && !state.engine.is_empty()
        {
            let break_ch = if vk == VK_RETURN { '\n' } else { '\t' };
            let now_ms = get_tick_count_64();
            let (backspaces, text) = state.engine.process_key_with_time(break_ch, now_ms);
            let auto_switch_req = state.engine.take_auto_switch_request();
            state.macro_buffer.clear();
            if vk == VK_RETURN {
                state.game_detector.reset();
            }
            let admitted = if backspaces > 0 {
                if auto_switch_req == Some(false) && state.config.auto_switch_by_typing {
                    let replacement = text.as_str().strip_suffix(break_ch).unwrap_or(text.as_str());
                    crate::inject::send_atomic_word_break(
                        backspaces,
                        replacement,
                        Some(vk),
                        state.injection_mode,
                    )
                } else {
                    state.send_engine_output(backspaces, &text)
                }
            } else {
                true
            };
            if should_commit_auto_english_switch(
                auto_switch_req,
                state.config.auto_switch_by_typing,
                admitted,
            ) {
                state.toggle_language();
                let effective = state.effective_enabled();
                crate::tsf::sync_tsf_config_with_profile(
                    &state.config,
                    state.active_profile.as_ref(),
                    effective,
                );
                let tray_hwnd = state.tray_hwnd;
                let play_sound = state.config.notification_sound;
                PostMessageW(tray_hwnd, WM_TRAYICON, 0, if effective { 1 } else { 0 });
                if play_sound {
                    play_notification_sound();
                }
            }
            if backspaces > 0 && admitted {
                return 1;
            }
            state.engine.reset();
            return CallNextHookEx(null_mut(), n_code, w_param, l_param);
        }
        state.engine.reset();
        state.macro_buffer.clear();
        if vk == VK_RETURN {
            state.game_detector.reset();
        }
        return CallNextHookEx(null_mut(), n_code, w_param, l_param);
    }

    // Editor shortcuts such as Ctrl+Backspace delete whole words; Alt+Backspace
    // is Undo in some Windows controls. Never reinterpret these as an IME
    // single-character backspace or inject an extra replacement.
    if is_key_down
        && vk == VK_BACK
        && !should_process_vietnamese_backspace(
            state.ctrl_pressed, state.alt_pressed, state.win_pressed,
        )
    {
        state.engine.reset();
        state.macro_buffer.clear();
        return CallNextHookEx(null_mut(), n_code, w_param, l_param);
    }

    // Unmodified Backspace handling
    if is_key_down && vk == VK_BACK {
        let (backspaces, text) = state.engine.process_key('\x08');
        if backspaces == 1 && text.is_empty() {
            // Pass the physical Backspace straight through instead of swallowing
            // and re-injecting via SendInput, eliminating cursor jitter.
            drop(lock);
            return CallNextHookEx(null_mut(), n_code, w_param, l_param);
        }
        if backspaces > 0 || !text.is_empty() {
            if state.send_engine_output(backspaces, &text) {
                return 1;
            }
            // A saturated/unavailable queue cannot consume the physical
            // Backspace. Reset composition to avoid subsequent stale deletes.
            state.engine.reset_word();
            state.macro_buffer.clear();
        }
        drop(lock);
        return CallNextHookEx(null_mut(), n_code, w_param, l_param);
    }

    let win_down = state.win_pressed;
    let ctrl_down = state.ctrl_pressed;
    let alt_down = state.alt_pressed;

    // If Ctrl, Alt or Win is pressed, pass key through without processing Vietnamese
    if ctrl_down || alt_down || win_down {
        if is_key_down && vk < 256 {
            state.held_vks[vk as usize] = true;
        }
        state.engine.reset();
        state.macro_buffer.clear();
        return CallNextHookEx(null_mut(), n_code, w_param, l_param);
    }

    // Key auto-repeat: if this non-modifier key is already held down, pass repeated
    // WM_KEYDOWN events natively to Windows. This allows smooth continuous
    // movement in games (e.g. holding WASD to walk) and prevents repetitive accent loops.
    if is_key_down && vk != VK_BACK {
        let is_mod = matches!(
            vk,
            VK_LCONTROL | VK_RCONTROL | VK_CONTROL |
            VK_LSHIFT | VK_RSHIFT | VK_SHIFT |
            VK_LMENU | VK_RMENU | VK_MENU |
            VK_LWIN | VK_RWIN
        );
        if !is_mod
            && vk < 256
            && track_held_key_repeat(&mut state.held_vks, vk, is_vk_down(vk))
        {
            return CallNextHookEx(null_mut(), n_code, w_param, l_param);
        }
    }

    // Process alphanumeric/symbol key
    if is_key_down {
        let input_char =
            vk_to_char_with_layout(vk, scan_code, state.shift_pressed, state.foreground_tid);
        if input_char != '\0' {
            let now_ms = unsafe { GetTickCount64() };
            let (backspaces, text) = state.engine.process_key_with_time(input_char, now_ms);

            let auto_switch_req = state.engine.take_auto_switch_request();

            let mut char_buf = [0u8; 4];
            let char_str = input_char.encode_utf8(&mut char_buf);
            let is_plain_passthrough = backspaces == 0 && text.as_str() == char_str;

            // Treat AutoSwitch as a tentative engine request, not an
            // instruction to flip language before Windows accepts the rewrite.
            let requires_replacement =
                !is_plain_passthrough && (backspaces > 0 || !text.is_empty());
            let admitted = if requires_replacement {
                if auto_switch_req == Some(false) && state.config.auto_switch_by_typing {
                    // Language mode must not change on mere worker admission:
                    // a queued async rewrite could later fail or be canceled
                    // after focus switches. Require a complete synchronous
                    // SendInput transaction for this language transition.
                    crate::inject::send_atomic_word_break(
                        backspaces,
                        &text,
                        None,
                        state.injection_mode,
                    )
                } else {
                    state.send_engine_output(backspaces, &text)
                }
            } else {
                true
            };
            if !admitted {
                // The physical key still reaches Windows. Its original text,
                // not the speculative engine output, is authoritative.
                state.engine.reset();
                state.macro_buffer.clear();
                drop(lock);
                return CallNextHookEx(null_mut(), n_code, w_param, l_param);
            }

            if should_commit_auto_english_switch(
                auto_switch_req,
                state.config.auto_switch_by_typing,
                admitted,
            ) {
                state.toggle_language();
                let effective = state.effective_enabled();
                crate::tsf::sync_tsf_config_with_profile(
                    &state.config,
                    state.active_profile.as_ref(),
                    effective,
                );
                let tray_hwnd = state.tray_hwnd;
                let play_sound = state.config.notification_sound;
                PostMessageW(tray_hwnd, WM_TRAYICON, 0, if effective { 1 } else { 0 });
                if play_sound {
                    play_notification_sound();
                }
            }

            if requires_replacement {
                drop(lock);
                return 1;
            }
            if auto_switch_req.is_some() {
                drop(lock);
                return CallNextHookEx(null_mut(), n_code, w_param, l_param);
            }
        }
    }

    CallNextHookEx(null_mut(), n_code, w_param, l_param)
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
enum MacroOnlyRoute {
    NativeShortcut,
    Backspace,
    BreakKey,
    Navigation,
    Escape,
    Printable,
}

/// Handle OS/editor shortcuts before macro expansion or even one-character
/// backspace bookkeeping. Shift+Enter/Tab/Arrow are editing/selection commands,
/// not macro delimiters. Plain Shift+letters/punctuation remain printable.
fn macro_only_route(vk: u16, ctrl: bool, alt: bool, win: bool, shift: bool) -> MacroOnlyRoute {
    if ctrl
        || alt
        || win
        || (shift && matches!(vk, VK_RETURN | VK_TAB | VK_BACK | 0x25..=0x28))
    {
        MacroOnlyRoute::NativeShortcut
    } else {
        match vk {
            VK_BACK => MacroOnlyRoute::Backspace,
            VK_RETURN | VK_TAB => MacroOnlyRoute::BreakKey,
            0x25..=0x28 => MacroOnlyRoute::Navigation,
            VK_ESCAPE => MacroOnlyRoute::Escape,
            _ => MacroOnlyRoute::Printable,
        }
    }
}

/// Keep the English AutoSwitch buffer consistent with what an editor deletes.
/// Ctrl+Backspace is word deletion, not a one-character backspace.
fn reconcile_english_backspace(
    buffer: &mut String,
    valid: &mut bool,
    key_route: MacroOnlyRoute,
) {
    if key_route == MacroOnlyRoute::NativeShortcut {
        buffer.clear();
        *valid = false;
    } else {
        buffer.pop();
        if buffer.is_empty() {
            *valid = true;
        }
    }
}

/// Macro-only path used when Vietnamese typing is disabled but the user asked
/// for macros to keep working (English mode or an excluded app). Printable
/// keys are allowed to reach the target app; only the trigger is remembered and
/// replaced when a word break arrives.
unsafe fn handle_macro_only(
    state: &mut HookState,
    vk: u16,
    scan_code: u32,
    n_code: i32,
    w_param: WPARAM,
    l_param: LPARAM,
) -> LRESULT {
    let pass = || CallNextHookEx(null_mut(), n_code, w_param, l_param);

    let route = macro_only_route(
        vk,
        state.ctrl_pressed || is_vk_down(VK_CONTROL),
        state.alt_pressed || is_vk_down(VK_MENU),
        state.win_pressed || is_vk_down(VK_LWIN) || is_vk_down(VK_RWIN),
        state.shift_pressed,
    );
    match route {
        MacroOnlyRoute::NativeShortcut | MacroOnlyRoute::Escape => {
            // A shortcut may delete/select an entire word, switch tabs or
            // move the caret: discard all assumptions about the typed trigger.
            state.macro_buffer.clear();
            return pass();
        }
        MacroOnlyRoute::Backspace => {
            state.macro_buffer.pop();
            return pass();
        }
        MacroOnlyRoute::BreakKey => {
            // Macro text and Enter/Tab are an indivisible transaction.
            if expand_macro_only(state, None, Some(vk)) {
                return 1;
            }
            return pass();
        }
        MacroOnlyRoute::Navigation => {
            // Unmodified arrow navigation keeps its native semantics.
            let _ = expand_macro_only(state, None, None);
            return pass();
        }
        MacroOnlyRoute::Printable => {}
    }

    let c = vk_to_char_with_layout(vk, scan_code, state.shift_pressed, state.foreground_tid);
    if c == '\0' {
        state.macro_buffer.clear();
        return pass();
    }

    let is_word_break = c.is_whitespace() || (!c.is_alphanumeric() && c != '_');
    if is_word_break {
        // The delimiter belongs after the expansion, not before a delayed
        // job. A failed/oversized rewrite leaves native text intact.
        if expand_macro_only(state, Some(c), None) {
            return 1;
        }
    } else if state.macro_buffer.chars().count() < 64 {
        state.macro_buffer.push(c);
    } else {
        state.macro_buffer.clear();
    }

    pass()
}

/// Return macro replacement with the single delimiter that the hook will
/// suppress on successful injection. Enter and Tab are VK events, not text.
fn macro_output_with_delimiter(mut replacement: String, delimiter: Option<char>) -> String {
    if let Some(c) = delimiter {
        replacement.push(c);
    }
    replacement
}

/// Returns true only if the complete macro rewrite (including its break
/// character/key) was accepted. No delayed worker job is ever queued here:
/// after a native break is released there is no safe way to insert the macro
/// before it. Safe paced mode and very long macros keep the typed trigger.
fn expand_macro_only(
    state: &mut HookState,
    delimiter: Option<char>,
    break_vk: Option<u16>,
) -> bool {
    if state.macro_buffer.is_empty() {
        return false;
    }
    let trigger = state.macro_buffer.to_lowercase();
    let result = if let Some(replacement) = state.engine.macros.get(&trigger) {
        let backspaces = state.macro_buffer.chars().count();
        // The cached clipboard may contain megabytes of text. Preflight the
        // 32-scalar atomic budget without cloning it or waiting for the cache
        // mutex; rejected macros must keep the native trigger/break intact.
        if let Some(expanded) = crate::clipboard::expand_clipboard_bounded(
            &replacement,
            crate::inject::MAX_ATOMIC_WORD_BREAK_UTF8_BYTES,
        ) {
            let output = macro_output_with_delimiter(expanded.into_owned(), delimiter);
            crate::inject::send_atomic_word_break(backspaces, &output, break_vk, state.injection_mode)
        } else {
            false
        }
    } else {
        false
    };
    state.macro_buffer.clear();
    result
}

/// A physical key may represent a dead key or expand to multiple UTF-16 units
/// under the active HKL. Neither is safe to feed to the single-char Telex
/// composer. Let the OS handle those keys instead of inventing US punctuation.
fn translated_single_char(count: i32, chars: &[u16]) -> char {
    if count != 1 {
        return '\0';
    }
    chars
        .first()
        .and_then(|unit| char::from_u32(*unit as u32))
        .filter(|c| !c.is_control())
        .unwrap_or('\0')
}

fn vk_to_char_with_layout(vk: u16, scan_code: u32, shift: bool, foreground_tid: u32) -> char {
    unsafe {
        let tid = if foreground_tid != 0 {
            foreground_tid
        } else {
            let hwnd = GetForegroundWindow();
            if hwnd.is_null() {
                0
            } else {
                GetWindowThreadProcessId(hwnd, null_mut())
            }
        };
        if tid != 0 {
            let hkl = GetKeyboardLayout(tid);
            if !hkl.is_null() {
                // Fast path for standard US QWERTY (0x04090409) or VIE with US QWERTY (0x0409042A):
                // avoids MapVirtualKeyExW + ToUnicodeEx kernel transitions per keystroke.
                let hkl_val = hkl as usize;
                if hkl_val == 0x0409_0409 || hkl_val == 0x0409_042A {
                    return vk_to_char(vk, shift);
                }

                let mut key_state = [0u8; 256];
                if shift {
                    key_state[VK_SHIFT as usize] = 0x80;
                }
                let caps_lock = (GetKeyState(VK_CAPITAL as i32) & 0x0001) != 0;
                if caps_lock {
                    key_state[VK_CAPITAL as usize] = 0x01;
                }

                let scancode = if scan_code != 0 {
                    scan_code
                } else {
                    MapVirtualKeyExW(vk as u32, 0, hkl)
                };
                let mut out_chars = [0u16; 4];
                let res = ToUnicodeEx(
                    vk as u32,
                    scancode,
                    key_state.as_ptr(),
                    out_chars.as_mut_ptr(),
                    out_chars.len() as i32,
                    4, // TM_FLAG_DONT_UPDATE_STATE
                    hkl,
                );
                // A zero/dead-key/multi-character result is NOT an invitation
                // to fall back to a US layout: pass the native key unchanged.
                return translated_single_char(res, &out_chars);
            }
        }
    }

    vk_to_char(vk, shift)
}

fn vk_to_char(vk: u16, shift: bool) -> char {
    let caps_lock = unsafe { (GetKeyState(VK_CAPITAL as i32) & 0x0001) != 0 };
    let is_upper = shift ^ caps_lock;

    match vk {
        0x41..=0x5A => {
            let base = if is_upper { b'A' } else { b'a' };
            (base + (vk as u8 - 0x41)) as char
        }
        0x30..=0x39 => {
            if shift {
                match vk {
                    0x31 => '!',
                    0x32 => '@',
                    0x33 => '#',
                    0x34 => '$',
                    0x35 => '%',
                    0x36 => '^',
                    0x37 => '&',
                    0x38 => '*',
                    0x39 => '(',
                    0x30 => ')',
                    _ => '\0',
                }
            } else {
                (b'0' + (vk as u8 - 0x30)) as char
            }
        }
        0xBA => { if shift { ':' } else { ';' } }
        0xBB => { if shift { '+' } else { '=' } }
        0xBC => { if shift { '<' } else { ',' } }
        0xBD => { if shift { '_' } else { '-' } }
        0xBE => { if shift { '>' } else { '.' } }
        0xBF => { if shift { '?' } else { '/' } }
        0xC0 => { if shift { '~' } else { '`' } }
        0xDB => { if shift { '{' } else { '[' } }
        0xDC => { if shift { '|' } else { '\\' } }
        0xDD => { if shift { '}' } else { ']' } }
        0xDE => { if shift { '"' } else { '\'' } }
        VK_SPACE => ' ',
        _ => '\0',
    }
}

/// Only a bare Backspace is an editing key for VietFlow's composition
/// engine; system/editor modifier chords keep their native semantics.
fn should_process_vietnamese_backspace(ctrl: bool, alt: bool, win: bool) -> bool {
    !ctrl && !alt && !win
}

/// A speculative Vietnamese-to-English AutoSwitch is committed only after
/// the corresponding edit was fully accepted by synchronous SendInput, never
/// on a worker's mere promise to execute later.
fn should_commit_auto_english_switch(
    requested: Option<bool>,
    enabled: bool,
    output_admitted: bool,
) -> bool {
    enabled && output_admitted && requested == Some(false)
}

fn language_hotkey_allowed(locked: bool, excluded: bool, unlocked: bool) -> bool {
    !locked || (excluded && unlocked)
}

fn compact_eq_ignore_ascii_case(input: &str, expected: &str) -> bool {
    let mut chars = input.chars().filter(|c| !c.is_whitespace());
    for expected_char in expected.chars() {
        match chars.next() {
            Some(c) if c.eq_ignore_ascii_case(&expected_char) => {}
            _ => return false,
        }
    }
    chars.next().is_none()
}

#[inline]
pub fn is_modifier_only_hotkey(mode: &str) -> bool {
    let s = mode.strip_prefix("Custom:").unwrap_or(mode).trim();
    if compact_eq_ignore_ascii_case(s, "CtrlShift") || compact_eq_ignore_ascii_case(s, "AltShift") {
        return true;
    }
    let mut has_non_mod = false;
    let mut mod_count = 0;
    for part in s.split('+').map(|p| p.trim()) {
        if part.is_empty() {
            continue;
        }
        if part.eq_ignore_ascii_case("Ctrl")
            || part.eq_ignore_ascii_case("Control")
            || part.eq_ignore_ascii_case("Alt")
            || part.eq_ignore_ascii_case("Shift")
            || part.eq_ignore_ascii_case("Win")
            || part.eq_ignore_ascii_case("Windows")
        {
            mod_count += 1;
        } else {
            has_non_mod = true;
            break;
        }
    }
    !has_non_mod && mod_count >= 2
}

#[inline]
pub fn modifier_chord_matches_vk(mode: &str, vk: u16) -> bool {
    let s = mode.strip_prefix("Custom:").unwrap_or(mode).trim();
    if compact_eq_ignore_ascii_case(s, "CtrlShift") {
        matches!(
            vk,
            VK_LCONTROL | VK_RCONTROL | VK_CONTROL | VK_LSHIFT | VK_RSHIFT | VK_SHIFT
        )
    } else if compact_eq_ignore_ascii_case(s, "AltShift") {
        matches!(
            vk,
            VK_LMENU | VK_RMENU | VK_MENU | VK_LSHIFT | VK_RSHIFT | VK_SHIFT
        )
    } else {
        false
    }
}

#[inline]
pub fn is_modifier_chord_satisfied(
    mode: &str,
    ctrl: bool,
    alt: bool,
    shift: bool,
    win: bool,
) -> bool {
    let s = mode.strip_prefix("Custom:").unwrap_or(mode).trim();
    if compact_eq_ignore_ascii_case(s, "CtrlShift") {
        ctrl && shift && !alt && !win
    } else if compact_eq_ignore_ascii_case(s, "AltShift") {
        alt && shift && !ctrl && !win
    } else {
        false
    }
}

#[inline]
pub fn is_chord_active(mode: &str, ctrl: bool, alt: bool, shift: bool) -> bool {
    let s = mode.strip_prefix("Custom:").unwrap_or(mode).trim();
    if compact_eq_ignore_ascii_case(s, "AltShift") {
        alt || shift
    } else {
        ctrl || shift
    }
}

#[inline]
pub fn is_all_chord_released(mode: &str, ctrl: bool, alt: bool, shift: bool) -> bool {
    let s = mode.strip_prefix("Custom:").unwrap_or(mode).trim();
    if compact_eq_ignore_ascii_case(s, "AltShift") {
        !alt && !shift
    } else {
        !ctrl && !shift
    }
}

unsafe fn check_custom_hotkey(
    mode: &str,
    ctrl: bool,
    alt: bool,
    shift: bool,
    win: bool,
    vk: u16,
) -> bool {
    let s = mode.strip_prefix("Custom:").unwrap_or(mode).trim();
    if s.is_empty() {
        return false;
    }

    // Direct normalized preset checks without allocating a compacted String on
    // every keydown (this function runs in the low-level hook).
    if compact_eq_ignore_ascii_case(s, "CtrlShift") {
        return ((ctrl || is_vk_down(VK_CONTROL))
            && (vk == VK_LSHIFT || vk == VK_RSHIFT || vk == VK_SHIFT))
            || ((shift || is_vk_down(VK_SHIFT))
            && (vk == VK_LCONTROL || vk == VK_RCONTROL || vk == VK_CONTROL));
    }
    if compact_eq_ignore_ascii_case(s, "AltZ") {
        return (alt || is_vk_down(VK_MENU)) && (vk == b'Z' as u16);
    }
    if compact_eq_ignore_ascii_case(s, "CtrlSpace") {
        return (ctrl || is_vk_down(VK_CONTROL)) && vk == VK_SPACE;
    }
    if compact_eq_ignore_ascii_case(s, "ShiftSpace") {
        return (shift || is_vk_down(VK_SHIFT)) && vk == VK_SPACE;
    }
    if compact_eq_ignore_ascii_case(s, "AltShift") {
        return ((alt || is_vk_down(VK_MENU))
            && (vk == VK_LSHIFT || vk == VK_RSHIFT || vk == VK_SHIFT))
            || ((shift || is_vk_down(VK_SHIFT))
            && (vk == VK_LMENU || vk == VK_RMENU || vk == VK_MENU));
    }
    if compact_eq_ignore_ascii_case(s, "CapsLock") || compact_eq_ignore_ascii_case(s, "Caps") {
        return vk == VK_CAPITAL;
    }
    if compact_eq_ignore_ascii_case(s, "WinSpace") {
        return (win || is_vk_down(VK_LWIN) || is_vk_down(VK_RWIN)) && vk == VK_SPACE;
    }

    let mut req_ctrl = false;
    let mut req_alt = false;
    let mut req_shift = false;
    let mut req_win = false;
    let mut target_key = "";

    for part in s.split('+').map(|p| p.trim()) {
        if part.eq_ignore_ascii_case("Ctrl") || part.eq_ignore_ascii_case("Control") {
            req_ctrl = true;
        } else if part.eq_ignore_ascii_case("Alt") {
            req_alt = true;
        } else if part.eq_ignore_ascii_case("Shift") {
            req_shift = true;
        } else if part.eq_ignore_ascii_case("Win") || part.eq_ignore_ascii_case("Windows") {
            req_win = true;
        } else {
            target_key = part;
        }
    }

    if req_ctrl != ctrl || req_alt != alt || req_shift != shift || req_win != win {
        return false;
    }

    if target_key.is_empty() {
        // Pure modifier combo: trigger only when one of the required modifiers is pressed
        if req_ctrl && (vk == VK_LCONTROL || vk == VK_RCONTROL || vk == VK_CONTROL) {
            return true;
        }
        if req_shift && (vk == VK_LSHIFT || vk == VK_RSHIFT || vk == VK_SHIFT) {
            return true;
        }
        if req_alt && (vk == VK_LMENU || vk == VK_RMENU || vk == VK_MENU) {
            return true;
        }
        if req_win && (vk == VK_LWIN || vk == VK_RWIN) {
            return true;
        }
        return false;
    }

    match target_key.to_ascii_uppercase().as_str() {
        "SPACE" => vk == VK_SPACE,
        "CAPSLOCK" | "CAPS" => vk == VK_CAPITAL,
        "TAB" => vk == VK_TAB,
        "TILDE" | "`" | "~" => vk == 0xC0,
        "ESCAPE" | "ESC" => vk == VK_ESCAPE,
        f if f.starts_with('F') && f.len() >= 2 => {
            if let Ok(num) = f[1..].parse::<u16>() {
                if (1..=12).contains(&num) {
                    vk == (VK_F1 + num - 1)
                } else {
                    false
                }
            } else {
                false
            }
        }
        k if k.len() == 1 => {
            let ch = k.as_bytes()[0];
            if ch.is_ascii_alphanumeric() {
                vk == ch.to_ascii_uppercase() as u16
            } else {
                false
            }
        }
        _ => false,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn notification_requests_are_bounded_and_nonblocking() {
        // Stress many hotkey requests without spawning a worker or touching audio.
        let (tx, rx) = mpsc::sync_channel::<()>(1);
        for _ in 0..10_000 {
            queue_notification(&tx);
        }
        assert_eq!(rx.try_recv(), Ok(()));
        assert!(rx.try_recv().is_err());
        queue_notification(&tx);
        assert_eq!(rx.try_recv(), Ok(()));
    }

    #[test]
    fn embedded_notification_is_clean_pcm_wav() {
        assert_eq!(&NOTIFICATION_SOUND[0..4], b"RIFF");
        assert_eq!(&NOTIFICATION_SOUND[8..12], b"WAVE");
        let format = u16::from_le_bytes([NOTIFICATION_SOUND[20], NOTIFICATION_SOUND[21]]);
        assert_eq!(format, 0x0001, "expected uncompressed 16-bit PCM");
        let sample_rate = u32::from_le_bytes([
            NOTIFICATION_SOUND[24],
            NOTIFICATION_SOUND[25],
            NOTIFICATION_SOUND[26],
            NOTIFICATION_SOUND[27],
        ]);
        assert_eq!(sample_rate, 48000, "expected 48kHz native mixer sample rate");
        assert!(
            NOTIFICATION_SOUND.len() < 16000,
            "keep the notification chime short"
        );
    }

    fn hook_state(excluded: bool, manual_override: bool, user_enabled: bool) -> HookState {
        HookState {
            engine: VietFlowEngine::default(),
            config: AppConfig::default(),
            user_enabled,
            ctrl_pressed: false,
            shift_pressed: false,
            alt_pressed: false,
            win_pressed: false,
            last_foreground: std::ptr::null_mut(),
            is_foreground_excluded: excluded,
            manual_override,
            override_process: None,
            last_game_process: None,
            current_process: None,
            per_app_modes: HashMap::new(),
            override_unlocked: false,
            non_us_layout: false,
            non_unicode_window: false,
            active_profile: None,
            injection_mode: 0,
            macro_buffer: String::new(),
            english_word_buffer: String::new(),
            english_word_valid: true,
            auto_pause_until_ms: 0,
            tray_hwnd: std::ptr::null_mut(),
            hook_handle: std::ptr::null_mut(),
            mouse_hook_handle: std::ptr::null_mut(),
            win_event_hook: std::ptr::null_mut(),
            focus_event_hook: std::ptr::null_mut(),
            tsf_registered: false,
            held_vks: [false; 256],
            foreground_pid: 0,
            foreground_tid: 0,
            game_detector: GameDetectionTracker::new(),
            modifier_chord_armed: false,
            modifier_chord_dirtied: false,
            modifier_chord_triggered: false,
        }
    }

    #[test]
    fn manual_override_allows_typing_in_excluded_app() {
        assert!(!hook_state(true, false, true).effective_enabled());
        assert!(hook_state(true, true, true).effective_enabled());
        assert!(hook_state(true, true, false).effective_enabled());
        assert!(hook_state(false, false, true).effective_enabled());
        assert!(!hook_state(false, false, false).effective_enabled());
    }

    #[test]
    fn non_unicode_window_can_disable_typing() {
        let mut state = hook_state(false, false, true);
        state.non_unicode_window = true;
        assert!(!state.effective_enabled());
        state.config.disable_on_non_unicode_window = false;
        assert!(state.effective_enabled());
    }

    #[test]
    fn legacy_clipboard_mode_migrates_to_auto() {
        let mut state = hook_state(false, false, true);
        state.config.injection_mode = 3;
        state.apply_runtime_profile();
        assert_eq!(state.injection_mode, 0);

        state.config.injection_mode = 4;
        state.apply_runtime_profile();
        assert_eq!(state.injection_mode, 4);
    }

    #[test]
    fn editor_modifier_backspace_is_never_ime_backspace() {
        assert!(should_process_vietnamese_backspace(false, false, false));
        for (ctrl, alt, win) in [
            (true, false, false),
            (false, true, false),
            (false, false, true),
            (true, true, false),
            (true, false, true),
            (false, true, true),
            (true, true, true),
        ] {
            assert!(
                !should_process_vietnamese_backspace(ctrl, alt, win),
                "modified Backspace must reach the editor, not the IME"
            );
        }
    }

    #[test]
    fn vietnamese_to_english_switch_never_queues_paced_or_oversized_rewrite() {
        for mode in [3u8, 4u8] {
            assert!(
                !crate::inject::send_atomic_word_break(1, "english", None, mode),
                "paced injection cannot authorize a language switch"
            );
        }
        assert!(
            !crate::inject::send_atomic_word_break(4097, "english", None, 0),
            "oversized replacement cannot authorize a language switch"
        );
        assert!(
            !crate::inject::send_atomic_word_break(0, &"e".repeat(33), None, 0),
            "oversized text cannot authorize a language switch"
        );
    }

    #[test]
    fn auto_english_switch_needs_actual_rewrite_acceptance() {
        assert!(should_commit_auto_english_switch(Some(false), true, true));
        assert!(!should_commit_auto_english_switch(Some(false), true, false));
        assert!(!should_commit_auto_english_switch(Some(false), false, true));
        assert!(!should_commit_auto_english_switch(Some(true), true, true));
        assert!(!should_commit_auto_english_switch(None, true, true));
        // When a physical key is preserved due to SendInput failure, the
        // language must remain Vietnamese on the next keystroke.
    }

    #[test]
    fn consumed_hotkey_only_triggers_once_per_physical_press() {
        let latch = AtomicU8::new(HOTKEY_IDLE);
        assert!(claim_hotkey_press(&latch, true));
        assert!(repeated_hotkey_is_consumed(&latch));
        for _ in 0..8 {
            assert!(!claim_hotkey_press(&latch, true),
                    "autorepeat may not toggle language twice");
        }
        assert!(release_hotkey_press(&latch),
                "consumed key-up must not leak to text editor");
        assert!(!repeated_hotkey_is_consumed(&latch));
        assert!(!release_hotkey_press(&latch), "extra key-up passes natively");
        assert!(claim_hotkey_press(&latch, true),
                "a fresh press after key-up must toggle normally");
    }

    #[test]
    fn modifier_hotkey_repeat_keeps_native_keyup() {
        let latch = AtomicU8::new(HOTKEY_IDLE);
        assert!(claim_hotkey_press(&latch, false));
        assert!(!repeated_hotkey_is_consumed(&latch));
        assert!(!claim_hotkey_press(&latch, false));
        assert!(!release_hotkey_press(&latch),
                "modifier key-up must reach Windows");
        assert!(claim_hotkey_press(&latch, false));
    }

    #[test]
    fn hotkey_release_without_state_lock_rearms_next_shortcut() {
        let space = AtomicU8::new(HOTKEY_IDLE);
        let z = AtomicU8::new(HOTKEY_IDLE);
        assert!(claim_hotkey_press(&space, true));
        assert!(claim_hotkey_press(&z, true));
        // A real keyboard hook releases before locking STATE, so an E2E lock
        // collision cannot keep the next Ctrl+Space press disarmed.
        assert!(release_hotkey_press(&space));
        assert!(claim_hotkey_press(&space, true));
        assert!(!claim_hotkey_press(&z, true),
                "different held hotkeys do not share a latch");
        assert!(release_hotkey_press(&z));
        assert!(release_hotkey_press(&space));
    }

    #[test]
    fn language_hotkey_needs_unlock_inside_excluded_app() {
        assert!(!language_hotkey_allowed(true, true, false));
        assert!(language_hotkey_allowed(true, true, true));
        assert!(language_hotkey_allowed(false, true, false));
        assert!(!language_hotkey_allowed(true, false, true));
    }

    #[test]
    fn temporary_override_survives_shell_focus_but_not_another_app() {
        let mut state = hook_state(true, false, false);
        state.last_game_process = Some("game.exe".to_string());
        assert!(state.toggle_temporary_override());
        assert!(state.effective_enabled());

        state.update_override_for_foreground(Some("explorer.exe"), false, true);
        assert!(state.manual_override);
        assert!(state.last_game_process.is_some());

        state.update_override_for_foreground(Some("game.exe"), true, false);
        assert!(state.manual_override);

        state.update_override_for_foreground(Some("chrome.exe"), false, false);
        assert!(!state.manual_override);
        assert!(state.override_process.is_none());
        assert!(state.last_game_process.is_none());
        assert!(!state.override_unlocked);
    }

    #[test]
    fn temporary_override_works_for_last_excluded_app() {
        let mut state = hook_state(true, false, true);
        state.last_game_process = Some("game.exe".to_string());
        assert!(state.toggle_temporary_override());
        assert!(state.manual_override);
        assert!(state.override_unlocked);
        assert_eq!(state.override_process.as_deref(), Some("game.exe"));
        assert!(state.effective_enabled());

        assert!(state.toggle_temporary_override());
        assert!(!state.manual_override);
        assert!(state.override_unlocked);
        assert!(!state.effective_enabled());

        // Once unlocked, V/E can turn the temporary mode back on.
        assert!(state.toggle_temporary_override());
        assert!(state.manual_override);
        assert!(state.effective_enabled());

        let mut normal = hook_state(false, false, true);
        normal.toggle_language();
        assert!(!normal.user_enabled);
        normal.toggle_language();
        assert!(normal.user_enabled);
    }

    #[test]
    fn hotkey_lock_can_be_disabled_per_configuration() {
        let mut state = hook_state(true, false, true);
        assert!(state.hotkeys_locked());
        state.config.lock_hotkeys_in_excluded_apps = false;
        assert!(!state.hotkeys_locked());
        assert!(!hook_state(false, false, true).hotkeys_locked());
    }

    #[test]
    fn test_remember_per_app_mode() {
        let mut state = hook_state(false, false, true);
        state.config.remember_per_app_mode = true;

        // Start in code.exe
        state.current_process = Some("Code.exe".to_string());
        state.per_app_modes.insert("code.exe".to_string(), true);
        assert!(state.user_enabled);

        // Toggle to English in code.exe
        state.toggle_language();
        assert!(!state.user_enabled);
        assert_eq!(state.per_app_modes.get("code.exe"), Some(&false));

        // Switch to chrome.exe (user enables Vietnamese)
        state.current_process = Some("chrome.exe".to_string());
        state.per_app_modes.insert("chrome.exe".to_string(), true);
        state.user_enabled = true;

        // Switch back to code.exe -> restored to English
        let code_key = "code.exe";
        if let Some(&saved) = state.per_app_modes.get(code_key) {
            state.user_enabled = saved;
        }
        assert!(!state.user_enabled);

        // Switch back to chrome.exe -> restored to Vietnamese
        let chrome_key = "chrome.exe";
        if let Some(&saved) = state.per_app_modes.get(chrome_key) {
            state.user_enabled = saved;
        }
        assert!(state.user_enabled);
    }

    #[test]
    fn macros_are_macro_only_when_typing_is_disabled() {
        let mut state = hook_state(true, false, true);
        state.config.enable_macro = true;
        assert!(!state.macros_allowed());
        assert!(!state.macro_only());

        state.config.allow_macro_when_disabled = true;
        assert!(state.macros_allowed());
        assert!(state.macro_only());

        state.active_profile = Some(AppProfile {
            allow_macro: Some(false),
            ..Default::default()
        });
        assert!(!state.macros_allowed());
        assert!(!state.macro_only());
    }

    #[test]
    fn profile_can_force_macros_on_outside_excluded_apps() {
        let mut state = hook_state(false, false, true);
        state.config.enable_macro = true;
        state.active_profile = Some(AppProfile {
            allow_macro: Some(true),
            ..Default::default()
        });
        assert!(state.macros_allowed());
        assert!(!state.macro_only());
    }

    #[test]
    fn matches_configurable_hotkeys() {
        unsafe {
            assert!(check_custom_hotkey(
                "Ctrl + Shift + F5",
                true,
                false,
                true,
                false,
                0x74
            ));
            assert!(!check_custom_hotkey(
                "Ctrl + Shift + F5",
                true,
                false,
                false,
                false,
                0x74
            ));
            assert!(check_custom_hotkey(
                "Ctrl + Shift + F9",
                true,
                false,
                true,
                false,
                0x78
            ));
            assert!(check_custom_hotkey(
                "Alt + Z",
                false,
                true,
                false,
                false,
                0x5A
            ));
        }
    }

    #[test]
    fn test_unmodified_keystroke_is_plain_passthrough() {
        let mut engine = VietFlowEngine::default();
        for &c in &['a', 's', 'd', 't', 'o', 'n'] {
            let (backspaces, text) = engine.process_key_with_time(c, 100);
            let mut char_buf = [0u8; 4];
            let char_str = c.encode_utf8(&mut char_buf);
            assert_eq!(backspaces, 0);
            assert_eq!(text.as_str(), char_str, "Keystroke '{c}' must match itself for native passthrough");
            engine.reset();
        }

        // When a transformation occurs (e.g. 'a' + 'a' -> 'â'), it is not a plain passthrough
        let _ = engine.process_key_with_time('a', 100);
        let (backspaces, text) = engine.process_key_with_time('a', 120);
        assert_eq!(backspaces, 1);
        assert_eq!(text.as_str(), "â");
    }

    #[test]
    fn test_typing_word_then_space() {
        let mut engine = vietflow_core::VietFlowEngine::default();
        for c in "tieng".chars() {
            let (bk, out) = engine.process_key_with_time(c, 0);
            println!("{}: bk={}, out='{}'", c, bk, out.as_str());
        }
        let (bk, out) = engine.process_key_with_time('s', 0);
        println!("s: bk={}, out='{}'", bk, out.as_str());
        let (bk, out) = engine.process_key_with_time(' ', 0);
        println!("Space: bk={}, out='{}'", bk, out.as_str());
        assert_eq!(bk, 0);
        assert_eq!(out.as_str(), " ");
    }

    #[test]
    fn test_backspace_after_space_does_not_explode_word() {
        let mut engine = vietflow_core::VietFlowEngine::default();
        for c in "tiengs".chars() {
            engine.process_key_with_time(c, 0);
        }
        let (bk, out) = engine.process_key_with_time(' ', 0);
        assert_eq!(bk, 0);
        assert_eq!(out.as_str(), " ");

        // Backspace after space passes through natively (0 synthetic backspaces) while reopening
        // the previous syllable ("tiếng" / "tíeng") so subsequent tone edits apply seamlessly.
        let (bk_bs, out_bs) = engine.process_key_with_time('\x08', 0);
        assert_eq!(bk_bs, 0);
        assert_eq!(out_bs.as_str(), "");

        let (bk_tone, out_tone) = engine.process_key_with_time('f', 0);
        assert!(bk_tone > 0);
        assert!(!out_tone.is_empty());
    }

    #[test]
    fn ctrl_backspace_clears_english_lookback_instead_of_popping_one_char() {
        let mut buffer = String::from("abc");
        let mut valid = true;
        reconcile_english_backspace(
            &mut buffer,
            &mut valid,
            macro_only_route(VK_BACK, true, false, false, false),
        );
        assert!(buffer.is_empty());
        assert!(!valid, "editor word deletion invalidates AutoSwitch guess");

        buffer.push_str("def");
        reconcile_english_backspace(
            &mut buffer,
            &mut valid,
            macro_only_route(VK_BACK, false, false, false, false),
        );
        assert_eq!(buffer, "de");
        assert!(!valid);
        buffer.clear();
        buffer.push('a');
        reconcile_english_backspace(&mut buffer, &mut valid, MacroOnlyRoute::Backspace);
        assert_eq!(buffer, "");
        assert!(valid, "ordinary one-letter Backspace resets word boundary");
    }

    #[test]
    fn macro_only_shortcuts_never_trigger_expansion_or_backspace_pop() {
        for vk in [VK_RETURN, VK_TAB, VK_BACK, 0x25, 0x26, 0x27, 0x28, b'A' as u16] {
            for (ctrl, alt, win) in [(true, false, false), (false, true, false), (false, false, true)] {
                assert_eq!(
                    macro_only_route(vk, ctrl, alt, win, false),
                    MacroOnlyRoute::NativeShortcut,
                    "modified VK {vk} must retain editor/Windows shortcut semantics"
                );
            }
        }
        for vk in [VK_RETURN, VK_TAB, VK_BACK, 0x25, 0x28] {
            assert_eq!(
                macro_only_route(vk, false, false, false, true),
                MacroOnlyRoute::NativeShortcut,
                "Shift navigation/line-break must remain native"
            );
        }
        assert_eq!(
            macro_only_route(VK_BACK, false, false, false, false),
            MacroOnlyRoute::Backspace
        );
        assert_eq!(
            macro_only_route(VK_RETURN, false, false, false, false),
            MacroOnlyRoute::BreakKey
        );
        assert_eq!(
            macro_only_route(VK_TAB, false, false, false, false),
            MacroOnlyRoute::BreakKey
        );
        assert_eq!(
            macro_only_route(0x25, false, false, false, false),
            MacroOnlyRoute::Navigation
        );
        assert_eq!(
            macro_only_route(VK_ESCAPE, false, false, false, false),
            MacroOnlyRoute::Escape
        );
        assert_eq!(
            macro_only_route(b'A' as u16, false, false, false, true),
            MacroOnlyRoute::Printable
        );
        assert_eq!(
            macro_only_route(VK_OEM_PERIOD, false, false, false, true),
            MacroOnlyRoute::Printable
        );
    }

    #[test]
    fn macro_only_break_output_never_doubles_separator() {
        let word = String::from("Ti\u{1EBF}ng Vi\u{1EC7}t");
        assert_eq!(
            macro_output_with_delimiter(word.clone(), Some(' ')),
            "Ti\u{1EBF}ng Vi\u{1EC7}t "
        );
        assert_eq!(
            macro_output_with_delimiter(word.clone(), Some('!')),
            "Ti\u{1EBF}ng Vi\u{1EC7}t!"
        );
        // Enter/Tab/arrow are physical keys; do not turn them into extra text.
        assert_eq!(macro_output_with_delimiter(word.clone(), None), word);
    }

    #[test]
    fn layout_translation_passes_dead_keys_and_multi_unit_results_natively() {
        assert_eq!(translated_single_char(1, &[b'a' as u16]), 'a');
        assert_eq!(translated_single_char(1, &[0x00E9]), '\u{e9}');
        assert_eq!(translated_single_char(0, &[0]), '\0');
        assert_eq!(translated_single_char(-1, &[b'^' as u16]), '\0');
        assert_eq!(translated_single_char(2, &[b'a' as u16, b'e' as u16]), '\0');
        assert_eq!(translated_single_char(2, &[0xD83D, 0xDE00]), '\0');
        assert_eq!(translated_single_char(1, &[0xD83D]), '\0');
        assert_eq!(translated_single_char(1, &[0x000A]), '\0');
        assert_eq!(translated_single_char(1, &[]), '\0');
    }

    #[test]
    fn test_held_key_repeat_detection() {
        let mut held = [false; 256];

        // Independent simultaneous WASD keys must not overwrite one another.
        for vk in [0x57, 0x41, 0x53, 0x44] {
            assert!(!track_held_key_repeat(&mut held, vk, true));
        }
        for vk in [0x44, 0x53, 0x41, 0x57] {
            assert!(track_held_key_repeat(&mut held, vk, true));
        }

        // Releasing A leaves W/S/D marked held. A new press is not a repeat.
        held[0x41] = false;
        assert!(!track_held_key_repeat(&mut held, 0x41, true));
        assert!(held[0x57] && held[0x53] && held[0x44]);

        // A lost physical key-up can be recovered from the actual key state.
        assert!(!track_held_key_repeat(&mut held, 0x57, false));
        assert!(track_held_key_repeat(&mut held, 0x57, true));

        // Out-of-range virtual keys must never index or corrupt the array.
        let previous = held;
        assert!(!track_held_key_repeat(&mut held, 256, true));
        assert!(!track_held_key_repeat(&mut held, u16::MAX, false));
        assert_eq!(held, previous);
    }

    #[test]
    fn test_game_detection_tracker() {
        let mut tracker = GameDetectionTracker::new();
        let mut held = [false; 256];

        // 1. Normal typing: 's', 'a', 'o'
        assert!(!tracker.record_key(0x53, 100, &held)); // 'S'
        assert!(!tracker.record_key(0x41, 200, &held)); // 'A'
        assert!(!tracker.record_key(0x4F, 300, &held)); // 'O'
        tracker.reset();

        // 2. Typing "đây" (d, d, a, a, y) must NEVER trigger game mode!
        assert!(!tracker.record_key(0x44, 1000, &held)); // 'D'
        assert!(!tracker.record_key(0x44, 1080, &held)); // 'D'
        assert!(!tracker.record_key(0x41, 1160, &held)); // 'A'
        assert!(!tracker.record_key(0x41, 1240, &held)); // 'A' -> "ddaa" must NOT trigger!
        assert!(!tracker.record_key(0x59, 1320, &held)); // 'Y'
        tracker.reset();

        // 3. Common Vietnamese syllables with WASD keys (daws, saws, ada, dad) must NEVER trigger
        assert!(!tracker.record_key(0x44, 2000, &held)); // 'D'
        assert!(!tracker.record_key(0x41, 2100, &held)); // 'A'
        assert!(!tracker.record_key(0x44, 2200, &held)); // 'D' -> "dad" must NOT trigger!
        tracker.reset();

        assert!(!tracker.record_key(0x53, 3000, &held)); // 'S'
        assert!(!tracker.record_key(0x57, 3100, &held)); // 'W'
        assert!(!tracker.record_key(0x53, 3200, &held)); // 'S' -> "sws" must NOT trigger!
        tracker.reset();

        // 4. Arrow keys pattern: Left -> Up -> Right
        assert!(!tracker.record_key(0x25, 4000, &held));
        assert!(!tracker.record_key(0x26, 4200, &held));
        assert!(tracker.record_key(0x27, 4400, &held));  // triggers arrow sequence!
        tracker.reset();

        // 5. Movement Chording: holding 'W' for >= 250ms while pressing 'A' or Space or Shift
        held[0x57] = true; // W is held
        tracker.key_down_time[0x57] = 5000;
        // Pressing 'A' while 'W' has been held down for 300ms
        assert!(tracker.record_key(0x41, 5300, &held)); // triggers chording detection!
        tracker.reset();
        held = [false; 256];

        // Pressing 'Space' while 'W' has been held down for 300ms
        held[0x57] = true;
        tracker.key_down_time[0x57] = 6000;
        assert!(tracker.record_key(VK_SPACE, 6300, &held)); // triggers chording jump!
        tracker.reset();
        held = [false; 256];

        // 6. Sustained single-key hold auto-repeat on 'W' >= 350ms
        held[0x57] = true;
        tracker.key_down_time[0x57] = 7000;
        assert!(!tracker.record_key(0x57, 7200, &held)); // too short (200ms)
        assert!(tracker.record_key(0x57, 7380, &held)); // >= 350ms auto-repeat triggers!
        tracker.reset();
        held = [false; 256];

        // 7. Rapid A-D-A-D strafe within 1000ms triggers, while Vietnamese "đá" (ddas) & "đắt" (ddaws) do NOT
        assert!(!tracker.record_key(0x44, 8000, &held)); // 'D'
        assert!(!tracker.record_key(0x44, 8070, &held)); // 'D'
        assert!(!tracker.record_key(0x41, 8140, &held)); // 'A'
        assert!(!tracker.record_key(0x53, 8210, &held)); // 'S' -> "ddas" must NOT trigger
        tracker.reset();

        assert!(!tracker.record_key(0x44, 8500, &held)); // 'D'
        assert!(!tracker.record_key(0x44, 8560, &held)); // 'D'
        assert!(!tracker.record_key(0x41, 8620, &held)); // 'A'
        assert!(!tracker.record_key(0x57, 8680, &held)); // 'W'
        assert!(!tracker.record_key(0x53, 8740, &held)); // 'S' -> "ddaws" must NOT trigger
        tracker.reset();

        assert!(!tracker.record_key(0x41, 9000, &held)); // 'A'
        assert!(!tracker.record_key(0x44, 9120, &held)); // 'D'
        assert!(!tracker.record_key(0x41, 9240, &held)); // 'A'
        assert!(tracker.record_key(0x44, 9360, &held));  // 'D' -> A-D-A-D strafe triggers!
        tracker.reset();

        // 8. 5-key WASD sequence without 'dd' prefix triggers
        assert!(!tracker.record_key(0x57, 10000, &held)); // 'W'
        assert!(!tracker.record_key(0x41, 10100, &held)); // 'A'
        assert!(!tracker.record_key(0x53, 10200, &held)); // 'S'
        assert!(!tracker.record_key(0x44, 10300, &held)); // 'D'
        assert!(tracker.record_key(0x57, 10400, &held));  // 'W' -> WASDW triggers!
    }

    #[test]
    fn test_modifier_only_hotkey_rules() {
        assert!(is_modifier_only_hotkey("CtrlShift"));
        assert!(is_modifier_only_hotkey("AltShift"));
        assert!(is_modifier_only_hotkey("Ctrl + Shift"));
        assert!(is_modifier_only_hotkey("Alt + Shift"));
        assert!(!is_modifier_only_hotkey("AltZ"));
        assert!(!is_modifier_only_hotkey("Alt + Z"));
        assert!(!is_modifier_only_hotkey("CtrlSpace"));
        assert!(!is_modifier_only_hotkey("ShiftSpace"));
        assert!(!is_modifier_only_hotkey("CapsLock"));
        assert!(!is_modifier_only_hotkey("WinSpace"));
        assert!(!is_modifier_only_hotkey("Ctrl + Shift + F5"));

        // Chord VK matches
        assert!(modifier_chord_matches_vk("CtrlShift", VK_LCONTROL));
        assert!(modifier_chord_matches_vk("CtrlShift", VK_RSHIFT));
        assert!(!modifier_chord_matches_vk("CtrlShift", 0x58)); // 'X' is NOT in CtrlShift chord
        assert!(!modifier_chord_matches_vk("CtrlShift", VK_LMENU)); // Alt is NOT in CtrlShift chord

        // Chord satisfaction
        assert!(is_modifier_chord_satisfied("CtrlShift", true, false, true, false));
        assert!(!is_modifier_chord_satisfied("CtrlShift", true, true, true, false)); // Alt also pressed -> false
        assert!(!is_modifier_chord_satisfied("CtrlShift", true, false, false, false)); // Only Ctrl -> false

        // Chord active & all released
        assert!(is_chord_active("CtrlShift", true, false, false));
        assert!(is_chord_active("CtrlShift", false, false, true));
        assert!(!is_chord_active("CtrlShift", false, false, false));
        assert!(is_all_chord_released("CtrlShift", false, false, false));
        assert!(!is_all_chord_released("CtrlShift", true, false, false));
        assert!(!is_all_chord_released("CtrlShift", false, false, true));

        assert!(is_chord_active("AltShift", false, true, false));
        assert!(is_chord_active("AltShift", false, false, true));
        assert!(!is_chord_active("AltShift", false, false, false));
        assert!(is_all_chord_released("AltShift", false, false, false));
        assert!(!is_all_chord_released("AltShift", false, true, false));
        assert!(!is_all_chord_released("AltShift", false, false, true));
    }
}
