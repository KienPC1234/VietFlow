#pragma once

#ifdef _WIN32
#include <windows.h>
#endif
#include <string>

namespace vietflow {

int RunAppWindow(const std::string& config_path, bool convert_mode, void (*on_saved)() = nullptr);
#ifdef _WIN32
int CaptureAppWindowScreenshot(const std::string& config_path,
                               const std::string& output_png_path,
                               bool compact_mode,
                               int ui_theme,
                               int ui_language);
void SetWindowCompactMode(HWND hwnd, bool compact, bool resize_window = true);
void SyncWindowThemeChrome(HWND hwnd, int ui_theme);
#else
void SetWindowCompactMode(void* window_handle, bool compact, bool resize_window = true);
void SyncWindowThemeChrome(void* window_handle, int ui_theme);
void SyncWindowTitle(void* window_handle, int ui_language);
void RequestAppWindowClose(void* window_handle);
#endif

} // namespace vietflow
