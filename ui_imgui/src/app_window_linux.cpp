#include "app_window.h"
#include "constants.h"
#include "theme.h"
#include "ui_manager.h"

#include <SDL.h>
#include <algorithm>
#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_opengl3_loader.h>
#include <imgui_impl_sdl2.h>

namespace vietflow {

namespace {

constexpr float COMPACT_WIN_W = 560.0f;
constexpr float COMPACT_WIN_H = 460.0f;
constexpr float COMPACT_MIN_W = 530.0f;
constexpr float COMPACT_MIN_H = 446.0f;

constexpr float EXPANDED_WIN_W = 940.0f;
constexpr float EXPANDED_WIN_H = 705.0f;
constexpr float EXPANDED_MIN_W = 780.0f;
constexpr float EXPANDED_MIN_H = 640.0f;

float g_dpi_scale = 1.0f;
bool g_compact_mode = true;
int g_active_ui_theme = 0;
bool g_close_requested = false;

float QuerySdlDpiScale(SDL_Window* window) {
    float ddpi = 96.0f;
    int display_idx = window ? SDL_GetWindowDisplayIndex(window) : 0;
    if (display_idx < 0) display_idx = 0;
    if (SDL_GetDisplayDPI(display_idx, &ddpi, nullptr, nullptr) == 0 && ddpi > 0.0f) {
        return std::clamp(ddpi / 96.0f, 1.0f, 3.0f);
    }
    if (window) {
        int win_w = 0, draw_w = 0;
        SDL_GetWindowSize(window, &win_w, nullptr);
        SDL_GL_GetDrawableSize(window, &draw_w, nullptr);
        if (win_w > 0 && draw_w > win_w) {
            return std::clamp(static_cast<float>(draw_w) / static_cast<float>(win_w), 1.0f, 3.0f);
        }
    }
    return 1.0f;
}

} // namespace

void SyncWindowThemeChrome(void* /*window_handle*/, int ui_theme) {
    g_active_ui_theme = ui_theme;
}

void SyncWindowTitle(void* window_handle, int ui_language) {
    auto* window = static_cast<SDL_Window*>(window_handle);
    if (!window) return;
    SDL_SetWindowTitle(window, ui_language == 1 ? WINDOW_TITLE_SETTINGS_UTF8_EN
                                                : WINDOW_TITLE_SETTINGS_UTF8);
}

void RequestAppWindowClose(void* /*window_handle*/) {
    g_close_requested = true;
}

void SetWindowCompactMode(void* window_handle, bool compact, bool resize_window) {
    g_compact_mode = compact;
    auto* window = static_cast<SDL_Window*>(window_handle);
    if (!window) return;

    const float scale = g_dpi_scale > 0.0f ? g_dpi_scale : 1.0f;
    const int min_w = static_cast<int>((compact ? COMPACT_MIN_W : EXPANDED_MIN_W) * scale + 0.5f);
    const int min_h = static_cast<int>((compact ? COMPACT_MIN_H : EXPANDED_MIN_H) * scale + 0.5f);
    SDL_SetWindowMinimumSize(window, min_w, min_h);

    if (!resize_window) return;

    const int target_w = static_cast<int>((compact ? COMPACT_WIN_W : EXPANDED_WIN_W) * scale + 0.5f);
    const int target_h = static_cast<int>((compact ? COMPACT_WIN_H : EXPANDED_WIN_H) * scale + 0.5f);

    if ((SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED) && compact) {
        SDL_RestoreWindow(window);
    }

    int cur_x = 0, cur_y = 0, cur_w = 0, cur_h = 0;
    SDL_GetWindowPosition(window, &cur_x, &cur_y);
    SDL_GetWindowSize(window, &cur_w, &cur_h);
    const int new_x = cur_x + (cur_w - target_w) / 2;
    const int new_y = cur_y + (cur_h - target_h) / 2;

    SDL_SetWindowSize(window, target_w, target_h);
    SDL_SetWindowPosition(window, new_x, new_y);
}

int RunAppWindow(const std::string& config_path, bool /*convert_mode*/, void (*on_saved)()) {
    g_close_requested = false;

    SDL_SetHint(SDL_HINT_VIDEODRIVER, "wayland,x11");
    SDL_SetHint(SDL_HINT_APP_NAME, "VietFlow Settings");
    SDL_SetHint("SDL_VIDEO_WAYLAND_WMCLASS", "vietflow-settings");
    SDL_SetHint(SDL_HINT_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR, "0");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        return 1;
    }

    const char* glsl_version = "#version 130";
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);

    Config init_cfg;
    init_cfg.Load(config_path.empty() ? Config::GetDefaultConfigPath() : config_path);
    g_compact_mode = init_cfg.compact_mode;
    g_active_ui_theme = init_cfg.ui_theme;

    g_dpi_scale = QuerySdlDpiScale(nullptr);
    const int init_w = static_cast<int>((g_compact_mode ? COMPACT_WIN_W : EXPANDED_WIN_W) * g_dpi_scale + 0.5f);
    const int init_h = static_cast<int>((g_compact_mode ? COMPACT_WIN_H : EXPANDED_WIN_H) * g_dpi_scale + 0.5f);

    const Uint32 window_flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
    const char* initial_title = init_cfg.ui_language == 1 ? WINDOW_TITLE_SETTINGS_UTF8_EN
                                                          : WINDOW_TITLE_SETTINGS_UTF8;
    SDL_Window* window = SDL_CreateWindow(
        initial_title,
        SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED,
        init_w,
        init_h,
        window_flags);
    if (!window) {
        SDL_Quit();
        return 1;
    }

    SDL_GLContext gl_context = SDL_GL_CreateContext(window);
    if (!gl_context) {
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    SDL_GL_MakeCurrent(window, gl_context);
    SDL_GL_SetSwapInterval(1);

    g_dpi_scale = QuerySdlDpiScale(window);
    SetWindowCompactMode(window, g_compact_mode, true);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr;

    SetupFonts(io, g_dpi_scale);
    ApplyTheme(g_dpi_scale, g_active_ui_theme);

    ImGui_ImplSDL2_InitForOpenGL(window, gl_context);
    ImGui_ImplOpenGL3_Init(glsl_version);

    UiManager ui_mgr(config_path, false, static_cast<void*>(window));
    if (on_saved) {
        ui_mgr.SetOnSavedCallback(on_saved);
    }

    bool done = false;
    int active_frames = 6; // Render initial frames for layout/font settle
    while (!done && !g_close_requested) {
        SDL_Event event;
        if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) {
            if (SDL_WaitEventTimeout(&event, 100)) {
                ImGui_ImplSDL2_ProcessEvent(&event);
                if (event.type == SDL_QUIT ||
                    (event.type == SDL_WINDOWEVENT &&
                     event.window.event == SDL_WINDOWEVENT_CLOSE &&
                     event.window.windowID == SDL_GetWindowID(window))) {
                    done = true;
                }
                active_frames = 4;
            }
            continue;
        }

        // Event-driven sleep when idle so software/Wayland GL stays ~0% CPU.
        if (active_frames <= 0) {
            if (SDL_WaitEventTimeout(&event, 100)) {
                ImGui_ImplSDL2_ProcessEvent(&event);
                if (event.type == SDL_QUIT ||
                    (event.type == SDL_WINDOWEVENT &&
                     event.window.event == SDL_WINDOWEVENT_CLOSE &&
                     event.window.windowID == SDL_GetWindowID(window))) {
                    done = true;
                }
                active_frames = 4;
            } else {
                // Periodic wakeup (10 Hz) to check external config file changes.
                active_frames = 1;
            }
        }

        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL2_ProcessEvent(&event);
            active_frames = 4;
            if (event.type == SDL_QUIT) {
                done = true;
            }
            if (event.type == SDL_WINDOWEVENT &&
                event.window.event == SDL_WINDOWEVENT_CLOSE &&
                event.window.windowID == SDL_GetWindowID(window)) {
                done = true;
            }
        }
        if (done || g_close_requested) break;
        if (active_frames > 0) --active_frames;

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();

        ui_mgr.Render();

        ImGui::Render();
        glViewport(0, 0, static_cast<int>(io.DisplaySize.x * io.DisplayFramebufferScale.x),
                   static_cast<int>(io.DisplaySize.y * io.DisplayFramebufferScale.y));
        const ImVec4 cc = GetThemeClearColor();
        glClearColor(cc.x * cc.w, cc.y * cc.w, cc.z * cc.w, cc.w);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        SDL_GL_SwapWindow(window);
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();

    SDL_GL_DeleteContext(gl_context);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}

} // namespace vietflow
