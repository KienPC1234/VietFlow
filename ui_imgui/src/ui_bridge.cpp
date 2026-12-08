#include "app_window.h"
#include "theme.h"
#include <windows.h>
#include <string>

#ifdef __cplusplus
extern "C" {
#endif

void SetEmbeddedFontData(const void* data, size_t size) {
    vietflow::SetEmbeddedFontData(data, size);
}

void SetTrayFontData(const void* data, size_t size) {
    vietflow::SetTrayFontData(data, size);
}

int ShowSettingsGui(const char* config_path, void (*on_saved)()) {
    std::string path = config_path ? config_path : "";
    return vietflow::RunAppWindow(path, false, on_saved);
}

int ShowConverterGui(const char* config_path) {
    std::string path = config_path ? config_path : "";
    return vietflow::RunAppWindow(path, true, nullptr);
}

int CaptureSettingsScreenshot(const char* config_path,
                              const char* output_png_path,
                              int compact_mode,
                              int ui_theme,
                              int ui_language) {
    std::string cfg = config_path ? config_path : "";
    std::string out = output_png_path ? output_png_path : "";
    return vietflow::CaptureAppWindowScreenshot(cfg, out, compact_mode != 0, ui_theme, ui_language);
}

#ifdef __cplusplus
}
#endif

