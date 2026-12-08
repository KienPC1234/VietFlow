#include "theme.h"
#ifdef _WIN32
#include <windows.h>
#else
#include <array>
#include <cstdio>
#include <filesystem>
#endif
#include <cstdlib>
#include <cstring>
#include <string>

namespace vietflow {

static const void* s_embedded_font_data = nullptr;
static size_t s_embedded_font_size = 0;
static const void* s_tray_font_data = nullptr;
static size_t s_tray_font_size = 0;
static ImFont* s_tray_font = nullptr;
static float s_ui_scale = 1.0f;
static int s_current_theme_mode = 0;
static bool s_is_dark_theme = true;

void SetEmbeddedFontData(const void* data, size_t size) {
    s_embedded_font_data = data;
    s_embedded_font_size = size;
}

void SetTrayFontData(const void* data, size_t size) {
    s_tray_font_data = data;
    s_tray_font_size = size;
}

ImFont* TrayFont() {
    return s_tray_font;
}

bool ResolveIsDarkTheme(int ui_theme) {
    if (ui_theme == 1) return true;
    if (ui_theme == 2) return false;

#ifdef _WIN32
    HKEY hKey = nullptr;
    DWORD use_light = 1;
    DWORD size = sizeof(DWORD);
    if (RegOpenKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            0,
            KEY_READ,
            &hKey) == ERROR_SUCCESS) {
        RegQueryValueExW(
            hKey,
            L"AppsUseLightTheme",
            nullptr,
            nullptr,
            reinterpret_cast<LPBYTE>(&use_light),
            &size);
        RegCloseKey(hKey);
        return (use_light == 0);
    }
    return true;
#else
    if (const char* gtk_theme = std::getenv("GTK_THEME"); gtk_theme != nullptr) {
        std::string t(gtk_theme);
        if (t.find("dark") != std::string::npos || t.find("Dark") != std::string::npos) {
            return true;
        }
        if (t.find("light") != std::string::npos || t.find("Light") != std::string::npos) {
            return false;
        }
    }
    FILE* pipe = popen("gsettings get org.gnome.desktop.interface color-scheme 2>/dev/null", "r");
    if (pipe != nullptr) {
        char buf[128] = {};
        if (std::fgets(buf, sizeof(buf), pipe) != nullptr) {
            pclose(pipe);
            std::string out(buf);
            if (out.find("prefer-light") != std::string::npos || out.find("default") != std::string::npos) {
                return false;
            }
            if (out.find("prefer-dark") != std::string::npos) {
                return true;
            }
        } else {
            pclose(pipe);
        }
    }
    return true;
#endif
}

bool IsDarkTheme() {
    return s_is_dark_theme;
}

ImVec4 GetThemeClearColor() {
    if (s_is_dark_theme) {
        return ImVec4(0.106f, 0.122f, 0.153f, 1.00f);
    }
    return ImVec4(0.949f, 0.961f, 0.976f, 1.00f);
}

static void AddTrayFont(ImGuiIO& io, float dpi_scale) {
    s_tray_font = nullptr;
    if (!s_tray_font_data || s_tray_font_size == 0) return;

    void* font_copy = malloc(s_tray_font_size);
    if (!font_copy) return;
    memcpy(font_copy, s_tray_font_data, s_tray_font_size);

    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = true;
    cfg.OversampleH = 1;
    cfg.OversampleV = 1;
    cfg.PixelSnapH = true;
    static const ImWchar tray_ranges[] = { 0x45, 0x45, 0x56, 0x56, 0 };
    s_tray_font = io.Fonts->AddFontFromMemoryTTF(
        font_copy, (int)s_tray_font_size, 42.0f * dpi_scale, &cfg, tray_ranges);
}

float UiScale() {
    return s_ui_scale > 0.0f ? s_ui_scale : 1.0f;
}

void SetupFonts(ImGuiIO& io, float dpi_scale) {
    if (dpi_scale <= 0.0f) dpi_scale = 1.0f;

    // Only the glyphs the UI actually renders. Loading the whole Nerd Font PUA
    // range (0xE000-0xF8FF) inflates the atlas by thousands of unused icons.
    // Only the exact 14 glyphs the UI renders (with proportional NerdFontPropo metrics).
    static const ImWchar icon_ranges[] = {
        0xF00C, 0xF00C, // NF_CHECK
        0xF013, 0xF013, // NF_COG
        0xF021, 0xF021, // NF_CONVERT
        0xF05A, 0xF05A, // NF_INFO (\xEF\x81\x9A = U+F05A)
        0xF067, 0xF067, // NF_PLUS
        0xF07B, 0xF07B, // NF_FOLDER
        0xF0C5, 0xF0C5, // NF_COPY
        0xF0C7, 0xF0C7, // NF_SAVE
        0xF0E7, 0xF0E7, // NF_BOLT
        0xF0EC, 0xF0EC, // NF_EXCHANGE
        0xF11B, 0xF11B, // NF_GAMEPAD
        0xF11C, 0xF11C, // NF_KEYBOARD
        0xF1F8, 0xF1F8, // NF_TRASH
        0xF1FC, 0xF1FC, // NF_PAINT
        0
    };

    static const ImWchar extra_punct_ranges[] = {
        0x2022, 0x2022, // bullet
        0x2190, 0x2193, // arrows
        0x25B2, 0x25BC, // small triangles ▲ ▼
        0
    };

    ImFontGlyphRangesBuilder text_builder;
    text_builder.AddRanges(io.Fonts->GetGlyphRangesDefault());
    text_builder.AddRanges(io.Fonts->GetGlyphRangesVietnamese());
    text_builder.AddRanges(extra_punct_ranges);

    static ImVector<ImWchar> text_ranges;
    text_ranges.clear();
    text_builder.BuildRanges(&text_ranges);

    ImFont* base_font = nullptr;
    ImFontConfig text_cfg;
    text_cfg.OversampleH = 3;
    text_cfg.OversampleV = 2;
    text_cfg.PixelSnapH = true;

#ifdef _WIN32
    // 1. Primary UI font: Windows Segoe UI with pixel-snapped stems and 3x2 oversampling
    // so stacked Vietnamese diacritics stay separated and crisp in grayscale D3D11 rendering.
    wchar_t win_dir[MAX_PATH] = {};
    UINT win_len = GetWindowsDirectoryW(win_dir, MAX_PATH);
    std::string regular_path = "C:\\Windows\\Fonts\\segoeui.ttf";
    std::string semibold_path = "C:\\Windows\\Fonts\\seguisb.ttf";
    if (win_len > 0 && win_len < MAX_PATH) {
        char utf8_win[MAX_PATH * 2] = {};
        if (WideCharToMultiByte(CP_UTF8, 0, win_dir, -1, utf8_win, sizeof(utf8_win), nullptr, nullptr) > 0) {
            regular_path = std::string(utf8_win) + "\\Fonts\\segoeui.ttf";
            semibold_path = std::string(utf8_win) + "\\Fonts\\seguisb.ttf";
        }
    }

    // Optical vertical center for Segoe UI inside buttons/tabs
    text_cfg.GlyphOffset = ImVec2(0.0f, -0.8f * dpi_scale);

    if (GetFileAttributesA(regular_path.c_str()) != INVALID_FILE_ATTRIBUTES) {
        text_cfg.RasterizerMultiply = 1.12f;
        base_font = io.Fonts->AddFontFromFileTTF(
            regular_path.c_str(), 18.0f * dpi_scale, &text_cfg, text_ranges.Data);
    } else if (GetFileAttributesA(semibold_path.c_str()) != INVALID_FILE_ATTRIBUTES) {
        base_font = io.Fonts->AddFontFromFileTTF(
            semibold_path.c_str(), 17.5f * dpi_scale, &text_cfg, text_ranges.Data);
    }
#else
    // 1. Primary UI font on Linux: clean system sans font with full Vietnamese diacritics.
    static const std::array<const char*, 9> kLinuxFonts = {
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/truetype/ubuntu/UbuntuSans[wdth,wght].ttf",
        "/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf",
        "/usr/share/fonts/opentype/cantarell/Cantarell-Regular.otf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/liberation-sans/LiberationSans-Regular.ttf",
    };
    text_cfg.RasterizerMultiply = 1.08f;
    for (const char* candidate : kLinuxFonts) {
        std::error_code ec;
        if (std::filesystem::exists(candidate, ec)) {
            base_font = io.Fonts->AddFontFromFileTTF(
                candidate, 17.0f * dpi_scale, &text_cfg, text_ranges.Data);
            if (base_font) break;
        }
    }
#endif

    if (base_font && s_embedded_font_data && s_embedded_font_size > 0) {
        // Merge proportional Nerd Font icons cleanly into Segoe UI with matched optical cap-center
        void* icon_copy = malloc(s_embedded_font_size);
        if (icon_copy) {
            memcpy(icon_copy, s_embedded_font_data, s_embedded_font_size);
            ImFontConfig icon_cfg;
            icon_cfg.FontDataOwnedByAtlas = true;
            icon_cfg.MergeMode = true;
            icon_cfg.OversampleH = 2;
            icon_cfg.OversampleV = 2;
            icon_cfg.PixelSnapH = true;
            icon_cfg.GlyphOffset = ImVec2(0.0f, -1.2f * dpi_scale);
            io.Fonts->AddFontFromMemoryTTF(
                icon_copy, (int)s_embedded_font_size, 16.0f * dpi_scale, &icon_cfg, icon_ranges);
        }
        AddTrayFont(io, dpi_scale);
        return;
    }

    // 2. Fallback: in-memory embedded font with boosted size and stroke density
    if (!base_font && s_embedded_font_data && s_embedded_font_size > 0) {
        ImFontGlyphRangesBuilder full_builder;
        full_builder.AddRanges(io.Fonts->GetGlyphRangesDefault());
        full_builder.AddRanges(io.Fonts->GetGlyphRangesVietnamese());
        full_builder.AddRanges(extra_punct_ranges);
        full_builder.AddRanges(icon_ranges);
        static ImVector<ImWchar> full_ranges;
        full_ranges.clear();
        full_builder.BuildRanges(&full_ranges);

        void* font_copy = malloc(s_embedded_font_size);
        if (font_copy) {
            memcpy(font_copy, s_embedded_font_data, s_embedded_font_size);
            text_cfg.FontDataOwnedByAtlas = true;
            text_cfg.RasterizerMultiply = 1.20f;
            io.Fonts->AddFontFromMemoryTTF(
                font_copy, (int)s_embedded_font_size, 16.5f * dpi_scale, &text_cfg, full_ranges.Data);
            AddTrayFont(io, dpi_scale);
            return;
        }
    }

    if (!base_font) {
        io.Fonts->AddFontDefault(&text_cfg);
    }
    AddTrayFont(io, dpi_scale);
}

void ApplyTheme(float dpi_scale, int ui_theme) {
    if (dpi_scale <= 0.0f) dpi_scale = 1.0f;
    s_ui_scale = dpi_scale;
    s_current_theme_mode = ui_theme;
    s_is_dark_theme = ResolveIsDarkTheme(ui_theme);

    ImGuiStyle& style = ImGui::GetStyle();
    style = ImGuiStyle(); // Reset all fields so ScaleAllSizes(dpi_scale) is idempotent on theme switches
    if (s_is_dark_theme) {
        ImGui::StyleColorsDark(&style);
    } else {
        ImGui::StyleColorsLight(&style);
    }

    style.WindowPadding     = ImVec2(16.0f, 14.0f);
    style.FramePadding      = ImVec2(10.0f, 5.0f);
    style.ButtonTextAlign   = ImVec2(0.5f, 0.5f);
    style.CellPadding       = ImVec2(6.0f, 5.0f);
    style.ItemSpacing       = ImVec2(8.0f, 8.0f);
    style.ItemInnerSpacing  = ImVec2(7.0f, 5.0f);
    style.IndentSpacing     = 18.0f;
    style.ScrollbarSize     = 13.0f;
    style.GrabMinSize       = 12.0f;

    style.WindowBorderSize  = 1.0f;
    style.ChildBorderSize   = 1.0f;
    style.PopupBorderSize   = 1.0f;
    style.FrameBorderSize   = 1.0f;

    style.WindowRounding    = 5.0f;
    style.ChildRounding     = 5.0f;
    style.FrameRounding     = 4.0f;
    style.PopupRounding     = 5.0f;
    style.ScrollbarRounding = 5.0f;
    style.GrabRounding      = 4.0f;
    style.TabRounding       = 5.0f;
    style.TabBorderSize     = 1.0f;

    style.ScaleAllSizes(dpi_scale);

    style.SeparatorTextBorderSize = 1.0f;
    style.SeparatorTextAlign = ImVec2(0.0f, 0.5f);
    style.SeparatorTextPadding = ImVec2(6.0f, 4.0f);

    ImVec4* colors = style.Colors;
    if (s_is_dark_theme) {
        // Layered dark-slate palette: clear depth separation between window, cards, inputs, and buttons
        colors[ImGuiCol_Text]               = ImVec4(0.941f, 0.957f, 0.976f, 1.00f); // #F0F4F9 crisp warm white
        colors[ImGuiCol_TextDisabled]       = ImVec4(0.655f, 0.710f, 0.788f, 1.00f); // #A7B5C9 readable section label
        colors[ImGuiCol_WindowBg]           = ImVec4(0.106f, 0.122f, 0.153f, 1.00f); // #1B1F27 base canvas
        colors[ImGuiCol_ChildBg]            = ImVec4(0.145f, 0.169f, 0.212f, 1.00f); // #252B36 elevated group card
        colors[ImGuiCol_PopupBg]            = ImVec4(0.153f, 0.180f, 0.227f, 0.99f);
        colors[ImGuiCol_Border]             = ImVec4(0.329f, 0.388f, 0.490f, 1.00f); // #54637D crisp visible border
        colors[ImGuiCol_FrameBg]            = ImVec4(0.184f, 0.216f, 0.278f, 1.00f); // #2F3747 elevated input/checkbox well
        colors[ImGuiCol_FrameBgHovered]     = ImVec4(0.235f, 0.282f, 0.365f, 1.00f);
        colors[ImGuiCol_FrameBgActive]      = ImVec4(0.275f, 0.329f, 0.427f, 1.00f);

        // Neutral secondary buttons so primary/accent buttons stand out immediately
        colors[ImGuiCol_Button]             = ImVec4(0.196f, 0.231f, 0.294f, 1.00f); // #323B4B
        colors[ImGuiCol_ButtonHovered]      = ImVec4(0.255f, 0.302f, 0.384f, 1.00f);
        colors[ImGuiCol_ButtonActive]       = ImVec4(0.161f, 0.192f, 0.247f, 1.00f);

        colors[ImGuiCol_Header]             = ImVec4(0.188f, 0.388f, 0.635f, 0.78f);
        colors[ImGuiCol_HeaderHovered]      = ImVec4(0.239f, 0.467f, 0.737f, 0.92f);
        colors[ImGuiCol_HeaderActive]       = ImVec4(0.239f, 0.467f, 0.737f, 1.00f);

        colors[ImGuiCol_CheckMark]          = ImVec4(0.380f, 0.745f, 1.000f, 1.00f); // #61BEFF bright clear check/radio dot
        colors[ImGuiCol_SliderGrab]         = ImVec4(0.345f, 0.620f, 0.910f, 1.00f);
        colors[ImGuiCol_SliderGrabActive]   = ImVec4(0.420f, 0.745f, 1.000f, 1.00f);

        colors[ImGuiCol_Separator]          = ImVec4(0.267f, 0.310f, 0.388f, 1.00f);
        colors[ImGuiCol_SeparatorHovered]   = ImVec4(0.320f, 0.480f, 0.680f, 1.00f);
        colors[ImGuiCol_SeparatorActive]    = ImVec4(0.420f, 0.745f, 1.000f, 1.00f);

        colors[ImGuiCol_Tab]                = ImVec4(0.153f, 0.184f, 0.239f, 1.00f);
        colors[ImGuiCol_TabHovered]         = ImVec4(0.239f, 0.439f, 0.686f, 0.95f);
        colors[ImGuiCol_TabSelected]        = ImVec4(0.196f, 0.396f, 0.655f, 1.00f);
        colors[ImGuiCol_TabDimmed]          = ImVec4(0.137f, 0.165f, 0.216f, 0.90f);
        colors[ImGuiCol_TabDimmedSelected]  = ImVec4(0.180f, 0.325f, 0.525f, 1.00f);
        colors[ImGuiCol_TabSelectedOverline]       = ImVec4(0.380f, 0.745f, 1.000f, 1.00f);
        colors[ImGuiCol_TabDimmedSelectedOverline] = ImVec4(0.380f, 0.745f, 1.000f, 0.55f);

        colors[ImGuiCol_TableHeaderBg]      = ImVec4(0.173f, 0.204f, 0.259f, 1.00f);
        colors[ImGuiCol_TableRowBg]         = ImVec4(0.000f, 0.000f, 0.000f, 0.00f);
        colors[ImGuiCol_TableRowBgAlt]      = ImVec4(1.000f, 1.000f, 1.000f, 0.035f);
    } else {
        // Clean Windows 11 / UniKey inspired Light palette: high-contrast dark ink on warm paper gray
        colors[ImGuiCol_Text]               = ImVec4(0.086f, 0.114f, 0.157f, 1.00f); // #161D28 crisp dark ink
        colors[ImGuiCol_TextDisabled]       = ImVec4(0.329f, 0.384f, 0.463f, 1.00f); // #546276 readable secondary
        colors[ImGuiCol_WindowBg]           = ImVec4(0.949f, 0.961f, 0.976f, 1.00f); // #F2F5F9 soft window canvas
        colors[ImGuiCol_ChildBg]            = ImVec4(1.000f, 1.000f, 1.000f, 1.00f); // #FFFFFF elevated group card
        colors[ImGuiCol_PopupBg]            = ImVec4(1.000f, 1.000f, 1.000f, 0.99f);
        colors[ImGuiCol_Border]             = ImVec4(0.722f, 0.769f, 0.827f, 1.00f); // #B8C4D3 crisp border
        colors[ImGuiCol_FrameBg]            = ImVec4(0.973f, 0.980f, 0.992f, 1.00f); // #F8FAFD distinct input/checkbox
        colors[ImGuiCol_FrameBgHovered]     = ImVec4(0.902f, 0.941f, 0.988f, 1.00f);
        colors[ImGuiCol_FrameBgActive]      = ImVec4(0.843f, 0.906f, 0.984f, 1.00f);

        colors[ImGuiCol_Button]             = ImVec4(0.886f, 0.914f, 0.953f, 1.00f);
        colors[ImGuiCol_ButtonHovered]      = ImVec4(0.812f, 0.867f, 0.945f, 1.00f);
        colors[ImGuiCol_ButtonActive]       = ImVec4(0.737f, 0.816f, 0.929f, 1.00f);

        colors[ImGuiCol_Header]             = ImVec4(0.831f, 0.898f, 0.980f, 0.90f);
        colors[ImGuiCol_HeaderHovered]      = ImVec4(0.761f, 0.855f, 0.973f, 1.00f);
        colors[ImGuiCol_HeaderActive]       = ImVec4(0.690f, 0.812f, 0.965f, 1.00f);

        colors[ImGuiCol_CheckMark]          = ImVec4(0.000f, 0.392f, 0.753f, 1.00f); // #0064C0 Windows accent blue
        colors[ImGuiCol_SliderGrab]         = ImVec4(0.118f, 0.478f, 0.824f, 1.00f);
        colors[ImGuiCol_SliderGrabActive]   = ImVec4(0.000f, 0.392f, 0.753f, 1.00f);

        colors[ImGuiCol_Separator]          = ImVec4(0.776f, 0.812f, 0.863f, 1.00f);
        colors[ImGuiCol_SeparatorHovered]   = ImVec4(0.200f, 0.510f, 0.820f, 1.00f);
        colors[ImGuiCol_SeparatorActive]    = ImVec4(0.000f, 0.392f, 0.753f, 1.00f);

        colors[ImGuiCol_Tab]                = ImVec4(0.882f, 0.906f, 0.941f, 1.00f);
        colors[ImGuiCol_TabHovered]         = ImVec4(0.800f, 0.871f, 0.965f, 1.00f);
        colors[ImGuiCol_TabSelected]        = ImVec4(1.000f, 1.000f, 1.000f, 1.00f);
        colors[ImGuiCol_TabDimmed]          = ImVec4(0.898f, 0.918f, 0.945f, 1.00f);
        colors[ImGuiCol_TabDimmedSelected]  = ImVec4(0.965f, 0.976f, 0.992f, 1.00f);
        colors[ImGuiCol_TabSelectedOverline]       = ImVec4(0.000f, 0.392f, 0.753f, 1.00f);
        colors[ImGuiCol_TabDimmedSelectedOverline] = ImVec4(0.000f, 0.392f, 0.753f, 0.60f);

        colors[ImGuiCol_TableHeaderBg]      = ImVec4(0.902f, 0.922f, 0.953f, 1.00f);
        colors[ImGuiCol_TableRowBg]         = ImVec4(0.000f, 0.000f, 0.000f, 0.00f);
        colors[ImGuiCol_TableRowBgAlt]      = ImVec4(0.000f, 0.000f, 0.000f, 0.025f);
    }
}

void SectionHeader(const char* title) {
    ImGui::Spacing();
    ImGui::SeparatorText(title);
}

void HotkeyBadge(const char* text) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 size = ImGui::CalcTextSize(text);
    size.x += Px(16.0f);
    size.y += Px(8.0f);

    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    const bool dark = IsDarkTheme();
    ImU32 bg_col = dark ? IM_COL32(42, 64, 96, 255) : IM_COL32(222, 236, 252, 255);
    ImU32 border_col = dark ? IM_COL32(82, 134, 196, 255) : IM_COL32(120, 168, 224, 255);
    ImU32 txt_col = dark ? IM_COL32(232, 238, 248, 255) : IM_COL32(18, 56, 108, 255);

    draw_list->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), bg_col, Px(4.0f));
    draw_list->AddRect(p, ImVec2(p.x + size.x, p.y + size.y), border_col, Px(4.0f));

    ImVec2 text_pos(p.x + Px(8.0f), p.y + Px(4.0f));
    draw_list->AddText(text_pos, txt_col, text);

    ImGui::Dummy(size);
}

bool NavItem(const char* label, bool selected) {
    return ImGui::Selectable(label, selected, 0, ImVec2(0.0f, Px(28.0f)));
}

} // namespace vietflow
