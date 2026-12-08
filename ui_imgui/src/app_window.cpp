#include "app_window.h"
#include "constants.h"
#include "ui_manager.h"
#include "theme.h"

#include <d3d11.h>
#include <dwmapi.h>
#include <wincodec.h>
#include <imgui.h>
#include <imgui_impl_win32.h>
#include <imgui_impl_dx11.h>
#include <vector>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace vietflow {

static ID3D11Device*           g_pd3dDevice = nullptr;
static ID3D11DeviceContext*    g_pd3dDeviceContext = nullptr;
static IDXGISwapChain*         g_pSwapChain = nullptr;
static ID3D11RenderTargetView* g_mainRenderTargetView = nullptr;
static UINT                    g_ResizeWidth = 0, g_ResizeHeight = 0;
static float                   g_dpi_scale = 1.0f;
static bool                    g_ui_ready = false;
static bool                    g_compact_mode = true;
static int                     g_active_ui_theme = 0;

static constexpr float COMPACT_WIN_W = 560.0f;
static constexpr float COMPACT_WIN_H = 460.0f;
static constexpr float COMPACT_MIN_W = 530.0f;
static constexpr float COMPACT_MIN_H = 446.0f;

static constexpr float EXPANDED_WIN_W = 940.0f;
static constexpr float EXPANDED_WIN_H = 705.0f;
static constexpr float EXPANDED_MIN_W = 780.0f;
static constexpr float EXPANDED_MIN_H = 640.0f;

static UINT QueryWindowDpiOrDefault(HWND hwnd) {
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32 && hwnd) {
        typedef UINT(WINAPI* PFN_GetDpiForWindow)(HWND);
        auto pfn = (PFN_GetDpiForWindow)GetProcAddress(hUser32, "GetDpiForWindow");
        if (pfn) {
            UINT win_dpi = pfn(hwnd);
            if (win_dpi > 0) return win_dpi;
        }
    }
    return (UINT)(g_dpi_scale * 96.0f + 0.5f);
}

static void AdjustClientRectForDpi(RECT* rect, DWORD style, DWORD ex_style, UINT dpi) {
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32 && dpi > 0) {
        typedef BOOL(WINAPI* PFN_AdjustWindowRectExForDpi)(LPRECT, DWORD, BOOL, DWORD, UINT);
        auto pfn = (PFN_AdjustWindowRectExForDpi)GetProcAddress(hUser32, "AdjustWindowRectExForDpi");
        if (pfn && pfn(rect, style, FALSE, ex_style, dpi)) {
            return;
        }
    }
    AdjustWindowRectEx(rect, style, FALSE, ex_style);
}

void SyncWindowThemeChrome(HWND hwnd, int ui_theme) {
    g_active_ui_theme = ui_theme;
    if (!hwnd) return;
    BOOL dark_mode = ResolveIsDarkTheme(ui_theme) ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark_mode, sizeof(dark_mode));
}

void SetWindowCompactMode(HWND hwnd, bool compact, bool resize_window) {
    g_compact_mode = compact;
    if (!hwnd || !resize_window) return;

    const UINT win_dpi = QueryWindowDpiOrDefault(hwnd);
    const float scale = win_dpi > 0 ? ((float)win_dpi / 96.0f) : g_dpi_scale;
    const LONG target_client_w = (LONG)((compact ? COMPACT_WIN_W : EXPANDED_WIN_W) * scale + 0.5f);
    const LONG target_client_h = (LONG)((compact ? COMPACT_WIN_H : EXPANDED_WIN_H) * scale + 0.5f);
    RECT desired = { 0, 0, target_client_w, target_client_h };
    DWORD style = (DWORD)GetWindowLongW(hwnd, GWL_STYLE);
    DWORD ex_style = (DWORD)GetWindowLongW(hwnd, GWL_EXSTYLE);
    AdjustClientRectForDpi(&desired, style, ex_style, win_dpi);

    int new_w = desired.right - desired.left;
    int new_h = desired.bottom - desired.top;

    RECT cur = {};
    GetWindowRect(hwnd, &cur);
    // Anchor the right edge so the Expand/Compact toggle stays under the cursor.
    const int center_y = (cur.top + cur.bottom) / 2;
    int new_x = cur.right - new_w;
    int new_y = center_y - new_h / 2;

    MONITORINFO mi = { sizeof(mi) };
    if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) {
        if (new_x + new_w > mi.rcWork.right) new_x = mi.rcWork.right - new_w;
        if (new_y + new_h > mi.rcWork.bottom) new_y = mi.rcWork.bottom - new_h;
        if (new_x < mi.rcWork.left) new_x = mi.rcWork.left;
        if (new_y < mi.rcWork.top) new_y = mi.rcWork.top;
    }

    if (IsZoomed(hwnd) && compact) {
        ShowWindow(hwnd, SW_RESTORE);
    }
    SetWindowPos(hwnd, nullptr, new_x, new_y, new_w, new_h, SWP_NOZORDER | SWP_NOACTIVATE);

    // Guarantee exact client dimensions if Windows frame metrics differed
    RECT actual_client = {};
    if (GetClientRect(hwnd, &actual_client)) {
        const int diff_w = target_client_w - (actual_client.right - actual_client.left);
        const int diff_h = target_client_h - (actual_client.bottom - actual_client.top);
        if (diff_w != 0 || diff_h != 0) {
            new_w += diff_w;
            new_h += diff_h;
            SetWindowPos(hwnd, nullptr, new_x, new_y, new_w, new_h, SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }
}

static bool CreateRenderTarget() {
    ID3D11Texture2D* pBackBuffer = nullptr;
    HRESULT hr = g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer));
    if (FAILED(hr) || !pBackBuffer) return false;

    hr = g_pd3dDevice->CreateRenderTargetView(pBackBuffer, nullptr, &g_mainRenderTargetView);
    pBackBuffer->Release();
    return SUCCEEDED(hr) && g_mainRenderTargetView;
}

static void CleanupRenderTarget() {
    if (g_mainRenderTargetView) {
        g_mainRenderTargetView->Release();
        g_mainRenderTargetView = nullptr;
    }
}

static void CleanupDeviceD3D();

static bool CreateDeviceD3D(HWND hWnd) {
    DXGI_SWAP_CHAIN_DESC sd;
    ZeroMemory(&sd, sizeof(sd));
    sd.BufferCount = 2;
    sd.BufferDesc.Width = 0;
    sd.BufferDesc.Height = 0;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hWnd;
    sd.SampleDesc.Count = 1;
    sd.SampleDesc.Quality = 0;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    UINT createDeviceFlags = 0;
    D3D_FEATURE_LEVEL featureLevel;
    const D3D_FEATURE_LEVEL featureLevelArray[2] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0, };
    HRESULT res = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, createDeviceFlags,
                                               featureLevelArray, 2, D3D11_SDK_VERSION, &sd,
                                               &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    if (res == DXGI_ERROR_UNSUPPORTED) {
        res = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, createDeviceFlags,
                                           featureLevelArray, 2, D3D11_SDK_VERSION, &sd,
                                           &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    }
    if (res != S_OK) return false;

    if (!CreateRenderTarget()) {
        CleanupDeviceD3D();
        return false;
    }
    return true;
}

static void CleanupDeviceD3D() {
    CleanupRenderTarget();
    if (g_pSwapChain) { g_pSwapChain->Release(); g_pSwapChain = nullptr; }
    if (g_pd3dDeviceContext) { g_pd3dDeviceContext->Release(); g_pd3dDeviceContext = nullptr; }
    if (g_pd3dDevice) { g_pd3dDevice->Release(); g_pd3dDevice = nullptr; }
}

// Rebuild the font atlas and re-scale the style when the window moves to a
// monitor with a different DPI (Per-Monitor V2).
static void RebuildUiForDpi(float dpi_scale) {
    if (!g_ui_ready || !ImGui::GetCurrentContext() || !g_pd3dDevice) return;
    if (dpi_scale <= 0.0f) dpi_scale = 1.0f;

    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();
    SetupFonts(io, dpi_scale);

    ImGui_ImplDX11_InvalidateDeviceObjects();
    ImGui_ImplDX11_CreateDeviceObjects();
    ApplyTheme(dpi_scale, g_active_ui_theme);
}

static LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
        return true;

    switch (msg) {
        case WM_GETMINMAXINFO: {
            MINMAXINFO* mmi = (MINMAXINFO*)lParam;
            const UINT dpi = QueryWindowDpiOrDefault(hWnd);
            const float scale = dpi > 0 ? ((float)dpi / 96.0f) : g_dpi_scale;
            const float min_w = g_compact_mode ? COMPACT_MIN_W : EXPANDED_MIN_W;
            const float min_h = g_compact_mode ? COMPACT_MIN_H : EXPANDED_MIN_H;
            RECT r = { 0, 0, (LONG)(min_w * scale + 0.5f), (LONG)(min_h * scale + 0.5f) };
            AdjustClientRectForDpi(&r, WS_OVERLAPPEDWINDOW, 0, dpi);
            mmi->ptMinTrackSize.x = r.right - r.left;
            mmi->ptMinTrackSize.y = r.bottom - r.top;
            return 0;
        }
        case WM_SIZE:
            if (wParam == SIZE_MINIMIZED) return 0;
            g_ResizeWidth = (UINT)LOWORD(lParam);
            g_ResizeHeight = (UINT)HIWORD(lParam);
            return 0;
        case WM_DPICHANGED: {
            RECT* const prcNewWindow = (RECT*)lParam;
            SetWindowPos(hWnd, nullptr,
                prcNewWindow->left, prcNewWindow->top,
                prcNewWindow->right - prcNewWindow->left,
                prcNewWindow->bottom - prcNewWindow->top,
                SWP_NOZORDER | SWP_NOACTIVATE);

            float new_scale = (float)HIWORD(wParam) / 96.0f;
            if (new_scale <= 0.0f) new_scale = 1.0f;
            g_dpi_scale = new_scale;
            RebuildUiForDpi(new_scale);
            return 0;
        }
        case WM_SYSCOMMAND:
            if ((wParam & 0xfff0) == SC_KEYMENU) return 0; // Disable ALT application menu
            break;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

int RunAppWindow(const std::string& config_path, bool convert_mode, void (*on_saved)()) {
    // Enable Per-Monitor DPI Awareness v2
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32) {
        typedef BOOL(WINAPI* PFN_SetProcessDpiAwarenessContext)(DPI_AWARENESS_CONTEXT);
        auto pfn = (PFN_SetProcessDpiAwarenessContext)GetProcAddress(hUser32, "SetProcessDpiAwarenessContext");
        if (pfn) {
            pfn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        }
    }

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    int cx_icon = GetSystemMetrics(SM_CXICON);
    int cy_icon = GetSystemMetrics(SM_CYICON);
    int cx_smicon = GetSystemMetrics(SM_CXSMICON);
    int cy_smicon = GetSystemMetrics(SM_CYSMICON);

    HICON hIconBig = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, cx_icon, cy_icon, LR_DEFAULTCOLOR | LR_SHARED);
    HICON hIconSmall = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, cx_smicon, cy_smicon, LR_DEFAULTCOLOR | LR_SHARED);
    if (!hIconBig) {
        hIconBig = LoadIconW(nullptr, (LPCWSTR)IDI_APPLICATION);
        hIconSmall = hIconBig;
    }

    WNDCLASSEXW wc = {
        sizeof(wc), CS_CLASSDC, WndProc, 0L, 0L,
        hInst, hIconBig, nullptr, nullptr, nullptr,
        WINDOW_CLASS_UI, hIconSmall
    };
    RegisterClassExW(&wc);

    UINT dpi = 96;
    if (hUser32) {
        typedef UINT(WINAPI* PFN_GetDpiForSystem)();
        auto pfn = (PFN_GetDpiForSystem)GetProcAddress(hUser32, "GetDpiForSystem");
        if (pfn) {
            dpi = pfn();
        }
    }
    float dpi_scale = (float)dpi / 96.0f;
    if (dpi_scale <= 0.0f) dpi_scale = 1.0f;
    g_dpi_scale = dpi_scale;

    Config init_cfg;
    init_cfg.Load(config_path.empty() ? Config::GetDefaultConfigPath() : config_path);
    g_compact_mode = convert_mode ? false : init_cfg.compact_mode;
    g_active_ui_theme = init_cfg.ui_theme;

    RECT init_rect = {
        0,
        0,
        (LONG)((g_compact_mode ? COMPACT_WIN_W : EXPANDED_WIN_W) * dpi_scale + 0.5f),
        (LONG)((g_compact_mode ? COMPACT_WIN_H : EXPANDED_WIN_H) * dpi_scale + 0.5f)
    };
    AdjustClientRectForDpi(&init_rect, WS_OVERLAPPEDWINDOW, 0, dpi);
    const int init_w = init_rect.right - init_rect.left;
    const int init_h = init_rect.bottom - init_rect.top;

    // Center inside the primary monitor's work area (excludes taskbar) instead
    // of the full virtual screen, which is wrong on multi-monitor setups.
    POINT origin = { 0, 0 };
    MONITORINFO mi = { sizeof(mi) };
    int pos_x = 0;
    int pos_y = 0;
    if (GetMonitorInfoW(MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY), &mi)) {
        const int work_w = mi.rcWork.right - mi.rcWork.left;
        const int work_h = mi.rcWork.bottom - mi.rcWork.top;
        pos_x = mi.rcWork.left + (work_w - init_w) / 2;
        pos_y = mi.rcWork.top + (work_h - init_h) / 2;
    } else {
        pos_x = (GetSystemMetrics(SM_CXSCREEN) - init_w) / 2;
        pos_y = (GetSystemMetrics(SM_CYSCREEN) - init_h) / 2;
    }

    const wchar_t* window_title = WINDOW_TITLE_SETTINGS;

    HWND hwnd = CreateWindowW(wc.lpszClassName, window_title,
                              WS_OVERLAPPEDWINDOW, pos_x, pos_y, init_w, init_h,
                              nullptr, nullptr, wc.hInstance, nullptr);

    if (!hwnd) {
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return 1;
    }

    // Explicitly set Big & Small icons on window
    SendMessageW(hwnd, WM_SETICON, ICON_BIG, (LPARAM)hIconBig);
    SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)hIconSmall);

    // Query exact DPI for window if available and guarantee exact client rect
    if (hUser32) {
        typedef UINT(WINAPI* PFN_GetDpiForWindow)(HWND);
        auto pfn = (PFN_GetDpiForWindow)GetProcAddress(hUser32, "GetDpiForWindow");
        if (pfn) {
            UINT win_dpi = pfn(hwnd);
            if (win_dpi > 0) {
                dpi = win_dpi;
                dpi_scale = (float)dpi / 96.0f;
                g_dpi_scale = dpi_scale;
            }
        }
    }
    // Sync title bar light/dark mode and enforce exact DPI-scaled client area before D3D11 init
    SyncWindowThemeChrome(hwnd, g_active_ui_theme);
    SetWindowCompactMode(hwnd, g_compact_mode, true);

    if (!CreateDeviceD3D(hwnd)) {
        CleanupDeviceD3D();
        DestroyWindow(hwnd);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return 1;
    }

    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    // Do not drop imgui.ini next to the executable (may be read-only, e.g.
    // Program Files) and do not persist window/table state between launches.
    io.IniFilename = nullptr;

    SetupFonts(io, dpi_scale);
    ApplyTheme(dpi_scale, g_active_ui_theme);

    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);
    g_ui_ready = true;

    UiManager ui_mgr(config_path, convert_mode, (void*)hwnd);
    if (on_saved) {
        ui_mgr.SetOnSavedCallback(on_saved);
    }

    bool done = false;
    bool device_released = false;
    while (!done) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) {
                OutputDebugStringA("[VietFlow ImGui] WM_QUIT received, exiting loop\n");
                done = true;
            }
        }
        if (done) break;

        if (g_ResizeWidth != 0 && g_ResizeHeight != 0 && !device_released) {
            CleanupRenderTarget();
            HRESULT resize_hr = g_pSwapChain->ResizeBuffers(
                0, g_ResizeWidth, g_ResizeHeight, DXGI_FORMAT_UNKNOWN, 0);
            g_ResizeWidth = g_ResizeHeight = 0;
            if (FAILED(resize_hr) || !CreateRenderTarget()) {
                done = true;
                break;
            }
        }

        // While minimized there is no visible swap chain. Release the D3D11
        // device, swap chain and render target instead of just skipping frames;
        // recreate them when the window is restored.
        if (IsIconic(hwnd)) {
            if (!device_released) {
                g_ui_ready = false;
                ImGui_ImplDX11_Shutdown();
                CleanupDeviceD3D();
                device_released = true;
            }
            Sleep(16);
            continue;
        }

        if (device_released) {
            if (!CreateDeviceD3D(hwnd)) {
                CleanupDeviceD3D();
                done = true;
                break;
            }
            g_ResizeWidth = g_ResizeHeight = 0;
            ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);
            g_ui_ready = true;
            RebuildUiForDpi(g_dpi_scale);
            device_released = false;
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        ui_mgr.Render();

        ImGui::Render();
        const ImVec4 cc = GetThemeClearColor();
        const float clear_color[4] = { cc.x, cc.y, cc.z, cc.w };
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
        g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, clear_color);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        g_pSwapChain->Present(1, 0); // V-Sync enabled for 0% CPU idle
    }

    g_ui_ready = false;
    if (!device_released) {
        ImGui_ImplDX11_Shutdown();
    }
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    if (!device_released) {
        CleanupDeviceD3D();
    }
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);

    return 0;
}

static bool SaveBackbufferToPngWic(const std::string& output_png_path) {
    if (!g_pSwapChain || !g_pd3dDevice || !g_pd3dDeviceContext || output_png_path.empty()) {
        return false;
    }

    ID3D11Texture2D* backbuffer = nullptr;
    HRESULT hr = g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&backbuffer));
    if (FAILED(hr) || !backbuffer) return false;

    D3D11_TEXTURE2D_DESC desc = {};
    backbuffer->GetDesc(&desc);

    D3D11_TEXTURE2D_DESC staging_desc = desc;
    staging_desc.Usage = D3D11_USAGE_STAGING;
    staging_desc.BindFlags = 0;
    staging_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    staging_desc.MiscFlags = 0;

    ID3D11Texture2D* staging = nullptr;
    hr = g_pd3dDevice->CreateTexture2D(&staging_desc, nullptr, &staging);
    if (FAILED(hr) || !staging) {
        backbuffer->Release();
        return false;
    }

    g_pd3dDeviceContext->CopyResource(staging, backbuffer);
    backbuffer->Release();

    D3D11_MAPPED_SUBRESOURCE mapped = {};
    hr = g_pd3dDeviceContext->Map(staging, 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr)) {
        staging->Release();
        return false;
    }

    const UINT w = desc.Width;
    const UINT h = desc.Height;
    const UINT stride = w * 4;
    std::vector<BYTE> bgra(static_cast<size_t>(stride) * h);
    const BYTE* src_rows = static_cast<const BYTE*>(mapped.pData);
    for (UINT y = 0; y < h; ++y) {
        const BYTE* src = src_rows + static_cast<size_t>(y) * mapped.RowPitch;
        BYTE* dst = bgra.data() + static_cast<size_t>(y) * stride;
        for (UINT x = 0; x < w; ++x) {
            dst[x * 4 + 0] = src[x * 4 + 2]; // B
            dst[x * 4 + 1] = src[x * 4 + 1]; // G
            dst[x * 4 + 2] = src[x * 4 + 0]; // R
            dst[x * 4 + 3] = 255;            // Opaque A
        }
    }

    g_pd3dDeviceContext->Unmap(staging, 0);
    staging->Release();

    const int wide_len = MultiByteToWideChar(CP_UTF8, 0, output_png_path.c_str(), -1, nullptr, 0);
    if (wide_len <= 0) return false;
    std::wstring wide_path(static_cast<size_t>(wide_len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, output_png_path.c_str(), -1, wide_path.data(), wide_len);
    wide_path.resize(static_cast<size_t>(wide_len - 1));

    HRESULT com_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool com_inited = SUCCEEDED(com_hr);

    IWICImagingFactory* factory = nullptr;
    IWICStream* stream = nullptr;
    IWICBitmapEncoder* encoder = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    bool ok = false;

    hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr) && factory) {
        hr = factory->CreateStream(&stream);
    }
    if (SUCCEEDED(hr) && stream) {
        hr = stream->InitializeFromFilename(wide_path.c_str(), GENERIC_WRITE);
    }
    if (SUCCEEDED(hr) && factory) {
        hr = factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder);
    }
    if (SUCCEEDED(hr) && encoder && stream) {
        hr = encoder->Initialize(stream, WICBitmapEncoderNoCache);
    }
    if (SUCCEEDED(hr) && encoder) {
        hr = encoder->CreateNewFrame(&frame, nullptr);
    }
    if (SUCCEEDED(hr) && frame) {
        hr = frame->Initialize(nullptr);
    }
    if (SUCCEEDED(hr) && frame) {
        hr = frame->SetSize(w, h);
    }
    if (SUCCEEDED(hr) && frame) {
        WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
        hr = frame->SetPixelFormat(&fmt);
    }
    if (SUCCEEDED(hr) && frame) {
        hr = frame->WritePixels(h, stride, static_cast<UINT>(bgra.size()), bgra.data());
    }
    if (SUCCEEDED(hr) && frame) {
        hr = frame->Commit();
    }
    if (SUCCEEDED(hr) && encoder) {
        hr = encoder->Commit();
        ok = SUCCEEDED(hr);
    }

    if (frame) frame->Release();
    if (encoder) encoder->Release();
    if (stream) stream->Release();
    if (factory) factory->Release();
    if (com_inited) CoUninitialize();
    return ok;
}

int CaptureAppWindowScreenshot(const std::string& config_path,
                               const std::string& output_png_path,
                               bool compact_mode,
                               int ui_theme,
                               int ui_language) {
    if (output_png_path.empty()) return 1;

    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32) {
        typedef BOOL(WINAPI* PFN_SetProcessDpiAwarenessContext)(DPI_AWARENESS_CONTEXT);
        auto pfn = (PFN_SetProcessDpiAwarenessContext)GetProcAddress(hUser32, "SetProcessDpiAwarenessContext");
        if (pfn) pfn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }

    WNDCLASSEXW wc = {
        sizeof(wc), CS_CLASSDC, WndProc, 0L, 0L,
        GetModuleHandleW(nullptr), nullptr, nullptr,
        nullptr, nullptr, L"VietFlow_Screenshot_Class", nullptr
    };
    RegisterClassExW(&wc);

    // Render at crisp 1.5x HiDPI scale regardless of host monitor scaling
    const float dpi_scale = 1.5f;
    g_dpi_scale = dpi_scale;
    g_compact_mode = compact_mode;
    g_active_ui_theme = ui_theme;

    const int client_w = static_cast<int>((compact_mode ? COMPACT_WIN_W : EXPANDED_WIN_W) * dpi_scale + 0.5f);
    const int client_h = static_cast<int>((compact_mode ? COMPACT_WIN_H : EXPANDED_WIN_H) * dpi_scale + 0.5f);

    // Hidden borderless popup guarantees exact client_w x client_h without flashing on screen
    HWND hwnd = CreateWindowW(wc.lpszClassName, WINDOW_TITLE_SETTINGS,
                              WS_POPUP, -32000, -32000, client_w, client_h,
                              nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) {
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return 1;
    }

    if (!CreateDeviceD3D(hwnd)) {
        CleanupDeviceD3D();
        DestroyWindow(hwnd);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return 1;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(static_cast<float>(client_w), static_cast<float>(client_h));

    SetupFonts(io, dpi_scale);
    ApplyTheme(dpi_scale, ui_theme);

    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);
    g_ui_ready = true;

    UiManager ui_mgr(config_path, false, nullptr);
    ui_mgr.ApplyPreviewOverrides(compact_mode, ui_theme, ui_language);

    // Render 3 frames so ImGui auto-sizing, fonts, and layout settle completely
    for (int frame_idx = 0; frame_idx < 3; ++frame_idx) {
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        io.DisplaySize = ImVec2(static_cast<float>(client_w), static_cast<float>(client_h));
        ImGui::NewFrame();

        ui_mgr.Render();

        ImGui::Render();
        const ImVec4 cc = GetThemeClearColor();
        const float clear_color[4] = { cc.x, cc.y, cc.z, cc.w };
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
        g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, clear_color);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_pd3dDeviceContext->Flush();
    }

    const bool saved = SaveBackbufferToPngWic(output_png_path);

    g_ui_ready = false;
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    CleanupDeviceD3D();
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);

    return saved ? 0 : 1;
}

} // namespace vietflow
