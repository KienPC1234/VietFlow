#pragma once

#include <windows.h>
#include <string>

namespace vietflow {

int RunAppWindow(const std::string& config_path, bool convert_mode, void (*on_saved)() = nullptr);
void SetWindowCompactMode(HWND hwnd, bool compact, bool resize_window = true);
void SyncWindowThemeChrome(HWND hwnd, int ui_theme);

} // namespace vietflow
