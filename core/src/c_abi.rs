// VietFlow Core - C-ABI Interface for FFI (Linux Fcitx5 / Windows Native / C++)
// Licensed under GNU General Public License v3.0 (GPLv3)

use crate::engine::VietFlowEngine;
use crate::english::default_english_keywords;
use crate::models::{CharsetId, ImeAction, InputMethod};
use std::ffi::c_void;
use std::sync::OnceLock;

static DEFAULT_KEYWORDS_TEXT: OnceLock<String> = OnceLock::new();

/// Newline-separated default English keyword list (UTF-8). The settings UI
/// can fetch it for the keyword editor without duplicating the list in C++.
///
/// # Safety
/// Caller must ensure `out` (if non-null) points to at least `out_cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn vf_english_keywords(out: *mut u8, out_cap: usize) -> usize {
    let text = DEFAULT_KEYWORDS_TEXT.get_or_init(|| {
        let mut s = default_english_keywords().join("\n");
        s.push('\n');
        s
    });
    let bytes = text.as_bytes();

    if !out.is_null() && out_cap >= bytes.len() {
        std::ptr::copy_nonoverlapping(bytes.as_ptr(), out, bytes.len());
    }

    bytes.len()
}

#[no_mangle]
pub extern "C" fn vf_engine_create() -> *mut c_void {
    let engine = Box::new(VietFlowEngine::default());
    Box::into_raw(engine) as *mut c_void
}

/// Destroy an engine instance created via `vf_engine_create`.
///
/// # Safety
/// `engine` must be a valid pointer returned by `vf_engine_create` or null.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_destroy(engine: *mut c_void) {
    if !engine.is_null() {
        drop(Box::from_raw(engine as *mut VietFlowEngine));
    }
}

/// Reset the engine word buffer and state.
///
/// # Safety
/// `engine` must be a valid engine pointer or null.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_reset(engine: *mut c_void) {
    if let Some(engine) = (engine as *mut VietFlowEngine).as_mut() {
        engine.reset();
    }
}

/// Reset only the active syllable buffer while preserving line word-history and AutoSwitch lookback.
///
/// # Safety
/// `engine` must be a valid engine pointer or null.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_reset_word(engine: *mut c_void) {
    if let Some(engine) = (engine as *mut VietFlowEngine).as_mut() {
        engine.reset_word();
    }
}

/// Returns true when the engine holds committed word history or a reopened syllable on the current line.
///
/// # Safety
/// `engine` must be a valid engine pointer or null.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_has_word_history(engine: *const c_void) -> bool {
    match (engine as *const VietFlowEngine).as_ref() {
        Some(engine) => engine.has_word_history(),
        None => false,
    }
}

/// Records an external break character (such as a space typed while IME preedit was idle).
///
/// # Safety
/// `engine` must be a valid engine pointer or null.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_notify_external_break(engine: *mut c_void, break_char: u32) {
    if let Some(engine) = (engine as *mut VietFlowEngine).as_mut() {
        if let Some(c) = char::from_u32(break_char) {
            engine.record_external_break(c);
        } else {
            engine.reset();
        }
    }
}

/// Notifies the engine of a Backspace handled while no IME composition is open.
/// Returns `0` when the native Backspace can pass through directly, or `1` when
/// an earlier vowel changed (populating `out_expected_before` and `out_updated_after`).
///
/// # Safety
/// `engine` must be valid; output slots if non-null must point to writable `VfOwnedUtf8`.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_notify_external_backspace_owned(
    engine: *mut c_void,
    out_expected_before: *mut VfOwnedUtf8,
    out_updated_after: *mut VfOwnedUtf8,
) -> u8 {
    if !out_expected_before.is_null() {
        *out_expected_before = VfOwnedUtf8 {
            data: std::ptr::null_mut(),
            len: 0,
        };
    }
    if !out_updated_after.is_null() {
        *out_updated_after = VfOwnedUtf8 {
            data: std::ptr::null_mut(),
            len: 0,
        };
    }
    let Some(engine) = (engine as *mut VietFlowEngine).as_mut() else {
        return 0;
    };
    if let Some((before, after)) = engine.notify_external_backspace() {
        if !out_expected_before.is_null() {
            let _ = write_owned_utf8(before.as_str().to_owned(), out_expected_before);
        }
        if !out_updated_after.is_null() {
            let _ = write_owned_utf8(after.as_str().to_owned(), out_updated_after);
        }
        1
    } else {
        0
    }
}

/// Takes any syllable preedit reopened by Backspace across a word break so an IME
/// host (e.g. Windows TSF) can reconvert those committed characters into a live composition.
///
/// # Safety
/// `engine` must be valid; `result` must point to a writable `VfOwnedUtf8`.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_take_reopened_preedit_owned(
    engine: *mut c_void,
    result: *mut VfOwnedUtf8,
) -> bool {
    if result.is_null() {
        return false;
    }
    *result = VfOwnedUtf8 {
        data: std::ptr::null_mut(),
        len: 0,
    };
    let Some(engine) = (engine as *mut VietFlowEngine).as_mut() else {
        return false;
    };
    let preedit = engine.take_reopened_preedit();
    if preedit.is_empty() {
        return false;
    }
    write_owned_utf8(preedit.as_str().to_owned(), result)
}

/// Configure the input method (0: Telex, 1: VNI, 2: VIQR, 3: Simple, 4: Simple 2, 5: Hybrid).
///
/// # Safety
/// `engine` must be a valid engine pointer or null.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_set_method(engine: *mut c_void, method: u8) {
    if let Some(engine) = (engine as *mut VietFlowEngine).as_mut() {
        let new_method = match method {
            0 => InputMethod::Telex,
            1 => InputMethod::Vni,
            2 => InputMethod::Viqr,
            3 => InputMethod::SimpleTelex,
            4 => InputMethod::TelexSimple2,
            5 => InputMethod::TelexVni,
            _ => InputMethod::Telex,
        };
        if engine.options.method != new_method {
            engine.options.method = new_method;
            engine.reset();
        }
    }
}

/// Configure the output charset (0: Unicode, 1: Composite, 2: TCVN3, 3: VNI Windows, 4: VIQR).
///
/// # Safety
/// `engine` must be a valid engine pointer or null.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_set_charset(engine: *mut c_void, charset: u8) {
    if let Some(engine) = (engine as *mut VietFlowEngine).as_mut() {
        let new_charset = match charset {
            0 => CharsetId::Unicode,
            1 => CharsetId::UnicodeComposite,
            2 => CharsetId::Tcvn3,
            3 => CharsetId::VniWindows,
            4 => CharsetId::Viqr,
            _ => CharsetId::Unicode,
        };
        if engine.charset != new_charset {
            engine.charset = new_charset;
            engine.reset();
        }
    }
}

/// Enable or disable spell-checking rules.
///
/// # Safety
/// `engine` must be a valid engine pointer or null.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_set_spell_check(engine: *mut c_void, enabled: bool) {
    if let Some(engine) = (engine as *mut VietFlowEngine).as_mut() {
        if engine.options.spell_check != enabled {
            engine.options.spell_check = enabled;
            engine.reset();
        }
    }
}

/// Enable or disable modern orthography tone placement.
///
/// # Safety
/// `engine` must be a valid engine pointer or null.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_set_modern_style(engine: *mut c_void, enabled: bool) {
    if let Some(engine) = (engine as *mut VietFlowEngine).as_mut() {
        if engine.options.modern_style != enabled {
            engine.options.modern_style = enabled;
            engine.reset();
        }
    }
}

/// Enable or disable auto-restoration of non-Vietnamese syllables.
///
/// # Safety
/// `engine` must be a valid engine pointer or null.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_set_auto_restore(engine: *mut c_void, enabled: bool) {
    if let Some(engine) = (engine as *mut VietFlowEngine).as_mut() {
        if engine.options.auto_non_vn_restore != enabled {
            engine.options.auto_non_vn_restore = enabled;
            engine.reset();
        }
    }
}

/// Legacy borrowed output: report full required byte length through out_len.
/// A null pointer or zero capacity is a size query; mutating operations are
/// NOT retry-safe. Insufficient capacity returns false without writing ANY
/// bytes; success writes exactly required bytes without a NUL terminator.
/// Prefer owned-output variants for mutating methods with variable-size text.
unsafe fn copy_utf8_to_buffer(
    text: &str,
    out_utf8: *mut u8,
    max_out_len: usize,
    out_len: *mut usize,
) -> bool {
    let bytes = text.as_bytes();
    let required = bytes.len();
    if !out_len.is_null() {
        *out_len = required;
    }
    if out_utf8.is_null() || max_out_len == 0 {
        return true;
    }
    if max_out_len < required {
        return false;
    }
    if required != 0 {
        std::ptr::copy_nonoverlapping(bytes.as_ptr(), out_utf8, required);
    }
    true
}

/// Owned UTF-8 result. Caller must release the exact pointer+length by calling
/// vf_owned_utf8_free exactly once. Empty output is a null pointer, len 0.
#[repr(C)]
pub struct VfOwnedUtf8 {
    pub data: *mut u8,
    pub len: usize,
}

unsafe fn write_owned_utf8(text: String, result: *mut VfOwnedUtf8) -> bool {
    if result.is_null() {
        return false;
    }
    if text.is_empty() {
        *result = VfOwnedUtf8 {
            data: std::ptr::null_mut(),
            len: 0,
        };
        return true;
    }
    let boxed = text.into_bytes().into_boxed_slice();
    let len = boxed.len();
    *result = VfOwnedUtf8 {
        data: Box::into_raw(boxed) as *mut u8,
        len,
    };
    true
}

/// # Safety
/// The value must come unchanged from a successful owned-result call and must
/// never be freed twice.
#[no_mangle]
pub unsafe extern "C" fn vf_owned_utf8_free(value: VfOwnedUtf8) {
    if !value.data.is_null() {
        let slice = std::ptr::slice_from_raw_parts_mut(value.data, value.len);
        drop(Box::from_raw(slice));
    }
}

/// Process one key exactly once, returning complete UTF-8 without truncation.
///
/// # Safety
/// `engine` must point to a live VietFlow engine owned by the caller and must
/// not be concurrently accessed or destroyed. `result` must be a valid writable
/// `VfOwnedUtf8` slot, disjoint from the engine and all other outputs; free any
/// previously owned `result.data` before reusing it. If non-null,
/// `out_backspaces` must point to a separate writable `usize`.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_process_key_owned(
    engine: *mut c_void,
    ch: u32,
    result: *mut VfOwnedUtf8,
    out_backspaces: *mut usize,
) -> bool {
    if result.is_null() {
        return false;
    }
    *result = VfOwnedUtf8 {
        data: std::ptr::null_mut(),
        len: 0,
    };
    let Some(engine) = (engine as *mut VietFlowEngine).as_mut() else {
        return false;
    };
    let Some(c) = char::from_u32(ch) else {
        return false;
    };
    let (backspaces, text) = engine.process_key(c);
    if !out_backspaces.is_null() {
        *out_backspaces = backspaces;
    }
    write_owned_utf8(text.as_str().to_owned(), result)
}

/// Read the complete UTF-8 preedit without truncation.
///
/// # Safety
/// `engine` must refer to a live VietFlow engine and must not be concurrently
/// mutated or destroyed. `result` must be a valid writable `VfOwnedUtf8` slot,
/// disjoint from the engine; release any prior owned result before reuse.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_get_preedit_owned(
    engine: *mut c_void,
    result: *mut VfOwnedUtf8,
) -> bool {
    if result.is_null() {
        return false;
    }
    *result = VfOwnedUtf8 {
        data: std::ptr::null_mut(),
        len: 0,
    };
    let Some(engine) = (engine as *mut VietFlowEngine).as_ref() else {
        return false;
    };
    write_owned_utf8(engine.current_preedit_text(), result)
}

/// Finalize composition once and return its complete UTF-8 output.
///
/// # Safety
/// `engine` must refer to a live VietFlow engine with exclusive mutable access
/// for this call. `result` must point to a writable `VfOwnedUtf8` slot that
/// does not alias the engine; release any prior owned result before reuse.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_finish_on_break_owned(
    engine: *mut c_void,
    break_char: u32,
    result: *mut VfOwnedUtf8,
) -> bool {
    if result.is_null() {
        return false;
    }
    *result = VfOwnedUtf8 {
        data: std::ptr::null_mut(),
        len: 0,
    };
    let Some(engine) = (engine as *mut VietFlowEngine).as_mut() else {
        return false;
    };
    let c = char::from_u32(break_char).unwrap_or(' ');
    write_owned_utf8(engine.finish_composition_on_break(c), result)
}

/// Process one Backspace and return the complete updated UTF-8 preedit.
///
/// # Safety
/// `engine` must refer to a live VietFlow engine with exclusive mutable access
/// for this call. `result` must point to a writable `VfOwnedUtf8` slot that
/// does not alias the engine; release any prior owned result before reuse.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_process_backspace_owned(
    engine: *mut c_void,
    result: *mut VfOwnedUtf8,
) -> bool {
    if result.is_null() {
        return false;
    }
    *result = VfOwnedUtf8 {
        data: std::ptr::null_mut(),
        len: 0,
    };
    let Some(engine) = (engine as *mut VietFlowEngine).as_mut() else {
        return false;
    };
    let _ = engine.process_key('\x08');
    write_owned_utf8(engine.current_preedit_text(), result)
}

/// Output is UTF-8 encoded into `out_utf8`.
/// Returns true if a key was processed, writes output byte length to `out_len`
/// and number of backspaces to `out_backspaces`.
///
/// # Safety
/// `engine` must be a valid engine pointer. Output buffers and pointers must be valid if non-null.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_process_key(
    engine: *mut c_void,
    ch: u32,
    out_utf8: *mut u8,
    max_out_len: usize,
    out_len: *mut usize,
    out_backspaces: *mut usize,
) -> bool {
    let engine = match (engine as *mut VietFlowEngine).as_mut() {
        Some(e) => e,
        None => return false,
    };

    let c = match char::from_u32(ch) {
        Some(c) => c,
        None => return false,
    };

    let (backspaces, text) = engine.process_key(c);

    if !out_backspaces.is_null() {
        *out_backspaces = backspaces;
    }

    copy_utf8_to_buffer(&text, out_utf8, max_out_len, out_len)
}

/// Returns the current preedit text for in-line IME composition.
///
/// # Safety
/// `engine` must be a valid engine pointer. `out_utf8` and `out_len` must be valid pointers if non-null.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_get_preedit(
    engine: *mut c_void,
    out_utf8: *mut u8,
    max_out_len: usize,
    out_len: *mut usize,
) -> bool {
    let engine = match (engine as *mut VietFlowEngine).as_mut() {
        Some(e) => e,
        None => return false,
    };

    let text = engine.current_preedit_text();
    copy_utf8_to_buffer(&text, out_utf8, max_out_len, out_len)
}

/// Finalizes composition on a word break delimiter (Space, punctuation, Enter).
///
/// # Safety
/// `engine` must be a valid engine pointer. `out_utf8` and `out_len` must be valid pointers if non-null.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_finish_on_break(
    engine: *mut c_void,
    break_char: u32,
    out_utf8: *mut u8,
    max_out_len: usize,
    out_len: *mut usize,
) -> bool {
    let engine = match (engine as *mut VietFlowEngine).as_mut() {
        Some(e) => e,
        None => return false,
    };

    let c = char::from_u32(break_char).unwrap_or(' ');
    let text = engine.finish_composition_on_break(c);
    copy_utf8_to_buffer(&text, out_utf8, max_out_len, out_len)
}

/// Process backspace in composition mode and return the updated preedit string.
///
/// # Safety
/// `engine` must be a valid engine pointer. `out_utf8` and `out_len` must be valid pointers if non-null.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_process_backspace(
    engine: *mut c_void,
    out_utf8: *mut u8,
    max_out_len: usize,
    out_len: *mut usize,
) -> bool {
    let engine = match (engine as *mut VietFlowEngine).as_mut() {
        Some(e) => e,
        None => return false,
    };

    let _ = engine.process_key('\x08');
    let text = engine.current_preedit_text();
    copy_utf8_to_buffer(&text, out_utf8, max_out_len, out_len)
}

/// Sets whether free marking is enabled in the engine.
///
/// # Safety
/// `engine` must be a valid pointer to `VietFlowEngine` if non-null.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_set_free_marking(engine: *mut c_void, enabled: bool) {
    if let Some(engine) = (engine as *mut VietFlowEngine).as_mut() {
        if engine.options.free_marking != enabled {
            engine.options.free_marking = enabled;
            engine.reset();
        }
    }
}

/// Sets whether macro expansion is enabled in the engine.
///
/// # Safety
/// `engine` must be a valid pointer to `VietFlowEngine` if non-null.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_set_enable_macro(engine: *mut c_void, enabled: bool) {
    if let Some(engine) = (engine as *mut VietFlowEngine).as_mut() {
        engine.options.enable_macro = enabled;
    }
}

/// Sets whether automatic English/Vietnamese switching by typing is enabled.
///
/// # Safety
/// `engine` must be a valid pointer to `VietFlowEngine` if non-null.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_set_auto_switch_by_typing(engine: *mut c_void, enabled: bool) {
    if let Some(engine) = (engine as *mut VietFlowEngine).as_mut() {
        engine.options.auto_switch_by_typing = enabled;
    }
}

/// Returns true when the engine has no active syllable composition.
///
/// # Safety
/// `engine` must be a valid engine pointer or null.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_is_empty(engine: *const c_void) -> bool {
    match (engine as *const VietFlowEngine).as_ref() {
        Some(engine) => engine.is_empty(),
        None => true,
    }
}

/// Pops any pending AutoSwitch mode transition (-1: none, 0: English, 1: Vietnamese).
///
/// # Safety
/// `engine` must be a valid engine pointer or null.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_take_auto_switch_request(engine: *mut c_void) -> i8 {
    let Some(engine) = (engine as *mut VietFlowEngine).as_mut() else {
        return -1;
    };
    match engine.take_auto_switch_request() {
        Some(true) => 1,
        Some(false) => 0,
        None => -1,
    }
}

/// Records an English word in the AutoSwitch lookback buffer while in English mode.
///
/// # Safety
/// `engine` must be a valid engine pointer or null; `word_utf8` must be readable for `len` bytes when non-null.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_push_english_word_lookback(
    engine: *mut c_void,
    word_utf8: *const u8,
    len: usize,
) {
    let Some(engine) = (engine as *mut VietFlowEngine).as_mut() else {
        return;
    };
    if word_utf8.is_null() || len == 0 {
        engine.push_english_word_lookback("");
        return;
    }
    let slice = std::slice::from_raw_parts(word_utf8, len);
    if let Ok(word) = std::str::from_utf8(slice) {
        engine.push_english_word_lookback(word);
    }
}

/// Evaluates a raw word typed in English mode at word break.
/// Returns true if the word is Vietnamese and sets `result` + `out_backspaces`.
///
/// # Safety
/// `engine` must be valid; `raw_word_utf8` must be readable for `raw_word_len` bytes; `result` must be writable.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_check_english_word_at_break_owned(
    engine: *mut c_void,
    raw_word_utf8: *const u8,
    raw_word_len: usize,
    break_char: u32,
    result: *mut VfOwnedUtf8,
    out_backspaces: *mut usize,
) -> bool {
    if !result.is_null() {
        *result = VfOwnedUtf8 {
            data: std::ptr::null_mut(),
            len: 0,
        };
    }
    if !out_backspaces.is_null() {
        *out_backspaces = 0;
    }
    let Some(engine) = (engine as *mut VietFlowEngine).as_mut() else {
        return false;
    };
    if raw_word_utf8.is_null() || raw_word_len == 0 || result.is_null() {
        return false;
    }
    let slice = std::slice::from_raw_parts(raw_word_utf8, raw_word_len);
    let Ok(raw_word) = std::str::from_utf8(slice) else {
        return false;
    };
    let br = if break_char == 0 {
        '\0'
    } else if let Some(c) = char::from_u32(break_char) {
        c
    } else {
        return false;
    };
    let Some((backspaces, text)) = engine.check_english_word_at_break(raw_word, br) else {
        return false;
    };
    if !write_owned_utf8(text.as_str().to_owned(), result) {
        return false;
    }
    if !out_backspaces.is_null() {
        *out_backspaces = backspaces;
    }
    true
}

/// Unified single-pass IME key handler for preedit hosts (Linux Fcitx5, Windows TSF).
/// Returns a `VfImeAction` code (`0..=3`) and writes any preedit/commit UTF-8 into `result`.
///
/// # Safety
/// `engine` must refer to a live VietFlow engine with exclusive mutable access.
/// `result` must point to a writable `VfOwnedUtf8` slot disjoint from `engine`.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_process_ime_key_owned(
    engine: *mut c_void,
    ch: u32,
    now_ms: u64,
    result: *mut VfOwnedUtf8,
) -> u8 {
    if !result.is_null() {
        *result = VfOwnedUtf8 {
            data: std::ptr::null_mut(),
            len: 0,
        };
    } else {
        return ImeAction::PassThrough as u8;
    }
    let Some(engine) = (engine as *mut VietFlowEngine).as_mut() else {
        return ImeAction::PassThrough as u8;
    };
    let Some(c) = char::from_u32(ch) else {
        return ImeAction::PassThrough as u8;
    };
    let (action, text) = engine.process_ime_key(c, now_ms);
    if !text.is_empty() {
        let _ = write_owned_utf8(text.as_str().to_owned(), result);
    }
    action as u8
}

/// Sets whether second-letter Shift-sticking correction (`VIệt` -> `Việt`) is enabled.
///
/// # Safety
/// `engine` must be a valid engine pointer or null.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_set_fix_shift_lag(engine: *mut c_void, enabled: bool) {
    if let Some(engine) = (engine as *mut VietFlowEngine).as_mut() {
        engine.options.fix_shift_lag = enabled;
    }
}

/// Sets the idle composition auto-reset timeout in milliseconds (`0` disables timeout).
///
/// # Safety
/// `engine` must be a valid engine pointer or null.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_set_typing_timeout_ms(engine: *mut c_void, timeout_ms: u64) {
    if let Some(engine) = (engine as *mut VietFlowEngine).as_mut() {
        engine.options.typing_timeout_ms = timeout_ms;
    }
}

/// Sets whether the host supports deleting previously committed words (e.g. Wayland SurroundingText).
///
/// # Safety
/// `engine` must be a valid engine pointer or null.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_set_can_rewrite_previous_word(
    engine: *mut c_void,
    enabled: bool,
) {
    if let Some(engine) = (engine as *mut VietFlowEngine).as_mut() {
        engine.options.can_rewrite_previous_word = enabled;
    }
}

/// Clears all entries in the engine's macro table.
///
/// # Safety
/// `engine` must be a valid engine pointer or null.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_clear_macros(engine: *mut c_void) {
    if let Some(engine) = (engine as *mut VietFlowEngine).as_mut() {
        engine.macros.clear();
    }
}

/// Inserts or updates one UTF-8 macro trigger -> replacement entry.
///
/// # Safety
/// `engine` must be a valid engine pointer or null. UTF-8 pointers must be valid for their lengths.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_add_macro(
    engine: *mut c_void,
    trigger_utf8: *const u8,
    trigger_len: usize,
    replacement_utf8: *const u8,
    replacement_len: usize,
) {
    let Some(engine) = (engine as *mut VietFlowEngine).as_mut() else {
        return;
    };
    if trigger_utf8.is_null() || trigger_len == 0 || (replacement_utf8.is_null() && replacement_len > 0) {
        return;
    }
    let Ok(trigger) = std::str::from_utf8(std::slice::from_raw_parts(trigger_utf8, trigger_len)) else {
        return;
    };
    let replacement = if replacement_len == 0 {
        ""
    } else {
        match std::str::from_utf8(std::slice::from_raw_parts(replacement_utf8, replacement_len)) {
            Ok(s) => s,
            Err(_) => return,
        }
    };
    engine.macros.insert(trigger, replacement);
}

/// Sets foreign initial consonant letters (e.g. `"fjwz"`).
///
/// # Safety
/// `engine` must be a valid engine pointer or null. `chars_utf8` must be valid for `len` bytes if `len > 0`.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_set_foreign_initials(
    engine: *mut c_void,
    chars_utf8: *const u8,
    len: usize,
) {
    let Some(engine) = (engine as *mut VietFlowEngine).as_mut() else {
        return;
    };
    if len == 0 {
        engine.options.foreign_initials.clear();
        return;
    }
    if chars_utf8.is_null() {
        return;
    }
    if let Ok(s) = std::str::from_utf8(std::slice::from_raw_parts(chars_utf8, len)) {
        engine.options.foreign_initials = s
            .chars()
            .filter(|c| c.is_ascii_alphabetic())
            .map(|c| c.to_ascii_lowercase())
            .collect();
    }
}

unsafe fn parse_newline_keywords(data: *const u8, len: usize) -> Option<Vec<String>> {
    if len == 0 {
        return Some(Vec::new());
    }
    if data.is_null() {
        return None;
    }
    let s = std::str::from_utf8(std::slice::from_raw_parts(data, len)).ok()?;
    let mut words: Vec<String> = s
        .lines()
        .map(str::trim)
        .filter(|w| !w.is_empty())
        .map(|w| w.to_ascii_lowercase())
        .collect();
    words.sort();
    words.dedup();
    Some(words)
}

/// Replaces custom English keywords from a newline-separated UTF-8 list.
///
/// # Safety
/// `engine` must be a valid engine pointer or null. `newline_sep_utf8` must be valid for `len` bytes if `len > 0`.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_set_custom_english_keywords(
    engine: *mut c_void,
    newline_sep_utf8: *const u8,
    len: usize,
) {
    let Some(engine) = (engine as *mut VietFlowEngine).as_mut() else {
        return;
    };
    if let Some(words) = parse_newline_keywords(newline_sep_utf8, len) {
        engine.options.custom_english_keywords = words;
    }
}

/// Replaces removed default English keywords from a newline-separated UTF-8 list.
///
/// # Safety
/// `engine` must be a valid engine pointer or null. `newline_sep_utf8` must be valid for `len` bytes if `len > 0`.
#[no_mangle]
pub unsafe extern "C" fn vf_engine_set_removed_english_keywords(
    engine: *mut c_void,
    newline_sep_utf8: *const u8,
    len: usize,
) {
    let Some(engine) = (engine as *mut VietFlowEngine).as_mut() else {
        return;
    };
    if let Some(words) = parse_newline_keywords(newline_sep_utf8, len) {
        engine.options.removed_english_keywords = words;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_copy_utf8_to_buffer_boundaries() {
        let sample = "vi?t??";
        let required = sample.len();
        for cap in 0..=(required + 2) {
            let mut buf = [0xa5u8; 64];
            let mut out_len = usize::MAX;
            let ok = unsafe { copy_utf8_to_buffer(sample, buf.as_mut_ptr(), cap, &mut out_len) };
            assert_eq!(out_len, required);
            if cap == 0 {
                assert!(ok, "zero capacity is a size query");
                assert!(buf.iter().all(|b| *b == 0xa5));
            } else if cap < required {
                assert!(!ok, "insufficient capacity must fail");
                assert!(buf.iter().all(|b| *b == 0xa5), "no partial bytes");
            } else {
                assert!(ok);
                assert_eq!(&buf[..required], sample.as_bytes());
                assert!(buf[required..].iter().all(|b| *b == 0xa5));
            }
        }
        let mut query_size = 0usize;
        assert!(unsafe { copy_utf8_to_buffer(sample, std::ptr::null_mut(), 8, &mut query_size) });
        assert_eq!(query_size, required);
    }

    #[test]
    fn test_owned_utf8_large_supplementary_payload_and_empty() {
        let text = "Ti?ng Vi?t ????".repeat(2048);
        let mut owned = VfOwnedUtf8 {
            data: std::ptr::null_mut(),
            len: 0,
        };
        assert!(unsafe { write_owned_utf8(text.clone(), &mut owned) });
        assert_eq!(owned.len, text.len());
        assert!(!owned.data.is_null());
        let restored = unsafe {
            std::str::from_utf8(std::slice::from_raw_parts(owned.data, owned.len)).unwrap()
        };
        assert_eq!(restored, text);
        unsafe { vf_owned_utf8_free(owned) };

        let mut empty = VfOwnedUtf8 {
            data: std::ptr::null_mut(),
            len: 0,
        };
        assert!(unsafe { write_owned_utf8(String::new(), &mut empty) });
        assert!(empty.data.is_null());
        assert_eq!(empty.len, 0);
        unsafe { vf_owned_utf8_free(empty) };
    }

    #[test]
    fn test_owned_mutating_api_single_pass_and_fail_closed() {
        unsafe {
            let engine = vf_engine_create();
            assert!(!engine.is_null());
            let mut data = VfOwnedUtf8 {
                data: std::ptr::null_mut(),
                len: 0,
            };
            let mut backspaces = usize::MAX;
            assert!(vf_engine_process_key_owned(
                engine,
                'a' as u32,
                &mut data,
                &mut backspaces
            ));
            if data.len > 0 {
                assert!(!data.data.is_null());
                assert!(
                    std::str::from_utf8(std::slice::from_raw_parts(data.data, data.len)).is_ok()
                );
            } else {
                assert!(data.data.is_null());
            }
            vf_owned_utf8_free(data);

            let mut preedit = VfOwnedUtf8 {
                data: std::ptr::null_mut(),
                len: 0,
            };
            assert!(vf_engine_get_preedit_owned(engine, &mut preedit));
            assert_eq!(
                std::str::from_utf8(std::slice::from_raw_parts(preedit.data, preedit.len)).unwrap(),
                "a"
            );
            vf_owned_utf8_free(preedit);

            let mut rejected = VfOwnedUtf8 {
                data: std::ptr::null_mut(),
                len: 0,
            };
            assert!(!vf_engine_process_key_owned(
                engine,
                0x110000,
                &mut rejected,
                &mut backspaces
            ));
            assert!(rejected.data.is_null());

            let mut after_rejection = VfOwnedUtf8 {
                data: std::ptr::null_mut(),
                len: 0,
            };
            assert!(vf_engine_get_preedit_owned(engine, &mut after_rejection));
            assert_eq!(
                std::str::from_utf8(std::slice::from_raw_parts(
                    after_rejection.data,
                    after_rejection.len
                ))
                .unwrap(),
                "a"
            );
            vf_owned_utf8_free(after_rejection);

            let mut after_backspace = VfOwnedUtf8 {
                data: std::ptr::null_mut(),
                len: 0,
            };
            assert!(vf_engine_process_backspace_owned(
                engine,
                &mut after_backspace
            ));
            vf_owned_utf8_free(after_backspace);

            let mut finalized = VfOwnedUtf8 {
                data: std::ptr::null_mut(),
                len: 0,
            };
            assert!(vf_engine_finish_on_break_owned(
                engine,
                ' ' as u32,
                &mut finalized
            ));
            vf_owned_utf8_free(finalized);
            vf_engine_destroy(engine);
        }
    }

    #[test]
    fn test_owned_ffi_preserves_long_macro_expansion_after_single_finalize() {
        unsafe {
            let engine = vf_engine_create();
            assert!(!engine.is_null());
            let expansion = "Vi?t Nam ???? ".repeat(600);
            let typed = &mut *(engine as *mut VietFlowEngine);
            typed.options.enable_macro = true;
            typed.macros.clear();
            typed.macros.insert("vf", &expansion);

            for c in ['v', 'f'] {
                let mut output = VfOwnedUtf8 {
                    data: std::ptr::null_mut(),
                    len: 0,
                };
                let mut backspaces = 0;
                assert!(vf_engine_process_key_owned(
                    engine,
                    c as u32,
                    &mut output,
                    &mut backspaces
                ));
                vf_owned_utf8_free(output);
            }

            let mut output = VfOwnedUtf8 {
                data: std::ptr::null_mut(),
                len: 0,
            };
            assert!(vf_engine_finish_on_break_owned(
                engine,
                ' ' as u32,
                &mut output
            ));
            assert_eq!(output.len, expansion.len());
            assert!(!output.data.is_null());
            let actual =
                std::str::from_utf8(std::slice::from_raw_parts(output.data, output.len)).unwrap();
            assert_eq!(actual, expansion);
            vf_owned_utf8_free(output);
            vf_engine_destroy(engine);
        }
    }

    #[test]
    fn borrowed_ffi_all_output_paths_are_complete_or_write_nothing() {
        // Each mutating FFI invocation uses a fresh engine because querying
        // required size is deliberately NOT a retry of a consumed keystroke.
        // Canary bytes protect both zero-capacity and undersized buffers.
        fn verify_caps(
            name: &str,
            expected: &[u8],
            mut invoke: impl FnMut(*mut u8, usize, *mut usize) -> bool,
        ) {
            assert!(std::str::from_utf8(expected).is_ok());
            let required = expected.len();
            for capacity in 0..=required + 2 {
                let mut buffer = vec![0xA5u8; required + 20];
                let mut reported = usize::MAX;
                let accepted = invoke(buffer.as_mut_ptr(), capacity, &mut reported);
                assert_eq!(reported, required, "{name}: required bytes at {capacity}");
                if capacity == 0 {
                    assert!(accepted, "{name}: zero-capacity is a query");
                    assert!(buffer.iter().all(|&b| b == 0xA5));
                } else if capacity < required {
                    assert!(!accepted, "{name}: undersized buffer must fail");
                    assert!(buffer.iter().all(|&b| b == 0xA5), "{name}: partial write");
                } else {
                    assert!(accepted, "{name}: sufficient buffer rejected");
                    assert_eq!(&buffer[..required], expected);
                    assert!(
                        buffer[required..].iter().all(|&b| b == 0xA5),
                        "{name}: wrote a terminator or overflowed"
                    );
                }
            }
            let mut reported = usize::MAX;
            assert!(invoke(std::ptr::null_mut(), 0, &mut reported));
            assert_eq!(reported, required, "{name}: null-output size query");
        }

        unsafe fn seeded(chars: &str) -> *mut c_void {
            let raw = vf_engine_create();
            assert!(!raw.is_null());
            let engine = &mut *(raw as *mut VietFlowEngine);
            for ch in chars.chars() {
                let _ = engine.process_key(ch);
            }
            raw
        }

        unsafe fn with_macro() -> *mut c_void {
            const EXPANSION: &str = "Vi\u{1EC7}t Nam \u{1F980} ";
            let raw = seeded("");
            let engine = &mut *(raw as *mut VietFlowEngine);
            engine.options.enable_macro = true;
            engine.macros.clear();
            engine.macros.insert("vf", EXPANSION);
            for ch in ['v', 'f'] {
                let _ = engine.process_key(ch);
            }
            raw
        }

        unsafe {
            // The Telex 's' after 'a' generates a multibyte accent rewrite.
            let reference_engine = seeded("a");
            let (_, key_text) = (&mut *(reference_engine as *mut VietFlowEngine)).process_key('s');
            let key_bytes = key_text.as_bytes().to_vec();
            vf_engine_destroy(reference_engine);
            assert!(
                !std::str::from_utf8(&key_bytes).unwrap().is_ascii(),
                "test fixture must exercise multibyte UTF-8"
            );
            verify_caps("process_key", &key_bytes, |out, cap, len| {
                let engine = seeded("a");
                let mut backspaces = usize::MAX;
                let ok = vf_engine_process_key(engine, 's' as u32, out, cap, len, &mut backspaces);
                vf_engine_destroy(engine);
                ok
            });

            let reference_engine = seeded("as");
            let preedit = (&*(reference_engine as *const VietFlowEngine))
                .current_preedit_text()
                .into_bytes();
            vf_engine_destroy(reference_engine);
            verify_caps("get_preedit", &preedit, |out, cap, len| {
                let engine = seeded("as");
                let ok = vf_engine_get_preedit(engine, out, cap, len);
                vf_engine_destroy(engine);
                ok
            });

            let reference_engine = seeded("asx");
            let (_, _) = (&mut *(reference_engine as *mut VietFlowEngine)).process_key('\x08');
            let after_backspace = (&*(reference_engine as *const VietFlowEngine))
                .current_preedit_text()
                .into_bytes();
            vf_engine_destroy(reference_engine);
            verify_caps("process_backspace", &after_backspace, |out, cap, len| {
                let engine = seeded("asx");
                let ok = vf_engine_process_backspace(engine, out, cap, len);
                vf_engine_destroy(engine);
                ok
            });

            let reference_engine = with_macro();
            let macro_bytes = (&mut *(reference_engine as *mut VietFlowEngine))
                .finish_composition_on_break(' ')
                .into_bytes();
            vf_engine_destroy(reference_engine);
            assert!(
                std::str::from_utf8(&macro_bytes)
                    .unwrap()
                    .contains('\u{1F980}'),
                "macro fixture must exercise supplementary-plane UTF-8"
            );
            verify_caps("finish_on_break", &macro_bytes, |out, cap, len| {
                let engine = with_macro();
                let ok = vf_engine_finish_on_break(engine, ' ' as u32, out, cap, len);
                vf_engine_destroy(engine);
                ok
            });
        }
    }

    #[test]
    fn test_keyword_list_never_returns_truncated_multibyte_text() {
        let required = unsafe { vf_english_keywords(std::ptr::null_mut(), 0) };
        assert!(required > 10);
        let mut small = [0xa5u8; 8];
        assert_eq!(
            unsafe { vf_english_keywords(small.as_mut_ptr(), small.len()) },
            required
        );
        assert_eq!(small, [0xa5u8; 8]);
        let mut buffer = vec![0u8; required];
        assert_eq!(
            unsafe { vf_english_keywords(buffer.as_mut_ptr(), buffer.len()) },
            required
        );
        assert!(std::str::from_utf8(&buffer).is_ok());
    }

    #[test]
    fn test_fcitx5_ime_action_and_extended_config_abi() {
        unsafe {
            let engine = vf_engine_create();
            assert!(!engine.is_null());
            assert!(vf_engine_is_empty(engine));
            vf_engine_set_can_rewrite_previous_word(engine, false);
            vf_engine_set_fix_shift_lag(engine, true);
            vf_engine_set_typing_timeout_ms(engine, 0);
            vf_engine_set_enable_macro(engine, true);
            vf_engine_clear_macros(engine);
            vf_engine_add_macro(engine, b"lx".as_ptr(), 2, "Linux Fcitx5".as_ptr(), 12);
            vf_engine_set_foreign_initials(engine, b"fjwz".as_ptr(), 4);
            vf_engine_set_custom_english_keywords(engine, b"wayland\nfcitx\n".as_ptr(), 14);

            let mut out = VfOwnedUtf8 {
                data: std::ptr::null_mut(),
                len: 0,
            };
            assert_eq!(
                vf_engine_process_ime_key_owned(engine, '1' as u32, 0, &mut out),
                ImeAction::PassThrough as u8
            );
            assert!(out.data.is_null());

            assert_eq!(
                vf_engine_process_ime_key_owned(engine, 'l' as u32, 0, &mut out),
                ImeAction::UpdatePreedit as u8
            );
            vf_owned_utf8_free(out);
            assert!(!vf_engine_is_empty(engine));

            let mut out2 = VfOwnedUtf8 {
                data: std::ptr::null_mut(),
                len: 0,
            };
            assert_eq!(
                vf_engine_process_ime_key_owned(engine, 'x' as u32, 0, &mut out2),
                ImeAction::UpdatePreedit as u8
            );
            vf_owned_utf8_free(out2);

            let mut commit = VfOwnedUtf8 {
                data: std::ptr::null_mut(),
                len: 0,
            };
            assert_eq!(
                vf_engine_process_ime_key_owned(engine, '\n' as u32, 0, &mut commit),
                ImeAction::CommitAndForward as u8
            );
            let committed =
                std::str::from_utf8(std::slice::from_raw_parts(commit.data, commit.len)).unwrap();
            assert_eq!(committed, "Linux Fcitx5");
            vf_owned_utf8_free(commit);
            assert!(vf_engine_is_empty(engine));
            assert_eq!(vf_engine_take_auto_switch_request(engine), -1);

            // Verify TSF committed word reopen across Space + Backspace in VNI ("Màu " -> Backspace -> '1' -> "Máu")
            vf_engine_reset(engine);
            vf_engine_set_method(engine, 1); // VNI
            vf_engine_set_modern_style(engine, true);
            for ch in ['M', 'a', 'u', '2'] {
                let mut pre = VfOwnedUtf8 {
                    data: std::ptr::null_mut(),
                    len: 0,
                };
                assert_eq!(
                    vf_engine_process_ime_key_owned(engine, ch as u32, 0, &mut pre),
                    ImeAction::UpdatePreedit as u8
                );
                vf_owned_utf8_free(pre);
            }
            let mut fin = VfOwnedUtf8 {
                data: std::ptr::null_mut(),
                len: 0,
            };
            assert!(vf_engine_finish_on_break_owned(engine, ' ' as u32, &mut fin));
            let fin_str = std::str::from_utf8(std::slice::from_raw_parts(fin.data, fin.len)).unwrap();
            assert_eq!(fin_str, "Màu");
            vf_owned_utf8_free(fin);
            assert!(vf_engine_has_word_history(engine));

            let mut exp_before = VfOwnedUtf8 {
                data: std::ptr::null_mut(),
                len: 0,
            };
            let mut upd_after = VfOwnedUtf8 {
                data: std::ptr::null_mut(),
                len: 0,
            };
            assert_eq!(
                vf_engine_notify_external_backspace_owned(engine, &mut exp_before, &mut upd_after),
                0
            );
            let mut reopened = VfOwnedUtf8 {
                data: std::ptr::null_mut(),
                len: 0,
            };
            assert!(vf_engine_take_reopened_preedit_owned(engine, &mut reopened));
            let reopened_str =
                std::str::from_utf8(std::slice::from_raw_parts(reopened.data, reopened.len)).unwrap();
            assert_eq!(reopened_str, "Màu");
            vf_owned_utf8_free(reopened);

            let mut fixed = VfOwnedUtf8 {
                data: std::ptr::null_mut(),
                len: 0,
            };
            assert_eq!(
                vf_engine_process_ime_key_owned(engine, '1' as u32, 0, &mut fixed),
                ImeAction::UpdatePreedit as u8
            );
            let fixed_str =
                std::str::from_utf8(std::slice::from_raw_parts(fixed.data, fixed.len)).unwrap();
            assert_eq!(fixed_str, "Máu");
            vf_owned_utf8_free(fixed);

            vf_engine_destroy(engine);
        }
    }
}
