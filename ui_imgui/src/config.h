#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include <map>

namespace vietflow {

struct AppProfile {
    int method = -1;          // -1 = inherit, 0..5
    int charset = -1;         // -1 = inherit, 0..3
    int injection_mode = -1;  // -1 = inherit, 0..4
    int allow_macro = -1;     // -1 = inherit, 0 = off, 1 = on
};

struct Config {
    bool enabled = true;
    int method = 0;       // 0: Telex, 1: VNI, 2: VIQR, 3: Simple Telex, 4: Simple Telex 2, 5: Telex + VNI
    int charset = 0;      // 0: Unicode, 1: Composite, 2: TCVN3, 3: VNI Windows
    bool modern_style = true;
    bool free_marking = true;
    bool spell_check = true;
    bool auto_restore = true;
    bool auto_switch_by_typing = true;
    bool auto_detect_game_mode = false;
    bool pause_auto_after_manual = true;
    bool fix_shift_lag = true;
    bool disable_on_non_us_layout = false;
    bool disable_on_non_unicode_window = true;
    bool enable_macro = false;
    bool allow_macro_when_disabled = false;
    int injection_mode = 0; // 0 Auto, 1 Unicode, 2 scan-code, 4 safe; 3 is legacy
    bool start_with_windows = false;
    bool notification_sound = false;
    bool compact_mode = true;
    int ui_theme = 0; // 0: System (Theo Windows), 1: Dark (Tối dịu mắt), 2: Light (Sáng rõ nét)
    int ui_language = 0; // 0: Vietnamese, 1: English
    bool suppress_ime_conflict_warning = false;
    bool use_tsf = false;
    uint64_t typing_timeout_ms = 0;
    std::string hotkey_mode = "CtrlShift";
    std::string hotkey_settings = "Ctrl + Shift + F5";

    std::vector<std::string> english_keywords;
    std::vector<std::string> english_keywords_removed;
    std::string foreign_initials = "fjwz";
    std::string custom_icon_v;
    std::string custom_icon_e;

    bool tray_icon_v_fill = true;
    std::string tray_icon_v_fill_color = "#FFFFFF";
    bool tray_icon_v_border = true;
    std::string tray_icon_v_border_color = "#FF007F";

    bool tray_icon_e_fill = true;
    std::string tray_icon_e_fill_color = "#FFFFFF";
    bool tray_icon_e_border = true;
    std::string tray_icon_e_border_color = "#0078D7";

    // Keep these defaults in sync with platforms/windows/src/config.rs.
    // They also make the UI safe to launch (and reset) before the daemon has
    // created the first config file.
#ifdef _WIN32
    std::vector<std::string> excluded_apps = {
        "valorant.exe", "cs2.exe", "league of legends.exe", "overwatch.exe", "dota2.exe"
    };
#else
    std::vector<std::string> excluded_apps = {
        "cs2", "dota2"
    };
#endif
    bool smart_prefix_matching = false;
    bool lock_hotkeys_in_excluded_apps = true;
    bool remember_per_app_mode = false;
    bool auto_exclude_apps = false;
    std::map<std::string, bool> per_app_modes;
    std::map<std::string, AppProfile> app_profiles;
    std::map<std::string, std::string> macros = {
        {"vf", "VietFlow"},
        {"vn", "Việt Nam"},
        {"chxhcnvn", "Cộng hòa Xã hội Chủ nghĩa Việt Nam"}
    };

    static std::string GetDefaultConfigPath();
    // Optional primary-only validation avoids promoting semantically corrupt
    // JSON to the last-known-good backup during Save().
    bool Load(const std::string& path = "", bool use_backup = true);
    bool Save(const std::string& path = "") const;
};

} // namespace vietflow
