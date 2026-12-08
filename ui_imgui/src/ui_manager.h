#pragma once

#include "config.h"
#include <functional>
#include <string>
#include <vector>

namespace vietflow {

enum class Page {
    Overview,
    Typing,
    Apps,
    Macros,
    TrayIcon,
    About
};

struct RunningApp {
    std::string exe_name;
    std::string window_title;
};

class UiManager {
public:
    UiManager(const std::string& config_path, bool convert_mode = false, void* hwnd = nullptr);

    void Render();
    void SaveConfig();
    void ResetToDefaults();
    void SetOnSavedCallback(std::function<void()> cb) { on_saved_cb_ = cb; }
    void ApplyPreviewOverrides(bool compact_mode, int ui_theme, int ui_language) {
        config_.compact_mode = compact_mode;
        config_.ui_theme = ui_theme;
        config_.ui_language = ui_language;
    }

private:
    void RenderCompact();
    void PageOverview();
    void PageTyping();
    void PageMacros();
    void PageApps();
    void PageTrayIcon();
    void PageAbout();
    void ApplyUserThemeAndMode(bool mode_changed);

    Config config_;
    std::string config_path_;
    void* hwnd_ = nullptr;
    Page initial_page_ = Page::Overview;
    long long last_config_mtime_ = 0;
    float config_check_timer_ = 0.0f;
    float tsf_check_timer_ = 0.0f;
    bool tsf_present_ = false;
    bool tsf_registered_ = false;
    float saved_toast_timer_ = 0.0f;
    std::function<void()> on_saved_cb_;

    // Macro temp buffers
    char new_macro_key_[64] = {0};
    char new_macro_val_[256] = {0};
    char macro_filter_[128] = {0};
    std::string macro_status_msg_;
    bool macro_status_ok_ = true;

    // System state
    bool is_running_as_admin_ = false;

    // Exclusion temp buffer & running apps picker
    char new_excluded_app_[128] = {0};
    char new_profile_app_[128] = {0};
    char app_search_filter_[128] = {0};
    std::vector<RunningApp> running_apps_list_;

    // English keyword editor
    char english_keyword_filter_[128] = {0};
    int english_filter_mode_ = 0; // 0 = All, 1 = Custom, 2 = Default
    std::string english_keyword_warning_;
    std::vector<std::string> english_defaults_;

    // Hotkey recorder target: 1 = settings
    int recording_hotkey_target_ = 0;

    // Typing page temp buffer
    char new_english_kw_[128] = {0};
    char foreign_initials_buf_[64] = {0};

    // Other global hotkeys (settings)
    char hotkey_settings_buf_[64] = {0};

    void SyncTextBuffersFromConfig();
    void RefreshTsfState();
    bool TsfActive() const;
    void OnInputMethodChanged(int prev_method);
    void HandleVniGuardedToggle(const char* label, bool* value, const char* help, int target_id);
    void RenderVniWarningModal();
    const char* T(const char* vi, const char* en) const {
        return config_.ui_language == 1 ? en : vi;
    }

    // Hotkey recording state
    bool recording_hotkey_ = false;
    int vni_warn_target_ = 0; // 1 = auto_switch_by_typing, 2 = auto_detect_game_mode
    bool open_vni_warn_popup_ = false;
};

} // namespace vietflow
