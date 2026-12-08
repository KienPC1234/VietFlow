#include "ui_manager.h"
#include "app_window.h"
#include "constants.h"
#include "theme.h"
#include <imgui.h>
#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#else
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>

#ifndef VIETFLOW_VERSION
#define VIETFLOW_VERSION "0.1.0"
#endif

#ifdef _WIN32
extern "C" void vf_play_notification_sound();
extern "C" bool vf_is_tsf_present();
extern "C" bool vf_is_tsf_registered();
extern "C" bool vf_register_tsf();
extern "C" bool vf_unregister_tsf();
extern "C" bool vf_reinstall_tsf();
#endif
extern "C" size_t vf_english_keywords(uint8_t* out, size_t out_cap);

namespace vietflow {

static std::vector<std::string> LoadDefaultEnglishKeywords() {
    const size_t needed = vf_english_keywords(nullptr, 0);
    if (needed == 0) return {};

    std::string buffer(needed, '\0');
    vf_english_keywords(reinterpret_cast<uint8_t*>(&buffer[0]), buffer.size());

    std::vector<std::string> words;
    size_t start = 0;
    while (start < buffer.size()) {
        size_t end = buffer.find('\n', start);
        if (end == std::string::npos) end = buffer.size();
        if (end > start) words.push_back(buffer.substr(start, end - start));
        start = end + 1;
    }
    std::sort(words.begin(), words.end());
    words.erase(std::unique(words.begin(), words.end()), words.end());
    return words;
}

static std::string TrimLower(const char* text) {
    if (!text) return {};
    std::string out;
    out.reserve(strlen(text));
    for (const char* p = text; *p; ++p) {
        unsigned char c = (unsigned char)*p;
        if (std::isspace(c)) continue;
        out.push_back((char)std::tolower(c));
    }
    return out;
}

// Lowercase ASCII without invoking std::tolower on negative UTF-8 bytes.
static void LowerAsciiInPlace(std::string& value) {
    for (char& c : value) {
        c = (char)std::tolower((unsigned char)c);
    }
}

static bool ContainsWord(const std::vector<std::string>& words, const std::string& word) {
    return std::find(words.begin(), words.end(), word) != words.end();
}

static void SortUnique(std::vector<std::string>& words) {
    std::sort(words.begin(), words.end());
    words.erase(std::unique(words.begin(), words.end()), words.end());
}

static std::string TrimString(const std::string& text) {
    size_t start = 0;
    while (start < text.size() && std::isspace((unsigned char)text[start])) ++start;
    size_t end = text.size();
    while (end > start && std::isspace((unsigned char)text[end - 1])) --end;
    return text.substr(start, end - start);
}

static bool ParseMacroLine(const std::string& raw, std::string& key, std::string& value) {
    std::string line = TrimString(raw);
    if (line.empty() || line[0] == '#') return false;
    size_t split = line.find("||");
    if (split == std::string::npos) split = line.find('\t');
    if (split == std::string::npos) split = line.find('=');
    if (split == std::string::npos) split = line.find(':');
    if (split == std::string::npos) split = line.find(',');
    if (split == std::string::npos) return false;
    key = TrimString(line.substr(0, split));
    LowerAsciiInPlace(key);
    value = TrimString(line.substr(split + (line.compare(split, 2, "||") == 0 ? 2 : 1)));
    return !key.empty() && !value.empty();
}

static long long ConfigMtime(const std::string& path) {
    std::error_code ec;
    const auto t = std::filesystem::last_write_time(path, ec);
    if (ec) return 0;
    return static_cast<long long>(t.time_since_epoch().count());
}

static void CopyStrToBuf(char* dst, size_t dst_size, const std::string& src) {
    if (!dst || dst_size == 0) return;
    const size_t n = (std::min)(src.size(), dst_size - 1);
    std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

#ifndef _WIN32
static void LinuxOpenPathOrUrl(const std::string& target) {
    if (target.empty()) return;
    const pid_t pid = fork();
    if (pid < 0) return;
    if (pid == 0) {
        setsid();
        const pid_t grand = fork();
        if (grand == 0) {
            const int dev_null = open("/dev/null", O_RDWR);
            if (dev_null >= 0) {
                dup2(dev_null, STDIN_FILENO);
                dup2(dev_null, STDOUT_FILENO);
                dup2(dev_null, STDERR_FILENO);
                if (dev_null > STDERR_FILENO) close(dev_null);
            }
            const char* argv[] = {"xdg-open", target.c_str(), nullptr};
            execvp(argv[0], const_cast<char* const*>(argv));
            _exit(127);
        }
        _exit(0);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
}

static std::string RunZenityFileDialog(const std::vector<std::string>& args) {
    int fds[2] = {-1, -1};
    if (pipe2(fds, O_CLOEXEC) != 0) return {};
    const pid_t pid = fork();
    if (pid < 0) {
        close(fds[0]);
        close(fds[1]);
        return {};
    }
    if (pid == 0) {
        dup2(fds[1], STDOUT_FILENO);
        const int dev_null = open("/dev/null", O_RDWR);
        if (dev_null >= 0) {
            dup2(dev_null, STDIN_FILENO);
            dup2(dev_null, STDERR_FILENO);
            if (dev_null > STDERR_FILENO) close(dev_null);
        }
        close(fds[0]);
        close(fds[1]);
        std::vector<char*> argv;
        argv.reserve(args.size() + 1);
        for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);
        execvp(argv[0], argv.data());
        _exit(127);
    }
    close(fds[1]);
    std::string out;
    char buf[512];
    ssize_t n = 0;
    while ((n = read(fds[0], buf, sizeof(buf))) > 0) {
        out.append(buf, static_cast<size_t>(n));
    }
    close(fds[0]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) return {};
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out;
}
#endif

static void CloseUiWindow(void* hwnd) {
    if (!hwnd) return;
#ifdef _WIN32
    PostMessageW((HWND)hwnd, WM_CLOSE, 0, 0);
#else
    RequestAppWindowClose(hwnd);
#endif
}

#ifdef _WIN32
static std::string PickIconFile(const std::string& current, bool english) {
    OPENFILENAMEW ofn = { sizeof(ofn) };
    wchar_t file[MAX_PATH] = { 0 };
    if (!current.empty()) {
        MultiByteToWideChar(CP_UTF8, 0, current.c_str(), -1, file, MAX_PATH);
    }
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrFilter = english
        ? L"Icon files (*.ico;*.png)\0*.ico;*.png\0All files (*.*)\0*.*\0"
        : L"Biểu tượng (*.ico;*.png)\0*.ico;*.png\0Tất cả tập tin (*.*)\0*.*\0";
    ofn.nFilterIndex = 1;
    ofn.lpstrDefExt = L"ico";
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return {};

    const int len = WideCharToMultiByte(CP_UTF8, 0, file, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string path((size_t)len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, file, -1, &path[0], len, nullptr, nullptr);
    path.resize((size_t)len - 1);
    return path;
}
#endif

static std::string PickMacroFile(bool save, bool english) {
#ifdef _WIN32
    OPENFILENAMEW ofn = { sizeof(ofn) };
    wchar_t file[MAX_PATH] = { 0 };
    if (save) wcscpy_s(file, L"vietflow-macros.tsv");
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrFilter = english
        ? L"Macro list (*.tsv;*.txt;*.csv)\0*.tsv;*.txt;*.csv\0All files (*.*)\0*.*\0"
        : L"Danh sách gõ tắt (*.tsv;*.txt;*.csv)\0*.tsv;*.txt;*.csv\0Tất cả tập tin (*.*)\0*.*\0";
    ofn.nFilterIndex = 1;
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR |
                (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    const BOOL ok = save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn);
    if (!ok) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, file, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string path((size_t)len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, file, -1, &path[0], len, nullptr, nullptr);
    path.resize((size_t)len - 1);
    return path;
#else
    std::vector<std::string> args = {
        "zenity", "--file-selection",
        "--title", english ? (save ? "Export Macros" : "Import Macros")
                           : (save ? "Xuất danh sách gõ tắt" : "Nhập danh sách gõ tắt"),
        "--file-filter", "*.tsv *.txt *.csv"
    };
    if (save) {
        args.push_back("--save");
        args.push_back("--confirm-overwrite");
        args.push_back("--filename=vietflow-macros.tsv");
    }
    return RunZenityFileDialog(args);
#endif
}

static size_t ImportMacros(const std::string& path, std::map<std::string, std::string>& macros) {
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) return 0;
    size_t imported = 0;
    std::string line;
    while (std::getline(file, line)) {
        std::string key, value;
        if (!ParseMacroLine(line, key, value)) continue;
        macros[key] = value;
        ++imported;
    }
    return imported;
}

static size_t ExportMacros(const std::string& path, const std::map<std::string, std::string>& macros) {
    std::ofstream file(path, std::ios::binary);
    if (!file.is_open()) return 0;
    for (const auto& [key, value] : macros) {
        file << key << '\t' << value << '\n';
    }
    return macros.size();
}

// Returns 0 while waiting, 1 when a combination was captured, 2 on Esc.
static int PollHotkey(std::string& out) {
#ifdef _WIN32
    if (GetAsyncKeyState(VK_ESCAPE) & 0x8000) return 2;

    const bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
    const bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    const bool win = ((GetAsyncKeyState(VK_LWIN) & 0x8000) != 0) ||
                     ((GetAsyncKeyState(VK_RWIN) & 0x8000) != 0);

    struct KeyDef { int vk; const char* name; };
    static const KeyDef keys[] = {
        { VK_SPACE, "Space" }, { VK_CAPITAL, "CapsLock" }, { VK_TAB, "Tab" },
        { 0xC0, "~" },
        { VK_F1, "F1" }, { VK_F2, "F2" }, { VK_F3, "F3" }, { VK_F4, "F4" },
        { VK_F5, "F5" }, { VK_F6, "F6" }, { VK_F7, "F7" }, { VK_F8, "F8" },
        { VK_F9, "F9" }, { VK_F10, "F10" }, { VK_F11, "F11" }, { VK_F12, "F12" },
    };

    std::string key;
    for (const auto& def : keys) {
        if ((GetAsyncKeyState(def.vk) & 0x8000) != 0) {
            key = def.name;
            break;
        }
    }
    if (key.empty()) {
        for (int k = 'A'; k <= 'Z'; ++k) {
            if ((GetAsyncKeyState(k) & 0x8000) != 0) {
                key = std::string(1, (char)k);
                break;
            }
        }
    }
    if (key.empty()) {
        for (int k = '0'; k <= '9'; ++k) {
            if ((GetAsyncKeyState(k) & 0x8000) != 0) {
                key = std::string(1, (char)k);
                break;
            }
        }
    }
    if (key.empty()) return 0;

    out.clear();
    if (ctrl) out += "Ctrl + ";
    if (alt) out += "Alt + ";
    if (shift) out += "Shift + ";
    if (win) out += "Win + ";
    out += key;
    return 1;
#else
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) return 2;

    const ImGuiIO& io = ImGui::GetIO();
    const bool ctrl = io.KeyCtrl;
    const bool alt = io.KeyAlt;
    const bool shift = io.KeyShift;
    const bool win = io.KeySuper;

    struct KeyDef { ImGuiKey key; const char* name; };
    static const KeyDef keys[] = {
        { ImGuiKey_Space, "Space" }, { ImGuiKey_CapsLock, "CapsLock" }, { ImGuiKey_Tab, "Tab" },
        { ImGuiKey_GraveAccent, "~" },
        { ImGuiKey_F1, "F1" }, { ImGuiKey_F2, "F2" }, { ImGuiKey_F3, "F3" }, { ImGuiKey_F4, "F4" },
        { ImGuiKey_F5, "F5" }, { ImGuiKey_F6, "F6" }, { ImGuiKey_F7, "F7" }, { ImGuiKey_F8, "F8" },
        { ImGuiKey_F9, "F9" }, { ImGuiKey_F10, "F10" }, { ImGuiKey_F11, "F11" }, { ImGuiKey_F12, "F12" },
    };

    std::string key;
    for (const auto& def : keys) {
        if (ImGui::IsKeyPressed(def.key)) {
            key = def.name;
            break;
        }
    }
    if (key.empty()) {
        for (int i = 0; i < 26; ++i) {
            if (ImGui::IsKeyPressed(static_cast<ImGuiKey>(ImGuiKey_A + i))) {
                key = std::string(1, static_cast<char>('A' + i));
                break;
            }
        }
    }
    if (key.empty()) {
        for (int i = 0; i < 10; ++i) {
            if (ImGui::IsKeyPressed(static_cast<ImGuiKey>(ImGuiKey_0 + i))) {
                key = std::string(1, static_cast<char>('0' + i));
                break;
            }
        }
    }
    if (key.empty()) return 0;

    out.clear();
    if (ctrl) out += "Ctrl + ";
    if (alt) out += "Alt + ";
    if (shift) out += "Shift + ";
    if (win) out += "Win + ";
    out += key;
    return 1;
#endif
}

static std::vector<RunningApp> GetRunningApps() {
    std::vector<RunningApp> apps;
    std::map<std::string, std::string> seen;

#ifdef _WIN32
    EnumWindows([](HWND hwnd, LPARAM lParam) -> BOOL {
        if (!IsWindowVisible(hwnd)) return TRUE;
        int len = GetWindowTextLengthW(hwnd);
        if (len == 0) return TRUE;

        LONG ex_style = GetWindowLongW(hwnd, GWL_EXSTYLE);
        if (ex_style & WS_EX_TOOLWINDOW) return TRUE;

        wchar_t title[256] = { 0 };
        GetWindowTextW(hwnd, title, sizeof(title) / sizeof(title[0]) - 1);

        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid == 0) return TRUE;

        HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (hProc) {
            wchar_t full_path[MAX_PATH] = { 0 };
            DWORD size = MAX_PATH;
            if (QueryFullProcessImageNameW(hProc, 0, full_path, &size)) {
                std::filesystem::path fp(full_path);
                std::string exe = fp.filename().string();
                LowerAsciiInPlace(exe);

                if (exe != "explorer.exe" && exe != "taskmgr.exe") {
                    auto* map_ptr = reinterpret_cast<std::map<std::string, std::string>*>(lParam);
                    if (map_ptr->find(exe) == map_ptr->end()) {
                        int u8len = WideCharToMultiByte(CP_UTF8, 0, title, -1, nullptr, 0, nullptr, nullptr);
                        std::string u8title;
                        if (u8len > 1) {
                            u8title.resize((size_t)u8len);
                            WideCharToMultiByte(CP_UTF8, 0, title, -1, &u8title[0], u8len, nullptr, nullptr);
                            u8title.resize((size_t)u8len - 1);
                        }
                        (*map_ptr)[exe] = u8title;
                    }
                }
            }
            CloseHandle(hProc);
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&seen));
#else
    const uid_t my_uid = getuid();
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator("/proc", ec)) {
        if (!entry.is_directory(ec)) continue;
        const std::string name = entry.path().filename().string();
        if (name.empty() || !std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isdigit(c) != 0; })) {
            continue;
        }
        struct stat st {};
        if (stat(entry.path().c_str(), &st) != 0 || st.st_uid != my_uid) {
            continue;
        }
        std::string exe;
        std::error_code exe_ec;
        auto exe_target = std::filesystem::read_symlink(entry.path() / "exe", exe_ec);
        if (!exe_ec && !exe_target.empty()) {
            exe = exe_target.filename().string();
        }
        if (exe.empty()) {
            std::ifstream comm_file(entry.path() / "comm");
            if (!std::getline(comm_file, exe) || exe.empty()) continue;
        }
        LowerAsciiInPlace(exe);
        if (exe == "vietflow-settings" || exe == "fcitx5" || exe == "systemd" ||
            exe == "dbus-daemon" || exe == "bash" || exe == "sh" || exe == "zsh") {
            continue;
        }
        std::ifstream cmd_file(entry.path() / "cmdline", std::ios::binary);
        std::string cmdline((std::istreambuf_iterator<char>(cmd_file)), std::istreambuf_iterator<char>());
        for (char& ch : cmdline) {
            if (ch == '\0') ch = ' ';
        }
        cmdline = TrimString(cmdline);
        if (cmdline.size() > 96) {
            cmdline.resize(96);
            cmdline += "...";
        }
        if (seen.find(exe) == seen.end()) {
            seen[exe] = cmdline;
        }
    }
#endif

    for (const auto& [exe, title] : seen) {
        apps.push_back({ exe, title });
    }
    std::sort(apps.begin(), apps.end(), [](const RunningApp& a, const RunningApp& b) {
        return a.exe_name < b.exe_name;
    });
    return apps;
}

static bool CheckIsProcessElevated() {
#ifdef _WIN32
    BOOL elevated = FALSE;
    HANDLE hToken = NULL;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) {
        TOKEN_ELEVATION elevation;
        DWORD cbSize = sizeof(TOKEN_ELEVATION);
        if (GetTokenInformation(hToken, TokenElevation, &elevation, sizeof(elevation), &cbSize)) {
            elevated = (elevation.TokenIsElevated != 0);
        }
        CloseHandle(hToken);
    }
    return elevated != FALSE;
#else
    return true;
#endif
}

UiManager::UiManager(const std::string& config_path, bool convert_mode, void* hwnd)
    : config_path_(config_path.empty() ? Config::GetDefaultConfigPath() : config_path),
      hwnd_(hwnd),
      is_running_as_admin_(CheckIsProcessElevated()) {
    (void)convert_mode;
    config_.Load(config_path_);
    SyncTextBuffersFromConfig();
    english_defaults_ = LoadDefaultEnglishKeywords();
    last_config_mtime_ = ConfigMtime(config_path_);
    RefreshTsfState();
}

void UiManager::SyncTextBuffersFromConfig() {
    CopyStrToBuf(foreign_initials_buf_, sizeof(foreign_initials_buf_), config_.foreign_initials);
    CopyStrToBuf(hotkey_settings_buf_, sizeof(hotkey_settings_buf_), config_.hotkey_settings);
}

void UiManager::SaveConfig() {
    config_.foreign_initials = foreign_initials_buf_;
    config_.hotkey_settings = hotkey_settings_buf_;
    config_.Save(config_path_);
    last_config_mtime_ = ConfigMtime(config_path_);
    saved_toast_timer_ = 2.0f;
    if (on_saved_cb_) {
        on_saved_cb_();
    }
#ifdef _WIN32
    // Notify running daemon
    HWND hwnd = FindWindowW(WINDOW_CLASS_DAEMON, WINDOW_TITLE_DAEMON);
    if (hwnd) {
        PostMessageW(hwnd, WM_VF_RELOAD_CONFIG, 0, 0);
    }
#endif
}

void UiManager::ResetToDefaults() {
    const bool keep_compact = config_.compact_mode;
    config_ = Config();
    config_.compact_mode = keep_compact;
    CopyStrToBuf(foreign_initials_buf_, sizeof(foreign_initials_buf_), config_.foreign_initials);
    CopyStrToBuf(hotkey_settings_buf_, sizeof(hotkey_settings_buf_), config_.hotkey_settings);
    ApplyUserThemeAndMode(false);
    SaveConfig();
}

void UiManager::ApplyUserThemeAndMode(bool mode_changed) {
    ApplyTheme(UiScale(), config_.ui_theme);
    if (hwnd_) {
#ifdef _WIN32
        SyncWindowThemeChrome((HWND)hwnd_, config_.ui_theme);
        SetWindowCompactMode((HWND)hwnd_, config_.compact_mode, mode_changed);
#else
        SyncWindowThemeChrome(hwnd_, config_.ui_theme);
        SyncWindowTitle(hwnd_, config_.ui_language);
        SetWindowCompactMode(hwnd_, config_.compact_mode, mode_changed);
#endif
    }
}

static float g_page_scroll_overflow = 0.0f;

static void BeginPageScroll() {
    // Keep the tab bar and the Save button fixed; only the page body scrolls.
    // Use NoBackground so the outer WindowBg remains seamless edge-to-edge without a color cut.
    // A scrollbar is shown only when the page overflows noticeably; a marginal overflow
    // (a few pixels of padding) stays reachable via the mouse wheel without a distracting bar.
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoBackground;
    if (g_page_scroll_overflow <= Px(48.0f)) {
        flags |= ImGuiWindowFlags_NoScrollbar;
    }
    ImGui::BeginChild("##PageScroll", ImVec2(0.0f, 0.0f), false, flags);
}

static void EndPageScroll() {
    g_page_scroll_overflow = ImGui::GetScrollMaxY();
    ImGui::EndChild();
}

// TSF mode is defined by the Windows registration of the TIP alone: once the
// DLL is present and registered, it is active. There is no separate opt-in, so
// unregistering immediately restores the normal hook controls in the UI.
void UiManager::RefreshTsfState() {
#ifdef _WIN32
    tsf_present_ = vf_is_tsf_present();
    tsf_registered_ = tsf_present_ && vf_is_tsf_registered();
#else
    tsf_present_ = false;
    tsf_registered_ = false;
#endif
}

bool UiManager::TsfActive() const {
    return tsf_present_ && tsf_registered_;
}

// Small, consistent help marker used when a label needs more context than the
// space available on the row. Keep the visible label short; put the detail here.
static void HelpMarker(const char* text) {
    ImGui::TextDisabled("(?)");
    const ImGuiHoveredFlags hover_flags =
        ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled;
    if (ImGui::IsItemHovered(hover_flags)) {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.0f);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

static void SameLineHelp(const char* text) {
    ImGui::SameLine(0.0f, Px(6.0f));
    HelpMarker(text);
}

static bool CheckboxHelp(const char* label, bool* value, const char* help) {
    const bool changed = ImGui::Checkbox(label, value);
    if (help && help[0] &&
        ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.0f);
        ImGui::TextUnformatted(help);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
    return changed;
}

static void LabelHelp(const char* label, const char* help) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    SameLineHelp(help);
}

static void SectionHeaderHelp(const char* title, const char* help) {
    ImGui::Spacing();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(title);
    SameLineHelp(help);
    ImGui::Separator();
}

void UiManager::Render() {
    ImGuiIO& io = ImGui::GetIO();
    if (saved_toast_timer_ > 0.0f) {
        saved_toast_timer_ -= io.DeltaTime;
    }

    // Avoid polling the filesystem and TSF registry every frame.
    config_check_timer_ -= io.DeltaTime;
    if (config_check_timer_ <= 0.0f) {
        config_check_timer_ = 0.25f;
        // The daemon can change the same JSON file (hotkey/tray). Reload
        // external changes so an open settings window cannot overwrite them.
        const long long mtime = ConfigMtime(config_path_);
        if (mtime != 0 && last_config_mtime_ != 0 && mtime != last_config_mtime_ &&
            !recording_hotkey_ && recording_hotkey_target_ == 0) {
            Config fresh;
            if (fresh.Load(config_path_)) {
                const bool mode_changed = (fresh.compact_mode != config_.compact_mode);
                const bool theme_changed = (fresh.ui_theme != config_.ui_theme);
                config_ = std::move(fresh);
                SyncTextBuffersFromConfig();
                last_config_mtime_ = mtime;
                if (mode_changed || theme_changed) {
                    ApplyUserThemeAndMode(mode_changed);
                }
            }
        }
    }
    tsf_check_timer_ -= io.DeltaTime;
    if (tsf_check_timer_ <= 0.0f) {
        tsf_check_timer_ = 1.0f;
        RefreshTsfState();
    }

    ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);

    ImGuiWindowFlags window_flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Px(16.0f), Px(12.0f)));
    ImGui::Begin("VietFlowMainWindow", nullptr, window_flags);
    ImGui::PopStyleVar();

    // Global ESC key to save & dismiss window (when not actively capturing hotkeys or inside modal popups)
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        if (!recording_hotkey_ && recording_hotkey_target_ == 0 && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
            SaveConfig();
            CloseUiWindow(hwnd_);
        }
    }

    if (config_.compact_mode) {
        RenderCompact();
        RenderVniWarningModal();
        ImGui::End();
        return;
    }

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(NF_KEYBOARD " VietFlow " VIETFLOW_VERSION);
    ImGui::SameLine();
    ImGui::TextDisabled("%s", T("- Bộ gõ tiếng Việt", "- Vietnamese IME"));

    const char* save_btn_label = T(NF_SAVE " Lưu & Đóng (Esc)", NF_SAVE " Save & Close (Esc)");
    float save_btn_w = ImGui::CalcTextSize(save_btn_label).x + ImGui::GetStyle().FramePadding.x * 2.0f + Px(8.0f);

    const char* reset_btn_label = T(NF_CONVERT " Khôi phục gốc", NF_CONVERT " Reset Defaults");
    float reset_btn_w = ImGui::CalcTextSize(reset_btn_label).x + ImGui::GetStyle().FramePadding.x * 2.0f + Px(8.0f);

    const char* compact_btn_label = T("<< Thu gọn", "<< Compact");
    float compact_btn_w = ImGui::CalcTextSize(compact_btn_label).x + ImGui::GetStyle().FramePadding.x * 2.0f + Px(8.0f);

    float spacing = Px(8.0f);
    float total_btns_w = compact_btn_w + spacing + reset_btn_w + spacing + save_btn_w;
    float start_x = ImGui::GetWindowWidth() - total_btns_w - ImGui::GetStyle().WindowPadding.x;

    if (saved_toast_timer_ > 0.0f) {
        const char* saved_label = T(NF_CHECK " Đã lưu", NF_CHECK " Saved");
        float saved_w = ImGui::CalcTextSize(saved_label).x + Px(12.0f);
        ImGui::SameLine(start_x - saved_w - Px(8.0f));
        const ImVec4 ok_col = IsDarkTheme() ? ImVec4(0.32f, 0.86f, 0.48f, 1.0f) : ImVec4(0.08f, 0.52f, 0.22f, 1.0f);
        ImGui::TextColored(ok_col, "%s", saved_label);
        ImGui::SameLine(start_x);
    } else {
        ImGui::SameLine(start_x);
    }

    if (ImGui::Button(reset_btn_label, ImVec2(reset_btn_w, Px(30.0f)))) {
        ResetToDefaults();
    }

    ImGui::SameLine(0.0f, spacing);

    // Save & Apply button: saves configuration and dismisses UI window automatically
    const bool dark = IsDarkTheme();
    ImGui::PushStyleColor(ImGuiCol_Button, dark ? ImVec4(0.20f, 0.45f, 0.76f, 1.0f) : ImVec4(0.02f, 0.40f, 0.77f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, dark ? ImVec4(0.26f, 0.52f, 0.86f, 1.0f) : ImVec4(0.05f, 0.47f, 0.86f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, dark ? ImVec4(0.16f, 0.36f, 0.64f, 1.0f) : ImVec4(0.01f, 0.33f, 0.65f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.98f, 0.99f, 1.00f, 1.0f));
    if (ImGui::Button(save_btn_label, ImVec2(save_btn_w, Px(30.0f)))) {
        SaveConfig();
        CloseUiWindow(hwnd_);
    }
    ImGui::PopStyleColor(4);

    // Compact toggle sits at the far right, mirroring the Expand button position in compact mode.
    ImGui::SameLine(0.0f, spacing);
    if (ImGui::Button(compact_btn_label, ImVec2(compact_btn_w, Px(30.0f)))) {
        config_.compact_mode = true;
        ApplyUserThemeAndMode(true);
        SaveConfig();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", T("Chuyển về giao diện tối giản (như UniKey / EVKey).",
                                  "Switch to compact mode (like UniKey / EVKey)."));
    }

    ImGui::Spacing();

    // Native ImGui TabBar Navigation (6 clean tabs)
    ImGuiTabBarFlags tab_bar_flags = ImGuiTabBarFlags_FittingPolicyScroll;
    if (ImGui::BeginTabBar("MainTabs", tab_bar_flags)) {
        if (ImGui::BeginTabItem(T(NF_COG " Tổng quan###TabOverview", NF_COG " Overview###TabOverview"))) {
            BeginPageScroll();
            PageOverview();
            EndPageScroll();
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem(T(NF_KEYBOARD " Gõ tiếng Việt###TabTyping", NF_KEYBOARD " Typing###TabTyping"))) {
            BeginPageScroll();
            PageTyping();
            EndPageScroll();
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem(T(NF_GAMEPAD " Ứng dụng###TabApps", NF_GAMEPAD " Apps###TabApps"))) {
            BeginPageScroll();
            PageApps();
            EndPageScroll();
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem(T(NF_BOLT " Gõ tắt###TabMacros", NF_BOLT " Macros###TabMacros"))) {
            BeginPageScroll();
            PageMacros();
            EndPageScroll();
            ImGui::EndTabItem();
        }

#ifdef _WIN32
        if (ImGui::BeginTabItem(T(NF_PAINT " Biểu tượng###TabTrayIcon", NF_PAINT " Tray Icon###TabTrayIcon"))) {
            BeginPageScroll();
            PageTrayIcon();
            EndPageScroll();
            ImGui::EndTabItem();
        }
#endif

        if (ImGui::BeginTabItem(T(NF_INFO " Thông tin###TabAbout", NF_INFO " About###TabAbout"))) {
            BeginPageScroll();
            PageAbout();
            EndPageScroll();
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    RenderVniWarningModal();
    ImGui::End();
}

void UiManager::OnInputMethodChanged(int prev_method) {
    if (prev_method != 1 && config_.method == 1) {
        config_.auto_switch_by_typing = false;
        config_.auto_detect_game_mode = false;
    }
    SaveConfig();
}

void UiManager::HandleVniGuardedToggle(const char* label, bool* value, const char* help, int target_id) {
    if (CheckboxHelp(label, value, help)) {
        if (*value && config_.method == 1) {
            *value = false;
            vni_warn_target_ = target_id;
            open_vni_warn_popup_ = true;
        } else {
            SaveConfig();
        }
    }
}

void UiManager::RenderVniWarningModal() {
    const char* modal_title = T("Khuyến nghị cho kiểu gõ VNI###VniWarnModal", "Recommendation for VNI###VniWarnModal");
    if (open_vni_warn_popup_) {
        ImGui::OpenPopup(modal_title);
        open_vni_warn_popup_ = false;
    }

    ImGui::SetNextWindowSize(ImVec2(Px(440.0f), 0.0f), ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal(modal_title, nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove)) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + Px(400.0f));
        ImGui::TextUnformatted(T(
            "Kiểu gõ VNI dùng phím số (1-9) để bỏ dấu nên đã chống gõ nhầm tiếng Anh và phím WASD khi chơi game rất tốt.\n\n"
            "Không nên bật tính năng tự chuyển này vì không cần thiết và có thể làm gián đoạn thao tác gõ. Bạn vẫn muốn bật chứ?",
            "VNI uses number keys (1-9) for diacritics, so it already prevents accidental English/WASD typing corruption.\n\n"
            "Keeping this auto-switch off is recommended to avoid unnecessary interruptions. Enable anyway?"));
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        const float btn_w = Px(175.0f);
        if (ImGui::Button(T("Giữ tắt (Khuyến nghị)", "Keep Off (Recommended)"), ImVec2(btn_w, Px(30.0f)))) {
            vni_warn_target_ = 0;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine(0.0f, Px(10.0f));
        if (ImGui::Button(T("Vẫn bật", "Enable Anyway"), ImVec2(Px(120.0f), Px(30.0f)))) {
            if (vni_warn_target_ == 1) {
                config_.auto_switch_by_typing = true;
            } else if (vni_warn_target_ == 2) {
                config_.auto_detect_game_mode = true;
            }
            vni_warn_target_ = 0;
            SaveConfig();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

static std::string FormatHotkeyLabel(const std::string& mode) {
    if (mode == "CtrlShift") return "Ctrl + Shift";
    if (mode == "AltZ") return "Alt + Z";
    if (mode == "CtrlSpace") return "Ctrl + Space";
    if (mode == "ShiftSpace") return "Shift + Space";
    if (mode == "AltShift") return "Alt + Shift";
    if (mode == "CapsLock") return "Caps Lock";
    if (mode == "WinSpace") return "Win + Space";

    std::string result;
    for (size_t i = 0; i < mode.size(); ++i) {
        if (mode[i] == '+') {
            if (i > 0 && mode[i - 1] != ' ') result += " ";
            result += "+";
            if (i + 1 < mode.size() && mode[i + 1] != ' ') result += " ";
        } else {
            result += mode[i];
        }
    }
    return result;
}

void UiManager::RenderCompact() {
    const bool tsf_active = TsfActive();
    const bool dark = IsDarkTheme();

    // Reserve exact space at the bottom for EndChild spacing + Separator + Spacing + Action Buttons
    const float footer_btn_h = Px(32.0f);
    const float footer_reserve_h = footer_btn_h + ImGui::GetStyle().ItemSpacing.y * 3.0f + Px(6.0f);

    ImGui::BeginChild("##CompactBody", ImVec2(0.0f, -footer_reserve_h), false,
                      ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    // Top row: Brand + Language dropdown + Expand button (theme icon in bottom-right corner)
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(NF_KEYBOARD " VietFlow " VIETFLOW_VERSION);

    const char* expand_label = T(NF_COG " Mở rộng >>", NF_COG " Expand >>");
    const float expand_w = ImGui::CalcTextSize(expand_label).x + ImGui::GetStyle().FramePadding.x * 2.0f + Px(8.0f);
    const float lang_combo_w = Px(108.0f);
    const float top_gap = Px(8.0f);
    const float right_x = ImGui::GetWindowWidth() - expand_w - top_gap - lang_combo_w;
    ImGui::SameLine((std::max)(ImGui::GetCursorPosX() + Px(8.0f), right_x));
    ImGui::SetNextItemWidth(lang_combo_w);
    const char* compact_langs[] = { "Tiếng Việt", "English" };
    if (ImGui::Combo("##CompactLangCombo", &config_.ui_language, compact_langs, IM_ARRAYSIZE(compact_langs))) {
#ifndef _WIN32
        SyncWindowTitle(hwnd_, config_.ui_language);
#endif
        SaveConfig();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", T("Ngôn ngữ giao diện & menu khay hệ thống.",
                                  "UI & system tray context menu language."));
    }
    ImGui::SameLine(0.0f, top_gap);
    ImGui::PushStyleColor(ImGuiCol_Button, dark ? ImVec4(0.18f, 0.36f, 0.60f, 1.0f) : ImVec4(0.82f, 0.90f, 0.99f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, dark ? ImVec4(0.23f, 0.44f, 0.72f, 1.0f) : ImVec4(0.74f, 0.85f, 0.98f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, dark ? ImVec4(0.15f, 0.30f, 0.52f, 1.0f) : ImVec4(0.66f, 0.80f, 0.96f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Border, dark ? ImVec4(0.35f, 0.58f, 0.88f, 1.0f) : ImVec4(0.45f, 0.68f, 0.92f, 1.0f));
    if (ImGui::Button(expand_label, ImVec2(expand_w, Px(30.0f)))) {
        config_.compact_mode = false;
        ApplyUserThemeAndMode(true);
        SaveConfig();
    }
    ImGui::PopStyleColor(4);
    if (ImGui::IsItemHovered()) {
#ifdef _WIN32
        ImGui::SetTooltip("%s", T("Mở bảng điều khiển đầy đủ 6 tab: Gõ tắt, Loại trừ ứng dụng, TSF, Biểu tượng...",
                                  "Open full 6-tab panel: Macros, App Exclusions, TSF, Tray Icon..."));
#else
        ImGui::SetTooltip("%s", T("Mở bảng điều khiển đầy đủ 5 tab: Gõ tiếng Việt, Ứng dụng, Gõ tắt, Thông tin...",
                                  "Open full 5-tab panel: Typing, Apps, Macros, About..."));
#endif
    }

    ImGui::Spacing();

    // Card 1: Core Controls (Left: Charset, Input Method, Switch Key | Right: Big E/V Toggle)
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, Px(6.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Px(14.0f), Px(10.0f)));
    if (ImGui::BeginChild("##CompactControlsCard", ImVec2(0.0f, Px(136.0f)), true,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        const float ev_btn_w = Px(118.0f);
        const float ev_btn_h = Px(114.0f);
        const float card_gap = Px(12.0f);
        const float left_w = (std::max)(Px(220.0f), ImGui::GetContentRegionAvail().x - ev_btn_w - card_gap);

        ImGui::BeginChild("##CompactLeftControls", ImVec2(left_w, ev_btn_h), false,
                          ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        if (ImGui::BeginTable("CompactMainTable", 2, ImGuiTableFlags_None)) {
            ImGui::TableSetupColumn("Lbl", ImGuiTableColumnFlags_WidthFixed, Px(96.0f));
            ImGui::TableSetupColumn("Val", ImGuiTableColumnFlags_WidthStretch);

            ImGui::TableNextRow(ImGuiTableRowFlags_None, Px(36.0f));
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(T("Bảng mã:", "Charset:"));
            ImGui::TableSetColumnIndex(1);
            ImGui::SetNextItemWidth(-FLT_MIN);
            const char* charsets[] = {
                T("Unicode dựng sẵn", "Unicode (Precomposed)"),
                T("Unicode tổ hợp", "Unicode (Composite)"),
                "TCVN3 (ABC)",
                "VNI Windows"
            };
            if (ImGui::Combo("##CompactCharset", &config_.charset, charsets, IM_ARRAYSIZE(charsets))) {
                SaveConfig();
            }

            ImGui::TableNextRow(ImGuiTableRowFlags_None, Px(36.0f));
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(T("Kiểu gõ:", "Method:"));
            ImGui::TableSetColumnIndex(1);
            ImGui::SetNextItemWidth(-FLT_MIN);
            const char* methods[] = {
                "Telex", "VNI", "VIQR",
                T("Telex cơ bản", "Simple Telex"),
                T("Telex cơ bản 2", "Simple Telex 2"),
                "Telex + VNI"
            };
            const int prev_method = config_.method;
            if (ImGui::Combo("##CompactMethod", &config_.method, methods, IM_ARRAYSIZE(methods))) {
                OnInputMethodChanged(prev_method);
            }

            ImGui::TableNextRow(ImGuiTableRowFlags_None, Px(36.0f));
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(T("Phím chuyển:", "Switch Key:"));
            ImGui::TableSetColumnIndex(1);
            ImGui::BeginDisabled(tsf_active);
            const bool is_ctrl_shift = (config_.hotkey_mode == "CtrlShift");
            const bool is_alt_z = (config_.hotkey_mode == "AltZ");
            if (ImGui::RadioButton("CTRL + SHIFT", is_ctrl_shift)) {
                config_.hotkey_mode = "CtrlShift";
                SaveConfig();
            }
            ImGui::SameLine(0.0f, Px(12.0f));
            if (ImGui::RadioButton("ALT + Z", is_alt_z)) {
                config_.hotkey_mode = "AltZ";
                SaveConfig();
            }
            if (!is_ctrl_shift && !is_alt_z) {
                ImGui::SameLine(0.0f, Px(8.0f));
                HotkeyBadge(FormatHotkeyLabel(config_.hotkey_mode).c_str());
            }
            ImGui::EndDisabled();

            ImGui::EndTable();
        }
        ImGui::EndChild();

        ImGui::SameLine(0.0f, card_gap);

        // Big E / V Toggle Button on the right
        ImVec4 btn_bg, btn_hov, btn_act, btn_brd, btn_txt;
        const char* big_glyph = config_.enabled ? "V" : "E";
        const char* sub_label = config_.enabled ? T("Tiếng Việt", "Vietnamese") : T("Tiếng Anh", "English");
        if (tsf_active) {
            big_glyph = "V";
            sub_label = "TSF";
            btn_txt = ImVec4(0.99f, 0.99f, 1.00f, 1.0f);
            btn_bg  = ImVec4(0.14f, 0.44f, 0.76f, 1.0f);
            btn_hov = ImVec4(0.18f, 0.51f, 0.85f, 1.0f);
            btn_act = ImVec4(0.11f, 0.37f, 0.66f, 1.0f);
            btn_brd = ImVec4(0.38f, 0.68f, 0.98f, 1.0f);
        } else if (config_.enabled) {
            btn_txt = ImVec4(0.99f, 1.00f, 0.99f, 1.0f);
            btn_bg  = dark ? ImVec4(0.13f, 0.52f, 0.27f, 1.0f) : ImVec4(0.11f, 0.55f, 0.26f, 1.0f);
            btn_hov = dark ? ImVec4(0.17f, 0.61f, 0.32f, 1.0f) : ImVec4(0.14f, 0.63f, 0.31f, 1.0f);
            btn_act = dark ? ImVec4(0.10f, 0.44f, 0.22f, 1.0f) : ImVec4(0.09f, 0.46f, 0.21f, 1.0f);
            btn_brd = dark ? ImVec4(0.28f, 0.76f, 0.44f, 1.0f) : ImVec4(0.08f, 0.44f, 0.20f, 1.0f);
        } else {
            btn_txt = dark ? ImVec4(0.96f, 0.97f, 0.99f, 1.0f) : ImVec4(0.12f, 0.16f, 0.22f, 1.0f);
            btn_bg  = dark ? ImVec4(0.22f, 0.27f, 0.35f, 1.0f) : ImVec4(0.87f, 0.90f, 0.94f, 1.0f);
            btn_hov = dark ? ImVec4(0.28f, 0.34f, 0.44f, 1.0f) : ImVec4(0.80f, 0.85f, 0.91f, 1.0f);
            btn_act = dark ? ImVec4(0.18f, 0.22f, 0.29f, 1.0f) : ImVec4(0.74f, 0.80f, 0.88f, 1.0f);
            btn_brd = dark ? ImVec4(0.45f, 0.53f, 0.66f, 1.0f) : ImVec4(0.62f, 0.69f, 0.78f, 1.0f);
        }

        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, Px(8.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, btn_txt);
        ImGui::PushStyleColor(ImGuiCol_Button, btn_bg);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, btn_hov);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, btn_act);
        ImGui::PushStyleColor(ImGuiCol_Border, btn_brd);
        if (ImGui::Button("##CompactEVToggle", ImVec2(ev_btn_w, ev_btn_h)) && !tsf_active) {
            config_.enabled = !config_.enabled;
            SaveConfig();
#ifdef _WIN32
            if (config_.notification_sound) vf_play_notification_sound();
#endif
        }
        const ImVec2 ev_min = ImGui::GetItemRectMin();
        const ImVec2 ev_max = ImGui::GetItemRectMax();
        ImGui::PopStyleColor(5);
        ImGui::PopStyleVar();

        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", tsf_active
                                  ? T("Bộ gõ TSF đang hoạt động (dùng Win + Space để chuyển).",
                                      "TSF IME is active (use Win + Space to switch).")
                                  : T("Bấm để chuyển nhanh chế độ gõ Tiếng Việt [V] / Tiếng Anh [E].",
                                      "Click to toggle Vietnamese [V] / English [E] mode."));
        }

        ImDrawList* ev_dl = ImGui::GetWindowDrawList();
        const ImU32 ev_col = ImGui::ColorConvertFloat4ToU32(btn_txt);
        ImFont* big_font = TrayFont();
        if (big_font) {
            const float font_sz = Px(46.0f);
            const ImVec2 g_sz = big_font->CalcTextSizeA(font_sz, FLT_MAX, 0.0f, big_glyph);
            const ImVec2 g_pos(
                ev_min.x + (ev_btn_w - g_sz.x) * 0.5f,
                ev_min.y + Px(14.0f)
            );
            ev_dl->AddText(big_font, font_sz, g_pos, ev_col, big_glyph);
        } else {
            const ImVec2 g_sz = ImGui::CalcTextSize(big_glyph);
            ev_dl->AddText(ImVec2(ev_min.x + (ev_btn_w - g_sz.x) * 0.5f, ev_min.y + Px(28.0f)), ev_col, big_glyph);
        }
        const ImVec2 sub_sz = ImGui::CalcTextSize(sub_label);
        ev_dl->AddText(
            ImVec2(ev_min.x + (ev_btn_w - sub_sz.x) * 0.5f, ev_max.y - sub_sz.y - Px(14.0f)),
            ev_col,
            sub_label
        );
    }
    ImGui::EndChild();

    ImGui::Spacing();

    // Card 2: VietFlow Signature Smart Features & Essential Options
    const float smart_card_h = (std::max)(Px(150.0f), ImGui::GetContentRegionAvail().y);
    if (ImGui::BeginChild("##CompactSmartCard", ImVec2(0.0f, smart_card_h), true,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::TextDisabled("%s", T("Tính năng thông minh & Hệ thống", "Smart Features & System"));
        ImGui::Separator();
        ImGui::Spacing();

        if (ImGui::BeginTable("CompactCheckboxes", 2, ImGuiTableFlags_SizingStretchSame)) {
            ImGui::TableNextRow(ImGuiTableRowFlags_None, Px(34.0f));
            ImGui::TableSetColumnIndex(0);
            HandleVniGuardedToggle(T("Tự chuyển E/V khi gõ", "Auto E/V on Typing"), &config_.auto_switch_by_typing,
                                   T("Tự nhận diện từ tiếng Anh / tiếng Việt đang gõ để chuyển ngôn ngữ tức thì.",
                                     "Automatically detects English/Vietnamese words while typing and switches mode."), 1);
            ImGui::TableSetColumnIndex(1);
#ifdef _WIN32
            HandleVniGuardedToggle(T("Tự chuyển E khi chơi game", "Auto English in Games"), &config_.auto_detect_game_mode,
                                   T("Tự động chuyển sang [E] khi phát hiện game hoặc thao tác điều khiển WASD.",
                                     "Automatically switches to [E] when gaming or holding WASD movement keys."), 2);
#else
            if (CheckboxHelp(T("Đặt dấu oà, uỳ (kiểu mới)", "Modern Tone Style (oà, uỳ)"), &config_.modern_style,
                             T("Đặt dấu thanh trên nguyên âm sau (oà, uỳ thay vì òa, ùy).",
                               "Place tone marks on the second vowel (oà, uỳ instead of òa, ùy)."))) {
                SaveConfig();
            }
#endif

            ImGui::TableNextRow(ImGuiTableRowFlags_None, Px(34.0f));
            ImGui::TableSetColumnIndex(0);
            if (CheckboxHelp(T("Tự khôi phục tiếng Anh", "Auto-Restore English"), &config_.auto_restore,
                             T("Khôi phục nguyên bản phím bấm khi phát hiện từ tiếng Anh hoặc sai chính tả.",
                               "Restores raw keystrokes for English words or invalid Vietnamese syllables."))) {
                SaveConfig();
            }
            ImGui::TableSetColumnIndex(1);
            if (CheckboxHelp(T("Kiểm tra chính tả", "Spell Check"), &config_.spell_check,
                             T("Ngăn bỏ dấu sai âm vị tiếng Việt.",
                               "Prevents invalid Vietnamese tone/mark placement."))) {
                SaveConfig();
            }

            ImGui::TableNextRow(ImGuiTableRowFlags_None, Px(34.0f));
            ImGui::TableSetColumnIndex(0);
#ifdef _WIN32
            if (CheckboxHelp(T("Khởi động cùng Windows", "Start with Windows"), &config_.start_with_windows,
                             T("Tự động chạy VietFlow khi đăng nhập máy.",
                               "Automatically launch VietFlow when signing into Windows."))) {
                SaveConfig();
            }
#else
            if (CheckboxHelp(T("Cho phép gõ tự do", "Free Tone Placement"), &config_.free_marking,
                             T("Bỏ dấu tự do ở bất kỳ vị trí nào trong từ.",
                               "Allow typing tone and diacritic marks anywhere within a word."))) {
                SaveConfig();
            }
#endif
            ImGui::TableSetColumnIndex(1);
            if (CheckboxHelp(T("Bật gõ tắt (Macro)", "Enable Macros"), &config_.enable_macro,
                             T("Bật bảng gõ tắt (chỉnh danh sách trong nút Mở rộng >>).",
                               "Enable text expansion macros (configure via Expand >>)."))) {
                SaveConfig();
            }
            ImGui::EndTable();
        }

        // Bottom-right corner: Theme icon button (Sun / Moon / Auto)
        const float theme_btn_sz = Px(30.0f);
        const ImVec2 card_pad = ImGui::GetStyle().WindowPadding;
        ImGui::SetCursorPos(ImVec2(
            ImGui::GetWindowWidth() - card_pad.x - theme_btn_sz,
            ImGui::GetWindowHeight() - card_pad.y - theme_btn_sz
        ));
        if (ImGui::Button("##CompactThemeIcon", ImVec2(theme_btn_sz, theme_btn_sz))) {
            config_.ui_theme = (config_.ui_theme + 1) % 3;
            ApplyUserThemeAndMode(false);
            SaveConfig();
        }
        const ImVec2 tb_min = ImGui::GetItemRectMin();
        const ImVec2 tb_max = ImGui::GetItemRectMax();
        const ImVec2 tb_c((tb_min.x + tb_max.x) * 0.5f, (tb_min.y + tb_max.y) * 0.5f);
        ImDrawList* tb_dl = ImGui::GetWindowDrawList();
        const ImU32 icon_col = ImGui::GetColorU32(ImGuiCol_Text);
        const ImU32 bg_cut_col = ImGui::GetColorU32(
            ImGui::IsItemActive() ? ImGuiCol_ButtonActive
                                  : (ImGui::IsItemHovered() ? ImGuiCol_ButtonHovered : ImGuiCol_Button));
        const int theme_mode = std::clamp(config_.ui_theme, 0, 2);
        if (theme_mode == 2) {
            const float r_core = Px(4.0f);
            const float r_in = Px(6.2f);
            const float r_out = Px(8.6f);
            tb_dl->AddCircleFilled(tb_c, r_core, icon_col, 16);
            static const float kDirs[8][2] = {
                { 1.0f, 0.0f }, { 0.7071f, 0.7071f }, { 0.0f, 1.0f }, { -0.7071f, 0.7071f },
                { -1.0f, 0.0f }, { -0.7071f, -0.7071f }, { 0.0f, -1.0f }, { 0.7071f, -0.7071f }
            };
            for (const auto& d : kDirs) {
                tb_dl->AddLine(
                    ImVec2(tb_c.x + d[0] * r_in, tb_c.y + d[1] * r_in),
                    ImVec2(tb_c.x + d[0] * r_out, tb_c.y + d[1] * r_out),
                    icon_col, Px(1.6f));
            }
        } else if (theme_mode == 1) {
            const float r_moon = Px(6.8f);
            tb_dl->AddCircleFilled(tb_c, r_moon, icon_col, 20);
            tb_dl->AddCircleFilled(ImVec2(tb_c.x + Px(3.0f), tb_c.y - Px(2.2f)), r_moon * 0.85f, bg_cut_col, 20);
        } else {
            const float r_auto = Px(6.8f);
            tb_dl->AddCircle(tb_c, r_auto, icon_col, 20, Px(1.6f));
            tb_dl->PathClear();
            tb_dl->PathArcTo(tb_c, r_auto - Px(1.0f), 1.570796f, 4.712389f, 12);
            tb_dl->PathFillConvex(icon_col);
        }
        if (ImGui::IsItemHovered()) {
            const char* theme_tips[] = {
#ifdef _WIN32
                T("Giao diện: Tự động (theo Windows) - Bấm để chuyển", "Theme: System (Windows) - Click to switch"),
#else
                T("Giao diện: Tự động (theo hệ thống) - Bấm để chuyển", "Theme: System - Click to switch"),
#endif
                T("Giao diện: Tối - Bấm để chuyển", "Theme: Dark - Click to switch"),
                T("Giao diện: Sáng - Bấm để chuyển", "Theme: Light - Click to switch")
            };
            ImGui::SetTooltip("%s", theme_tips[theme_mode]);
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);

    ImGui::EndChild(); // ##CompactBody

    // Pinned Bottom Action Bar (always visible inside viewport)
    ImGui::Separator();
    ImGui::Spacing();

    if (ImGui::Button(T("Mặc định", "Defaults"), ImVec2(Px(100.0f), footer_btn_h))) {
        ResetToDefaults();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", T("Khôi phục cấu hình gốc.", "Reset settings to defaults."));
    }

#ifdef _WIN32
    if (!is_running_as_admin_) {
        ImGui::SameLine(0.0f, Px(8.0f));
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.68f, 0.41f, 0.08f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.78f, 0.49f, 0.11f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.56f, 0.34f, 0.06f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.88f, 0.60f, 0.20f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
        if (ImGui::Button(T(NF_BOLT " Chạy Admin", NF_BOLT " Run Admin"), ImVec2(Px(126.0f), footer_btn_h))) {
            HWND hwndDaemon = FindWindowW(WINDOW_CLASS_DAEMON, WINDOW_TITLE_DAEMON);
            if (hwndDaemon) {
                PostMessageW(hwndDaemon, WM_COMMAND, IDM_VF_RESTART_ADMIN, 0);
                CloseUiWindow(hwnd_);
            }
        }
        ImGui::PopStyleColor(5);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", T("Khởi động lại với quyền Administrator để gõ trong game và cửa sổ quyền cao.",
                                      "Restart as Administrator to type in elevated apps and games."));
        }
    }
#endif

    const float close_w = Px(148.0f);
    ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - close_w);
    ImGui::PushStyleColor(ImGuiCol_Button, dark ? ImVec4(0.16f, 0.46f, 0.80f, 1.0f) : ImVec4(0.02f, 0.40f, 0.77f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, dark ? ImVec4(0.22f, 0.53f, 0.88f, 1.0f) : ImVec4(0.05f, 0.47f, 0.86f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, dark ? ImVec4(0.13f, 0.38f, 0.68f, 1.0f) : ImVec4(0.01f, 0.33f, 0.65f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Border, dark ? ImVec4(0.36f, 0.66f, 0.98f, 1.0f) : ImVec4(0.02f, 0.34f, 0.68f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.99f, 0.99f, 1.00f, 1.0f));
    if (ImGui::Button(T("Lưu & Đóng (Esc)", "Save & Close (Esc)"), ImVec2(close_w, footer_btn_h))) {
        SaveConfig();
        CloseUiWindow(hwnd_);
    }
    ImGui::PopStyleColor(5);
}

void UiManager::PageOverview() {
    SectionHeader(T("Điều khiển", "Controls"));

    const bool tsf_active = TsfActive();
    LabelHelp(T("Trạng thái:", "Status:"),
              tsf_active
                  ? T("TSF IME đang kích hoạt: Windows quản lý chế độ gõ qua thanh ngôn ngữ hệ thống.",
                      "TSF IME is active: Windows manages input mode via the system language bar.")
                  : T("Áp dụng cho app không bị loại trừ. App đang focus có thể tạm tắt V/E theo danh sách Loại trừ.",
                      "Applies to non-excluded apps. The focused app may temporarily toggle V/E via the Exclusion list."));
    ImGui::SameLine(0.0f, Px(16.0f));

    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.99f, 0.99f, 1.00f, 1.0f));
    if (tsf_active) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.45f, 0.75f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.52f, 0.84f, 1.0f));
        ImGui::Button(T("[VIE] TSF IME đang bật (Windows quản lý)", "[VIE] TSF IME Active (Windows Managed)"), ImVec2(0.0f, Px(30.0f)));
        ImGui::PopStyleColor(2);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", T(
                "VietFlow TSF IME chuẩn Windows đang hoạt động.\nChuyển đổi bộ gõ qua phím Windows (Win + Space hoặc Alt + Shift).",
                "VietFlow native Windows TSF IME is active.\nSwitch input method using Windows shortcuts (Win + Space or Alt + Shift)."));
        }
    } else {
        const char* status_text = config_.enabled
            ? T("[V] Đang bật tiếng Việt", "[V] Vietnamese Enabled")
            : T("[E] Đang tắt tiếng Việt", "[E] English (Disabled)");
        ImVec4 status_col = config_.enabled ? ImVec4(0.16f, 0.56f, 0.28f, 1.0f) : ImVec4(0.36f, 0.40f, 0.48f, 1.0f);
        ImVec4 status_hov = config_.enabled ? ImVec4(0.20f, 0.64f, 0.33f, 1.0f) : ImVec4(0.43f, 0.48f, 0.57f, 1.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, status_col);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, status_hov);
        if (ImGui::Button(status_text, ImVec2(0.0f, Px(30.0f)))) {
            config_.enabled = !config_.enabled;
            SaveConfig();
#ifdef _WIN32
            if (config_.notification_sound) {
                vf_play_notification_sound();
            }
#endif
        }
        ImGui::PopStyleColor(2);
    }

#ifdef _WIN32
    // Administrator elevation status badge and 1-click relaunch button
    ImGui::SameLine(0.0f, Px(16.0f));
    if (is_running_as_admin_) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.46f, 0.27f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.18f, 0.52f, 0.31f, 1.0f));
        ImGui::Button(T("[Quyền Administrator]", "[Administrator]"), ImVec2(0.0f, Px(30.0f)));
        ImGui::PopStyleColor(2);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", T("Đang chạy với quyền Admin; gõ được trong cửa sổ admin và game.",
                                      "Running as Administrator; works in elevated apps and games."));
        }
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.62f, 0.39f, 0.10f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.74f, 0.47f, 0.13f, 1.0f));
        if (ImGui::Button(T(NF_BOLT " Chạy quyền Administrator", NF_BOLT " Run as Administrator"), ImVec2(0.0f, Px(30.0f)))) {
            HWND hwndDaemon = FindWindowW(WINDOW_CLASS_DAEMON, WINDOW_TITLE_DAEMON);
            if (hwndDaemon) {
                PostMessageW(hwndDaemon, WM_COMMAND, IDM_VF_RESTART_ADMIN, 0);
                CloseUiWindow(hwnd_);
            }
        }
        ImGui::PopStyleColor(2);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", T("Chạy lại với quyền Admin để gõ trong app admin và game.",
                                      "Restart as Administrator to type in elevated apps and games."));
        }
    }
#endif
    ImGui::PopStyleColor();

    ImGui::Spacing();

    static bool show_custom_hotkeys = false;

    if (ImGui::BeginTable("OverviewControlTable", 2, ImGuiTableFlags_None)) {
        ImGui::TableSetupColumn("LabelCol", ImGuiTableColumnFlags_WidthFixed, Px(125.0f));
        ImGui::TableSetupColumn("InputCol", ImGuiTableColumnFlags_WidthStretch);

        // Row 1: Bảng mã
        ImGui::TableNextRow(ImGuiTableRowFlags_None, Px(28.0f));
        ImGui::TableSetColumnIndex(0);
        LabelHelp(T("Bảng mã:", "Charset:"),
                  T("Unicode cho hầu hết ứng dụng hiện đại. TCVN3/VNI dành cho phần mềm cũ.",
                    "Unicode for most modern apps. TCVN3/VNI for legacy software."));
        ImGui::TableSetColumnIndex(1);
        ImGui::SetNextItemWidth(Px(280.0f));
        const char* charsets[] = {
            T("Unicode dựng sẵn", "Unicode (Precomposed)"),
            T("Unicode tổ hợp", "Unicode (Composite)"),
            "TCVN3 (ABC)",
            "VNI Windows"
        };
        if (ImGui::Combo("##CharsetCombo", &config_.charset, charsets, IM_ARRAYSIZE(charsets))) {
            SaveConfig();
        }

        // Row 2: Kiểu gõ
        ImGui::TableNextRow(ImGuiTableRowFlags_None, Px(28.0f));
        ImGui::TableSetColumnIndex(0);
        LabelHelp(T("Kiểu gõ:", "Method:"),
                  T("Telex dùng chữ cái (aa → â). VNI dùng số (a1 → á). VIQR dùng dấu câu. Telex cơ bản/2 ít tính năng hơn. Telex + VNI dùng được cả hai.",
                    "Telex uses letters (aa -> â). VNI uses digits (a1 -> á). VIQR uses punctuation. Simple Telex/2 has fewer shortcuts. Telex + VNI supports both."));
        ImGui::TableSetColumnIndex(1);
        ImGui::SetNextItemWidth(Px(280.0f));
        const char* methods[] = {
            "Telex", "VNI", "VIQR",
            T("Telex cơ bản", "Simple Telex"),
            T("Telex cơ bản 2", "Simple Telex 2"),
            "Telex + VNI"
        };
        const int prev_method = config_.method;
        if (ImGui::Combo("##MethodCombo", &config_.method, methods, IM_ARRAYSIZE(methods))) {
            OnInputMethodChanged(prev_method);
        }

        // Row 3: Phím chuyển
        ImGui::TableNextRow(ImGuiTableRowFlags_None, Px(28.0f));
        ImGui::TableSetColumnIndex(0);
        LabelHelp(T("Phím chuyển:", "Switch Key:"),
                  tsf_active
                      ? T("TSF IME đang bật: Windows quản lý phím chuyển ngôn ngữ (Win + Space / Alt + Shift).",
                          "TSF IME is active: Windows manages language switching (Win + Space / Alt + Shift).")
                      : T("Phím tắt chuyển đổi nhanh giữa tiếng Việt [V] và tiếng Anh [E].",
                          "Shortcut to toggle between Vietnamese [V] and English [E]."));
        ImGui::TableSetColumnIndex(1);
        ImGui::BeginDisabled(tsf_active);
        const bool is_ctrl_shift = (config_.hotkey_mode == "CtrlShift");
        const bool is_alt_z = (config_.hotkey_mode == "AltZ");

        if (ImGui::RadioButton("CTRL + SHIFT", is_ctrl_shift)) {
            config_.hotkey_mode = "CtrlShift";
            recording_hotkey_ = false;
            SaveConfig();
        }
        ImGui::SameLine(0.0f, Px(24.0f));
        if (ImGui::RadioButton("ALT + Z", is_alt_z)) {
            config_.hotkey_mode = "AltZ";
            recording_hotkey_ = false;
            SaveConfig();
        }
        ImGui::SameLine(0.0f, Px(24.0f));
        if (ImGui::SmallButton(show_custom_hotkeys ? T("Khác... ▲", "More... ▲") : T("Khác... ▼", "More... ▼"))) {
            show_custom_hotkeys = !show_custom_hotkeys;
        }
        if (!is_ctrl_shift && !is_alt_z) {
            ImGui::SameLine(0.0f, Px(10.0f));
            HotkeyBadge(FormatHotkeyLabel(config_.hotkey_mode).c_str());
        }
        ImGui::EndDisabled();

        ImGui::EndTable();
    }

    if (show_custom_hotkeys && !tsf_active) {
        ImGui::Spacing();
        ImGui::Indent(Px(16.0f));

        ImGui::TextDisabled("%s", T("Phím tắt thông dụng:", "Common Shortcuts:"));
        ImGui::Spacing();

        struct HotkeyPreset { const char* mode; const char* label; };
        HotkeyPreset presets[] = {
            {"CtrlShift", "Ctrl + Shift"},
            {"AltZ", "Alt + Z"},
            {"CtrlSpace", "Ctrl + Space"},
            {"ShiftSpace", "Shift + Space"},
            {"AltShift", "Alt + Shift"},
            {"CapsLock", "Caps Lock"},
            {"WinSpace", "Win + Space"}
        };

        for (int i = 0; i < IM_ARRAYSIZE(presets); ++i) {
            bool is_active = (config_.hotkey_mode == presets[i].mode || FormatHotkeyLabel(config_.hotkey_mode) == presets[i].label);
            if (is_active) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.45f, 0.76f, 1.00f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.52f, 0.84f, 1.00f));
                ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.40f, 0.75f, 1.00f, 1.00f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.99f, 0.99f, 1.00f, 1.00f));
            }

            float btn_w = ImGui::CalcTextSize(presets[i].label).x + ImGui::GetStyle().FramePadding.x * 2.0f + Px(16.0f);
            if (ImGui::Button(presets[i].label, ImVec2(btn_w, Px(30.0f)))) {
                config_.hotkey_mode = presets[i].mode;
                recording_hotkey_ = false;
                SaveConfig();
            }

            if (is_active) {
                ImGui::PopStyleColor(4);
            }

            if (i < IM_ARRAYSIZE(presets) - 1) {
                float next_btn_w = ImGui::CalcTextSize(presets[i + 1].label).x + ImGui::GetStyle().FramePadding.x * 2.0f + Px(16.0f);
                float next_right = (ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x)
                                 + Px(8.0f) + next_btn_w;
                if (next_right <= ImGui::GetWindowContentRegionMax().x) {
                    ImGui::SameLine(0.0f, Px(8.0f));
                }
            }
        }

        ImGui::Spacing();

        // Interactive Key Recorder
        if (recording_hotkey_) {
            std::string captured_hotkey;
            const int poll_res = PollHotkey(captured_hotkey);
            if (poll_res == 2) {
                recording_hotkey_ = false;
            } else if (poll_res == 1 && !captured_hotkey.empty()) {
                config_.hotkey_mode = captured_hotkey;
                recording_hotkey_ = false;
                SaveConfig();
            }

            std::string live_held;
            const ImGuiIO& io = ImGui::GetIO();
            if (io.KeyCtrl) live_held += "Ctrl + ";
            if (io.KeyAlt) live_held += "Alt + ";
            if (io.KeyShift) live_held += "Shift + ";
            if (io.KeySuper) live_held += "Win + ";

            std::string record_btn_label = std::string("[ ") + NF_BOLT +
                T(" Đang nghe: ", " Listening: ") +
                (live_held.empty() ? std::string(T("Bấm tổ hợp phím...", "Press shortcut...")) : live_held) +
                T(" (Esc: Hủy) ]", " (Esc: Cancel) ]");
            float btn_w = ImGui::CalcTextSize(record_btn_label.c_str()).x + ImGui::GetStyle().FramePadding.x * 2.0f + Px(20.0f);
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.70f, 0.20f, 0.20f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.80f, 0.25f, 0.25f, 1.0f));
            if (ImGui::Button(record_btn_label.c_str(), ImVec2(btn_w, Px(30.0f)))) {
                recording_hotkey_ = false;
            }
            ImGui::PopStyleColor(2);
        } else {
            const char* start_record_label = T(NF_COG " Ghi tổ hợp phím trực tiếp", NF_COG " Record Custom Shortcut");
            float btn_w = ImGui::CalcTextSize(start_record_label).x + ImGui::GetStyle().FramePadding.x * 2.0f + Px(20.0f);
            if (ImGui::Button(start_record_label, ImVec2(btn_w, Px(30.0f)))) {
                recording_hotkey_ = true;
            }
        }

        ImGui::Unindent(Px(16.0f));
        ImGui::Spacing();
    }

    SectionHeader(T("Tùy chọn gõ", "Typing Options"));
    if (ImGui::BeginTable("OverviewTypingOptions", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Col1", ImGuiTableColumnFlags_WidthStretch, 0.5f);
        ImGui::TableSetupColumn("Col2", ImGuiTableColumnFlags_WidthStretch, 0.5f);

        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        if (CheckboxHelp(T("Bật kiểm tra chính tả", "Enable Spell Check"), &config_.spell_check,
                         T("Tự động phát hiện từ sai cấu trúc tiếng Việt.",
                           "Automatically detect words that violate Vietnamese phonotactics."))) {
            SaveConfig();
        }
        ImGui::TableSetColumnIndex(1);
        if (CheckboxHelp(T("Cho phép gõ tự do", "Free Tone Placement"), &config_.free_marking,
                         T("Bỏ dấu tự do ở bất kỳ vị trí nào trong từ.",
                           "Allow typing tone and diacritic marks anywhere within a word."))) {
            SaveConfig();
        }

        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        if (CheckboxHelp(T("Tự động khôi phục từ tiếng Anh", "Auto-Restore English Words"), &config_.auto_restore,
                         T("Khôi phục nguyên dạng phím bấm khi phát hiện gõ từ tiếng Anh.",
                           "Restore raw keystrokes when an English word is detected."))) {
            SaveConfig();
        }
        ImGui::TableSetColumnIndex(1);
        if (CheckboxHelp(T("Đặt dấu oà, uỳ (kiểu mới)", "Modern Tone Style (oà, uỳ)"), &config_.modern_style,
                         T("Đặt dấu thanh trên nguyên âm sau (oà, uỳ thay vì òa, ùy).",
                           "Place tone marks on the second vowel (oà, uỳ instead of òa, ùy)."))) {
            SaveConfig();
        }

        ImGui::EndTable();
    }

    SectionHeader(T("Hệ thống", "System"));
    if (ImGui::BeginTable("OverviewSystemOptions", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Col1", ImGuiTableColumnFlags_WidthStretch, 0.5f);
        ImGui::TableSetupColumn("Col2", ImGuiTableColumnFlags_WidthStretch, 0.5f);

#ifdef _WIN32
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        if (CheckboxHelp(T("Khởi động cùng Windows", "Start with Windows"), &config_.start_with_windows,
                         T("Tự chạy VietFlow khi đăng nhập Windows.",
                           "Automatically launch VietFlow on Windows startup."))) {
            SaveConfig();
        }
        ImGui::TableSetColumnIndex(1);
        HandleVniGuardedToggle(T("Tự chuyển tiếng Anh khi chơi game", "Auto English in Games"), &config_.auto_detect_game_mode,
                               T("Tự động chuyển [E] khi phát hiện tiến trình game hoạt động.",
                                 "Automatically switch to [E] when a game or WASD movement is detected."), 2);

        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        if (CheckboxHelp(T("Âm thanh khi chuyển V/E", "Sound on V/E Switch"), &config_.notification_sound,
                         T("Phát tiếng nhẹ khi chuyển V/E bằng phím tắt hoặc biểu tượng khay.",
                           "Play a subtle sound when toggling V/E via shortcut or tray icon."))) {
            SaveConfig();
            if (config_.notification_sound) {
                vf_play_notification_sound();
            }
        }
        ImGui::TableSetColumnIndex(1);
        if (CheckboxHelp(T("Tạm dừng AutoSwitch sau chuyển thủ công", "Pause AutoSwitch after Manual Toggle"), &config_.pause_auto_after_manual,
                         T("Không tự chuyển lại [V] sau khi người dùng đã chủ động chuyển [E].",
                           "Pause auto-switching briefly after you manually switch to [E]."))) {
            SaveConfig();
        }

        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        bool warn_ime_conflict = !config_.suppress_ime_conflict_warning;
        if (CheckboxHelp(T("Cảnh báo khi chạy kèm bộ gõ khác", "Warn on Conflicting IME"), &warn_ime_conflict,
                         T("Hiện thông báo khi khởi động nếu phát hiện UniKey / EVKey đang chạy song song.",
                           "Show a startup warning if UniKey / EVKey is running alongside VietFlow."))) {
            config_.suppress_ime_conflict_warning = !warn_ime_conflict;
            SaveConfig();
        }
        ImGui::TableSetColumnIndex(1);
#else
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        if (CheckboxHelp(T("Tạm dừng AutoSwitch sau chuyển thủ công", "Pause AutoSwitch after Manual Toggle"), &config_.pause_auto_after_manual,
                         T("Không tự chuyển lại [V] trong 5 giây sau khi bạn chủ động chuyển [E].",
                           "Pause auto-switching for 5 seconds after you manually switch to [E]."))) {
            SaveConfig();
        }
        ImGui::TableSetColumnIndex(1);
#endif
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(T("Giao diện:", "Theme:"));
        ImGui::SameLine(0.0f, Px(8.0f));
        ImGui::SetNextItemWidth(Px(150.0f));
        const char* themes[] = {
#ifdef _WIN32
            T("Theo Windows", "System"),
#else
            T("Theo hệ thống", "System"),
#endif
            T("Tối dịu mắt", "Dark"),
            T("Sáng rõ nét", "Light")
        };
        if (ImGui::Combo("##UiThemeCombo", &config_.ui_theme, themes, IM_ARRAYSIZE(themes))) {
            ApplyUserThemeAndMode(false);
            SaveConfig();
        }
        ImGui::SameLine(0.0f, Px(10.0f));
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(T("Ngôn ngữ:", "Lang:"));
        ImGui::SameLine(0.0f, Px(6.0f));
        ImGui::SetNextItemWidth(Px(105.0f));
        const char* langs[] = { "Tiếng Việt", "English" };
        if (ImGui::Combo("##UiLangCombo", &config_.ui_language, langs, IM_ARRAYSIZE(langs))) {
#ifndef _WIN32
            SyncWindowTitle(hwnd_, config_.ui_language);
#endif
            SaveConfig();
        }

        ImGui::EndTable();
    }

#ifdef _WIN32
    SectionHeader(T("Phím tắt khác", "Other Shortcuts"));
    if (ImGui::BeginTable("OverviewOtherHotkeys", 2, ImGuiTableFlags_None)) {
        ImGui::TableSetupColumn("LabelCol", ImGuiTableColumnFlags_WidthFixed, Px(160.0f));
        ImGui::TableSetupColumn("InputCol", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableNextRow(ImGuiTableRowFlags_None, Px(28.0f));
        ImGui::TableSetColumnIndex(0);
        LabelHelp(T("Mở bảng điều khiển:", "Open Control Panel:"),
                  T("Bấm Ghi, nhấn tổ hợp (Esc hủy) hoặc gõ tay.",
                    "Click Record, press a key combo (Esc to cancel), or type manually."));
        ImGui::TableSetColumnIndex(1);
        ImGui::SetNextItemWidth(Px(210.0f));
        if (ImGui::InputText("##HotkeySettings", hotkey_settings_buf_, sizeof(hotkey_settings_buf_))) {
            config_.hotkey_settings = hotkey_settings_buf_;
            SaveConfig();
        }
        ImGui::SameLine(0.0f, Px(8.0f));
        if (ImGui::Button(recording_hotkey_target_ == 1 ? T(NF_BOLT " Đang nghe...", NF_BOLT " Listening...") : T(NF_COG " Ghi", NF_COG " Record"),
                          ImVec2(Px(110.0f), Px(30.0f)))) {
            recording_hotkey_target_ = (recording_hotkey_target_ == 1) ? 0 : 1;
        }
        if (recording_hotkey_target_ == 1) {
            std::string captured;
            const int result = PollHotkey(captured);
            if (result == 2) {
                recording_hotkey_target_ = 0;
            } else if (result == 1) {
                config_.hotkey_settings = captured;
                CopyStrToBuf(hotkey_settings_buf_, sizeof(hotkey_settings_buf_), captured);
                recording_hotkey_target_ = 0;
                SaveConfig();
            } else {
                ImGui::SameLine(0.0f, Px(10.0f));
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(ImVec4(0.95f, 0.55f, 0.30f, 1.0f),
                                   "%s", T("Nhấn tổ hợp phím (Esc hủy)...", "Press shortcut (Esc cancel)..."));
            }
        }
        ImGui::EndTable();
    }
#endif
}

void UiManager::PageTyping() {
    const bool tsf_active = TsfActive();
    bool open_english_dict_popup = false;

    const float panel_h = (std::max)(Px(380.0f), ImGui::GetContentRegionAvail().y);

    // Bố cục chia 2 bên kiểu UniKey: Trái = Tùy chọn gõ, Phải = Phương thức & Từ điển
    if (ImGui::BeginTable("TypingSplitLayout", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("LeftCol", ImGuiTableColumnFlags_WidthStretch, 0.48f);
        ImGui::TableSetupColumn("RightCol", ImGuiTableColumnFlags_WidthStretch, 0.52f);

        ImGui::TableNextRow();

        // ----------------- CỘT TRÁI: Tùy chọn gõ -----------------
        ImGui::TableSetColumnIndex(0);
        if (ImGui::BeginChild("TypingLeftPanel", ImVec2(0.0f, panel_h), true)) {
            ImGui::TextUnformatted(T("Tùy chọn gõ", "Typing Options"));
            ImGui::Separator();
            ImGui::Spacing();

            if (CheckboxHelp(T("Cho phép gõ tự do", "Free Tone Placement"), &config_.free_marking,
                             T("Cho phép gõ dấu thanh ở vị trí bất kỳ trong từ, không chỉ sau nguyên âm.",
                               "Allow typing tone and diacritic marks anywhere within a word."))) {
                SaveConfig();
            }
            if (CheckboxHelp(T("Đặt dấu oà, uỳ (kiểu mới)", "Modern Tone Style (oà, uỳ)"), &config_.modern_style,
                             T("Bật: oà, uỳ. Tắt: òa, ủy (kiểu cũ).",
                               "On: oà, uỳ. Off: òa, ủy (classic style)."))) {
                SaveConfig();
            }
            if (CheckboxHelp(T("Bật kiểm tra chính tả", "Enable Spell Check"), &config_.spell_check,
                             T("Tự động nhận diện và khôi phục khi từ sai cấu trúc chính tả tiếng Việt.",
                               "Automatically detect and restore syllables violating Vietnamese phonotactics."))) {
                SaveConfig();
            }
            if (CheckboxHelp(T("Sửa lỗi dính Shift", "Fix Sticky Shift"), &config_.fix_shift_lag,
                             T("Tự sửa chữ hoa sai do phím Shift bị kẹt (VIệt → Việt).",
                               "Automatically fix accidental second-letter capitalization (VIệt -> Việt)."))) {
                SaveConfig();
            }
            if (CheckboxHelp(T("Tự động khôi phục từ tiếng Anh", "Auto-Restore English Words"), &config_.auto_restore,
                             T("Khôi phục nguyên dạng phím bấm khi gõ sai dấu hoặc nhận diện từ tiếng Anh.",
                               "Restore raw keystrokes when an English word or invalid syllable is detected."))) {
                SaveConfig();
            }
            HandleVniGuardedToggle(T("Tự động chuyển E/V khi gõ", "Auto E/V on Typing"), &config_.auto_switch_by_typing,
                                   T("Tự động nhận diện từ tiếng Anh hoặc tiếng Việt khi gõ để chuyển đổi ngôn ngữ tức thì.",
                                     "Automatically detects English/Vietnamese words while typing and switches mode."), 1);
            if (CheckboxHelp(T("Tạm dừng AutoSwitch sau chuyển thủ công", "Pause AutoSwitch after Manual Toggle"), &config_.pause_auto_after_manual,
                             T("Khi bạn bấm phím tắt chuyển ngôn ngữ, tự động nhận diện sẽ tạm dừng 5 giây để tôn trọng thao tác của bạn.",
                               "Briefly pauses auto-switching after you manually toggle input mode."))) {
                SaveConfig();
            }

#ifdef _WIN32
            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            HandleVniGuardedToggle(T("Tự chuyển tiếng Anh khi chơi game", "Auto English in Games"), &config_.auto_detect_game_mode,
                                   T("Tự động chuyển sang [E] khi phát hiện thao tác điều khiển game (WASD, phím mũi tên).",
                                     "Automatically switches to [E] when gaming or holding WASD movement keys."), 2);
            if (CheckboxHelp(T("Tắt trong app không hỗ trợ Unicode", "Disable in Non-Unicode Apps"), &config_.disable_on_non_unicode_window,
                             T("Ví dụ VBA IDE. Bỏ chọn nếu ứng dụng vẫn nhận tiếng Việt tốt.",
                               "E.g. VBA IDE. Uncheck if the application handles Unicode properly."))) {
                SaveConfig();
            }
            if (CheckboxHelp(T("Tắt với bàn phím không phải US", "Disable on Non-US Layout"), &config_.disable_on_non_us_layout,
                             T("Tạm tắt tiếng Việt khi layout bàn phím không phải US để tránh gõ sai.",
                               "Temporarily disable Vietnamese when active Windows keyboard layout is not US."))) {
                SaveConfig();
            }
#endif
        }
        ImGui::EndChild();

        // ----------------- CỘT PHẢI: Phương thức & Từ điển -----------------
        ImGui::TableSetColumnIndex(1);
        if (ImGui::BeginChild("TypingRightPanel", ImVec2(0.0f, panel_h), true)) {
#ifdef _WIN32
            ImGui::TextUnformatted(T("Phương thức & Từ điển", "Injection & Dictionary"));
#else
            ImGui::TextUnformatted(T("Thời gian & Từ điển", "Timing & Dictionary"));
#endif
            ImGui::Separator();
            ImGui::Spacing();

            if (ImGui::BeginTable("TypingRightForm", 2, ImGuiTableFlags_None)) {
                ImGui::TableSetupColumn("LabelCol", ImGuiTableColumnFlags_WidthFixed, Px(165.0f));
                ImGui::TableSetupColumn("InputCol", ImGuiTableColumnFlags_WidthStretch);

#ifdef _WIN32
                // Row 1: Cách gửi phím
                ImGui::TableNextRow(ImGuiTableRowFlags_None, Px(28.0f));
                ImGui::TableSetColumnIndex(0);
                LabelHelp(T("Cách gửi phím:", "Key Injection:"),
                          T("Tự động là tốt nhất cho hầu hết ứng dụng. Scan-code dành cho game. An toàn gửi chậm hơn khi ứng dụng hay mất chữ.",
                            "Auto is best for most apps. Scan-code is for games. Safe mode sends slower for laggy apps."));
                ImGui::TableSetColumnIndex(1);
                const char* injection_modes[] = {
                    T("Tự động (Khuyên dùng)", "Auto (Recommended)"),
                    "Unicode",
                    T("Scan-code (game)", "Scan-code (Games)"),
                    T("An toàn (chậm)", "Safe (Slow)")
                };
                static const int injection_values[] = {0, 1, 2, 4};
                int injection_index = 0;
                for (int i = 0; i < IM_ARRAYSIZE(injection_values); ++i) {
                    if (injection_values[i] == config_.injection_mode) {
                        injection_index = i;
                        break;
                    }
                }
                ImGui::BeginDisabled(tsf_active);
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (ImGui::Combo("##InjectionMode", &injection_index, injection_modes, IM_ARRAYSIZE(injection_modes))) {
                    config_.injection_mode = injection_values[injection_index];
                    SaveConfig();
                }
                ImGui::EndDisabled();
                if (tsf_active && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ImGui::SetTooltip("%s", T("TSF đang quản lý cách gửi ký tự.", "TSF manages text injection."));
                }
#endif

                // Row 2: Thời gian chốt từ
                ImGui::TableNextRow(ImGuiTableRowFlags_None, Px(28.0f));
                ImGui::TableSetColumnIndex(0);
                LabelHelp(T("Chốt từ:", "Word Timeout:"),
                          T("Thời gian chờ giữa hai phím trước khi chốt từ. Mặc định 0 ms (Tắt / không giới hạn, giống UniKey).",
                            "Idle delay between keystrokes before committing a word. Default 0 ms (Off / unlimited, like UniKey)."));
                ImGui::TableSetColumnIndex(1);
                int timeout = (int)config_.typing_timeout_ms;
                ImGui::SetNextItemWidth(-FLT_MIN);
                const char* timeout_fmt = (timeout == 0) ? T("Tắt (không giới hạn)", "Off (Unlimited)") : "%d ms";
                if (ImGui::SliderInt("##TimeoutSlider", &timeout, 0, 10000, timeout_fmt)) {
                    config_.typing_timeout_ms = (uint64_t)timeout;
                    SaveConfig();
                }

                // Row 3: Phụ âm ngoại lai
                ImGui::TableNextRow(ImGuiTableRowFlags_None, Px(28.0f));
                ImGui::TableSetColumnIndex(0);
                LabelHelp(T("Phụ âm ngoại lai:", "Foreign Initials:"),
                          T("Các phụ âm này ở đầu từ sẽ không bị thêm dấu. Mặc định: fjwz.",
                            "Words starting with these letters skip Vietnamese diacritics. Default: fjwz."));
                ImGui::TableSetColumnIndex(1);
                ImGui::SetNextItemWidth(Px(88.0f));
                if (ImGui::InputText("##ForeignInitials", foreign_initials_buf_, sizeof(foreign_initials_buf_))) {
                    SaveConfig();
                }
                ImGui::SameLine(0.0f, Px(6.0f));
                ImGui::TextDisabled("(fjwz)");

                // Row 4: Từ điển tiếng Anh
                ImGui::TableNextRow(ImGuiTableRowFlags_None, Px(28.0f));
                ImGui::TableSetColumnIndex(0);
                LabelHelp(T("Từ điển Anh:", "English Dict:"),
                          T("Danh sách các từ tiếng Anh không bị thêm dấu khi gõ.",
                            "List of English keywords excluded from Vietnamese diacritics."));
                ImGui::TableSetColumnIndex(1);
                size_t custom_count = config_.english_keywords.size();
                size_t default_count = english_defaults_.size() - config_.english_keywords_removed.size();
                size_t total_count = custom_count + default_count;
                std::string dict_btn_label = std::string(T(NF_COG " Quản lý (", NF_COG " Manage (")) + std::to_string(total_count) + T(" từ)...", " words)...");
                if (ImGui::Button(dict_btn_label.c_str(), ImVec2(-FLT_MIN, Px(30.0f)))) {
                    open_english_dict_popup = true;
                }

                ImGui::EndTable();
            }

#ifdef _WIN32
            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            // Bộ gõ chuẩn TSF
            LabelHelp(T("Bộ gõ chuẩn TSF:", "Windows TSF IME:"),
                      T("Text Services Framework là chuẩn nhập liệu chính thức của Microsoft, gõ trực tiếp vào tài liệu không cần gửi phím xóa Backspace.",
                        "Text Services Framework is Microsoft's native IME API that edits text directly without Backspace injection."));
            ImGui::SameLine(0.0f, Px(8.0f));
            if (tsf_present_) {
                if (tsf_registered_) {
                    const ImVec4 active_col = IsDarkTheme() ? ImVec4(0.38f, 0.76f, 1.0f, 1.0f) : ImVec4(0.02f, 0.42f, 0.78f, 1.0f);
                    ImGui::TextColored(active_col, "%s", T("[Đang hoạt động]", "[Active]"));
                } else {
                    const ImVec4 warn_col = IsDarkTheme() ? ImVec4(0.90f, 0.65f, 0.22f, 1.0f) : ImVec4(0.72f, 0.42f, 0.04f, 1.0f);
                    ImGui::TextColored(warn_col, "%s", T("[Chưa đăng ký]", "[Not Registered]"));
                }

                ImGui::Spacing();
                const bool tsf_registered = tsf_registered_;
                const char* reg_btn_text = tsf_registered
                    ? T("Hủy đăng ký TSF", "Unregister TSF")
                    : T("Đăng ký TSF", "Register TSF");
                if (ImGui::Button(reg_btn_text, ImVec2(Px(140.0f), Px(30.0f)))) {
                    if (tsf_registered) {
                        if (vf_unregister_tsf()) {
                            tsf_registered_ = false;
                            config_.use_tsf = false;
                            SaveConfig();
                        }
                    } else if (vf_register_tsf()) {
                        tsf_registered_ = true;
                        config_.use_tsf = true;
                        SaveConfig();
                    }
                }
                ImGui::SameLine(0.0f, Px(8.0f));
                if (ImGui::Button(T("Cài lại TSF", "Reinstall TSF"), ImVec2(Px(110.0f), Px(30.0f)))) {
                    if (vf_reinstall_tsf()) {
                        tsf_registered_ = true;
                        config_.use_tsf = true;
                        SaveConfig();
                    }
                }
            } else {
                ImGui::TextDisabled("%s", T("Thiếu vietflow_tsf.dll", "Missing vietflow_tsf.dll"));
            }
#else
            (void)tsf_active;
            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();
            ImGui::TextDisabled("%s", T("Bộ gõ Linux: Fcitx5 (Wayland / X11) - tự động áp dụng khi lưu.",
                                        "Linux Backend: Fcitx5 (Wayland / X11) - applies immediately on save."));
#endif
        }
        ImGui::EndChild();

        ImGui::EndTable();
    }

    const char* dict_modal_title = T("Từ tiếng Anh###EnglishDictModal", "English Dictionary###EnglishDictModal");
    if (open_english_dict_popup) {
        ImGui::OpenPopup(dict_modal_title);
    }

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(Px(640.0f), Px(520.0f)), ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal(dict_modal_title, nullptr, ImGuiWindowFlags_NoResize)) {
        ImGui::TextDisabled("%s", T("Các từ trong danh sách này sẽ được giữ nguyên tiếng Anh (không thêm dấu) khi gõ.",
                                    "Words in this list are kept as literal English without Vietnamese diacritics."));
        ImGui::Spacing();

        ImGui::SetNextItemWidth(Px(220.0f));
        ImGui::InputTextWithHint("##EngFilter", T("Tìm từ...", "Search word..."), english_keyword_filter_, sizeof(english_keyword_filter_));
        ImGui::SameLine();

        size_t custom_count = config_.english_keywords.size();
        size_t default_count = english_defaults_.size() - config_.english_keywords_removed.size();
        size_t total_count = custom_count + default_count;

        std::string all_label = std::string(T("Tất cả (", "All (")) + std::to_string(total_count) + ")";
        std::string custom_label = std::string(T("Tự thêm (", "Custom (")) + std::to_string(custom_count) + ")";
        std::string default_label = std::string(T("Mặc định (", "Default (")) + std::to_string(default_count) + ")";

        if (ImGui::RadioButton(all_label.c_str(), english_filter_mode_ == 0)) {
            english_filter_mode_ = 0;
        }
        ImGui::SameLine();
        if (ImGui::RadioButton(custom_label.c_str(), english_filter_mode_ == 1)) {
            english_filter_mode_ = 1;
        }
        ImGui::SameLine();
        if (ImGui::RadioButton(default_label.c_str(), english_filter_mode_ == 2)) {
            english_filter_mode_ = 2;
        }

        ImGui::Spacing();

        struct KeywordItem {
            std::string word;
            bool is_custom;
            bool is_disabled;
        };
        std::vector<KeywordItem> display_list;

        if (english_filter_mode_ == 0 || english_filter_mode_ == 1) {
            for (const auto& w : config_.english_keywords) {
                display_list.push_back({w, true, false});
            }
        }
        if (english_filter_mode_ == 0 || english_filter_mode_ == 2) {
            for (const auto& w : english_defaults_) {
                bool is_disabled = ContainsWord(config_.english_keywords_removed, w);
                if (!is_disabled || english_filter_mode_ == 2) {
                    display_list.push_back({w, false, is_disabled});
                }
            }
        }
        std::sort(display_list.begin(), display_list.end(), [](const KeywordItem& a, const KeywordItem& b) {
            return a.word < b.word;
        });

        const std::string filter = TrimLower(english_keyword_filter_);
        if (ImGui::BeginTable("##EngListTable", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_ScrollY, ImVec2(0.0f, Px(270.0f)))) {
            ImGui::TableSetupColumn(T("Từ", "Word"), ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn(T("Loại", "Source"), ImGuiTableColumnFlags_WidthFixed, Px(100.0f));
            ImGui::TableSetupColumn(T("Thao tác", "Action"), ImGuiTableColumnFlags_WidthFixed, Px(80.0f));
            ImGui::TableHeadersRow();

            int shown = 0;
            for (const auto& item : display_list) {
                if (!filter.empty() && item.word.find(filter) == std::string::npos) continue;
                ++shown;
                ImGui::TableNextRow();
                ImGui::PushID(item.word.c_str());

                ImGui::TableSetColumnIndex(0);
                ImGui::AlignTextToFramePadding();
                if (item.is_disabled) {
                    ImGui::TextDisabled("%s", item.word.c_str());
                } else {
                    ImGui::TextUnformatted(item.word.c_str());
                }

                ImGui::TableSetColumnIndex(1);
                if (item.is_custom) {
                    const ImVec4 cust_col = IsDarkTheme() ? ImVec4(0.38f, 0.76f, 1.0f, 1.0f) : ImVec4(0.02f, 0.42f, 0.78f, 1.0f);
                    ImGui::TextColored(cust_col, "%s", T("[Tự thêm]", "[Custom]"));
                } else if (item.is_disabled) {
                    const ImVec4 dis_col = IsDarkTheme() ? ImVec4(0.85f, 0.45f, 0.45f, 1.0f) : ImVec4(0.70f, 0.20f, 0.20f, 1.0f);
                    ImGui::TextColored(dis_col, "%s", T("[Đã tắt]", "[Disabled]"));
                } else {
                    ImGui::TextDisabled("%s", T("[Mặc định]", "[Default]"));
                }

                ImGui::TableSetColumnIndex(2);
                if (item.is_custom) {
                    if (ImGui::SmallButton(T(NF_TRASH " Xóa", NF_TRASH " Delete"))) {
                        config_.english_keywords.erase(
                            std::remove(config_.english_keywords.begin(), config_.english_keywords.end(), item.word),
                            config_.english_keywords.end());
                        SaveConfig();
                    }
                } else {
                    if (item.is_disabled) {
                        if (ImGui::SmallButton(T("Bật lại", "Enable"))) {
                            config_.english_keywords_removed.erase(
                                std::remove(config_.english_keywords_removed.begin(), config_.english_keywords_removed.end(), item.word),
                                config_.english_keywords_removed.end());
                            SaveConfig();
                        }
                    } else {
                        if (ImGui::SmallButton(T("Tắt", "Disable"))) {
                            config_.english_keywords_removed.push_back(item.word);
                            SortUnique(config_.english_keywords_removed);
                            SaveConfig();
                        }
                    }
                }
                ImGui::PopID();
            }
            if (shown == 0) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::TextDisabled("%s", T("Không có từ phù hợp.", "No matching words."));
            }
            ImGui::EndTable();
        }

        ImGui::SetNextItemWidth(-Px(100.0f));
        ImGui::InputTextWithHint("##EngNew", T("Thêm từ (cách nhau bởi khoảng trắng hoặc phẩy)...", "Add words (space or comma separated)..."), new_english_kw_, sizeof(new_english_kw_));
        ImGui::SameLine();
        if (ImGui::Button(T(NF_PLUS " Thêm", NF_PLUS " Add"), ImVec2(Px(90.0f), Px(30.0f)))) {
            std::string input(new_english_kw_);
            std::vector<std::string> tokens;
            size_t pos = 0;
            while (pos < input.size()) {
                while (pos < input.size() && (input[pos] == ' ' || input[pos] == ',' || input[pos] == ';' || input[pos] == '\t' || input[pos] == '\n' || input[pos] == '\r')) {
                    ++pos;
                }
                if (pos >= input.size()) break;
                size_t next = pos;
                while (next < input.size() && input[next] != ' ' && input[next] != ',' && input[next] != ';' && input[next] != '\t' && input[next] != '\n' && input[next] != '\r') {
                    ++next;
                }
                tokens.push_back(input.substr(pos, next - pos));
                pos = next;
            }

            static const char* s_vn_collisions[] = {
                "an", "ba", "ca", "co", "da", "di", "do", "du", "em", "ha", "he",
                "la", "ma", "me", "mo", "mu", "na", "no", "nu", "on", "ra", "so",
                "ta", "ti", "to", "tu", "va", "ve", "xa", "xe", "xu", "cho", "con",
                "cua", "lam", "nam", "nha", "qua"
            };

            bool added_any = false;
            std::string warning;
            for (const auto& raw_token : tokens) {
                std::string token = TrimLower(raw_token.c_str());
                if (token.size() < 2 || token.size() > 32) continue;
                bool valid_chars = true;
                for (char ch : token) {
                    if (!std::isalnum(static_cast<unsigned char>(ch))) {
                        valid_chars = false;
                        break;
                    }
                }
                if (!valid_chars) continue;

                for (const char* vn : s_vn_collisions) {
                    if (token == vn) {
                        if (!warning.empty()) warning += ", ";
                        warning += "'" + token + "'";
                        break;
                    }
                }

                config_.english_keywords_removed.erase(
                    std::remove(config_.english_keywords_removed.begin(), config_.english_keywords_removed.end(), token),
                    config_.english_keywords_removed.end());

                if (!ContainsWord(english_defaults_, token) && !ContainsWord(config_.english_keywords, token)) {
                    config_.english_keywords.push_back(token);
                    added_any = true;
                }
            }

            if (!warning.empty()) {
                english_keyword_warning_ = std::string(T("Lưu ý: Từ ", "Note: ")) + warning +
                    T(" trùng với từ tiếng Việt thông dụng, có thể gây khó khăn khi gõ tiếng Việt.",
                      " collides with a common Vietnamese word and may affect Vietnamese typing.");
            } else {
                english_keyword_warning_.clear();
            }

            if (added_any || !tokens.empty()) {
                SortUnique(config_.english_keywords);
                new_english_kw_[0] = '\0';
                SaveConfig();
            }
        }

        if (!english_keyword_warning_.empty()) {
            ImGui::Spacing();
            ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.2f, 1.0f), "%s", english_keyword_warning_.c_str());
        }

        ImGui::Spacing();

        if (ImGui::Button(T("Khôi phục mặc định", "Restore Defaults"), ImVec2(Px(150.0f), Px(30.0f)))) {
            config_.english_keywords_removed.clear();
            english_keyword_warning_.clear();
            SaveConfig();
        }
        ImGui::SameLine();
        if (ImGui::Button(T("Xóa từ tự thêm", "Clear Custom"), ImVec2(Px(140.0f), Px(30.0f)))) {
            config_.english_keywords.clear();
            english_keyword_warning_.clear();
            SaveConfig();
        }
        ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - Px(80.0f));
        if (ImGui::Button(T("Đóng", "Close"), ImVec2(Px(80.0f), Px(30.0f)))) {
            english_keyword_warning_.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

#ifdef _WIN32
static ImVec4 HexToImVec4(const std::string& hex, const ImVec4& def_col) {
    if (hex.size() < 7 || hex[0] != '#') return def_col;
    unsigned int r = 255, g = 255, b = 255;
    if (sscanf_s(hex.c_str() + 1, "%02x%02x%02x", &r, &g, &b) == 3) {
        return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, 1.0f);
    }
    return def_col;
}

static std::string ImVec4ToHex(const ImVec4& col) {
    char buf[16];
    int r = (int)(col.x * 255.0f + 0.5f);
    int g = (int)(col.y * 255.0f + 0.5f);
    int b = (int)(col.z * 255.0f + 0.5f);
    r = std::clamp(r, 0, 255);
    g = std::clamp(g, 0, 255);
    b = std::clamp(b, 0, 255);
    snprintf(buf, sizeof(buf), "#%02X%02X%02X", r, g, b);
    return std::string(buf);
}

static void DrawTrayIconPreview(const char* letter, bool fill, const ImVec4& fill_col, bool border, const ImVec4& border_col) {
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    float size = Px(68.0f);
    ImVec2 p1(p0.x + size, p0.y + size);
    ImDrawList* draw_list = ImGui::GetWindowDrawList();

    // Background gray box mimicking Windows taskbar
    draw_list->AddRectFilled(p0, p1, IM_COL32(48, 50, 56, 255), 6.0f);
    draw_list->AddRect(p0, p1, IM_COL32(80, 84, 94, 255), 6.0f, 0, 1.0f);

    // Use the same merged V/E font as the native tray renderer. The normal UI
    // font is JetBrains Mono, so its V would not match the Montserrat V.
    ImFont* font = TrayFont();
    if (!font) font = ImGui::GetFont();
    float font_size = Px(42.0f);
    ImVec2 text_size = font->CalcTextSizeA(font_size, FLT_MAX, 0.0f, letter);
    ImVec2 text_pos(p0.x + (size - text_size.x) * 0.5f, p0.y + (size - text_size.y) * 0.5f);

    // Match the native renderer: with both options off it still draws the
    // fill; when only the border is on, the centre is transparent.
    const bool draw_fill = fill || !border;
    ImU32 col_border = border ? ImGui::ColorConvertFloat4ToU32(border_col) : IM_COL32(0, 0, 0, 0);
    ImU32 col_fill = draw_fill ? ImGui::ColorConvertFloat4ToU32(fill_col) : IM_COL32(0, 0, 0, 0);

    if (border) {
        const int radius = (int)(Px(2.0f) + 0.5f);
        for (int dx = -radius; dx <= radius; ++dx) {
            for (int dy = -radius; dy <= radius; ++dy) {
                if (dx != 0 || dy != 0) {
                    draw_list->AddText(font, font_size, ImVec2(text_pos.x + dx, text_pos.y + dy), col_border, letter);
                }
            }
        }
    }

    draw_list->AddText(font, font_size, text_pos, col_fill, letter);
    ImGui::Dummy(ImVec2(size, size));
}
#endif

void UiManager::PageMacros() {
    const bool tsf_active = TsfActive();
    SectionHeader(T("Gõ tắt (Macro)", "Text Macros"));
    if (CheckboxHelp(T("Bật gõ tắt", "Enable Macros"), &config_.enable_macro,
                     T("Thay từ tắt bằng nội dung đã định nghĩa khi gõ.",
                       "Expand defined macro triggers into full text while typing."))) {
        SaveConfig();
    }
    ImGui::BeginDisabled(!config_.enable_macro || tsf_active);
    if (CheckboxHelp(T("Bật gõ tắt trong chế độ [E] và app loại trừ", "Allow Macros in [E] Mode & Excluded Apps"),
                     &config_.allow_macro_when_disabled,
                     T("Khi bật, từ tắt vẫn hoạt động dù tiếng Việt đang tắt hoặc app nằm trong danh sách loại trừ. TSF hiện chưa hỗ trợ chế độ này.",
                       "When enabled, macros still expand in English [E] mode and excluded apps. Not yet supported in TSF mode."))) {
        SaveConfig();
    }
    if (tsf_active) {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", T("(Chưa hỗ trợ trong TSF)", "(Not supported in TSF)"));
    }
    ImGui::EndDisabled();

    if (ImGui::Button(T(NF_FOLDER " Nhập từ file...", NF_FOLDER " Import..."), ImVec2(0.0f, Px(30.0f)))) {
        std::string path = PickMacroFile(false, config_.ui_language == 1);
        if (!path.empty()) {
            size_t count = ImportMacros(path, config_.macros);
            if (count > 0) {
                SaveConfig();
                macro_status_msg_ = std::string(T("Đã nhập ", "Imported ")) + std::to_string(count) + T(" từ gõ tắt.", " macros.");
                macro_status_ok_ = true;
            } else {
                macro_status_msg_ = T("Không tìm thấy dòng gõ tắt hợp lệ trong file.", "No valid macro entries found in file.");
                macro_status_ok_ = false;
            }
        }
    }
    ImGui::SameLine();
    if (ImGui::Button(T(NF_SAVE " Xuất ra file...", NF_SAVE " Export..."), ImVec2(0.0f, Px(30.0f)))) {
        std::string path = PickMacroFile(true, config_.ui_language == 1);
        if (!path.empty()) {
            size_t count = ExportMacros(path, config_.macros);
            macro_status_msg_ = std::string(T("Đã xuất ", "Exported ")) + std::to_string(count) + T(" từ gõ tắt.", " macros.");
            macro_status_ok_ = count > 0;
        }
    }
    if (!macro_status_msg_.empty()) {
        ImGui::TextColored(
            macro_status_ok_ ? ImVec4(0.30f, 0.85f, 0.45f, 1.0f) : ImVec4(0.95f, 0.45f, 0.35f, 1.0f),
            "%s", macro_status_msg_.c_str());
    }
    ImGui::TextDisabled("%s", T("Mỗi dòng: từ tắt, Tab, nội dung thay thế.", "Each line: trigger, Tab, replacement text."));
    ImGui::SameLine();
    HelpMarker(T("Cũng chấp nhận dấu = hoặc || thay cho Tab.", "Also accepts = or || instead of Tab."));

    SectionHeader(T("Thêm từ tắt", "Add Macro"));
    ImGui::TextDisabled("%s", T("Ví dụ 'vn' -> 'Việt Nam'; gõ 'vn' + Space/Enter.", "Example 'vn' -> 'Việt Nam'; type 'vn' + Space/Enter."));
    ImGui::Spacing();

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(T("Từ tắt:", "Trigger:"));
    ImGui::SameLine(0.0f, Px(6.0f));
    ImGui::SetNextItemWidth(Px(105.0f));
    ImGui::InputTextWithHint("##MacroKey", "vn", new_macro_key_, sizeof(new_macro_key_));
    ImGui::SameLine(0.0f, Px(12.0f));
    ImGui::TextUnformatted(T("Thay thế:", "Replace:"));
    ImGui::SameLine(0.0f, Px(6.0f));

    float avail = ImGui::GetContentRegionAvail().x;
    float btn_width = Px(95.0f);
    ImGui::SetNextItemWidth(avail - btn_width - Px(8.0f));
    bool enter_pressed = ImGui::InputTextWithHint("##MacroVal", T("Cụm từ đầy đủ (Enter để lưu)...", "Full expansion text (Enter to save)..."), new_macro_val_, sizeof(new_macro_val_), ImGuiInputTextFlags_EnterReturnsTrue);

    ImGui::SameLine(0.0f, Px(8.0f));
    bool btn_clicked = ImGui::Button(T(NF_SAVE " Lưu", NF_SAVE " Save"), ImVec2(btn_width, Px(30.0f)));
    if (enter_pressed || btn_clicked) {
        if (strlen(new_macro_key_) > 0 && strlen(new_macro_val_) > 0) {
            std::string key = new_macro_key_;
            LowerAsciiInPlace(key);
            config_.macros[key] = new_macro_val_;
            new_macro_key_[0] = '\0';
            new_macro_val_[0] = '\0';
            SaveConfig();
            ImGui::SetKeyboardFocusHere(-2);
        }
    }

    ImGui::TextDisabled("%s", T("Biến: @date, @time, @datetime, @clipboard, @tab, @newline",
                                "Variables: @date, @time, @datetime, @clipboard, @tab, @newline"));
    ImGui::SameLine();
    HelpMarker(T("Các biến này được thay bằng giá trị tương ứng khi gõ tắt.",
                 "These placeholders expand dynamically when the macro triggers."));

    SectionHeader(T("Danh sách từ tắt", "Macro List"));
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled(T("Tổng cộng: %zu từ gõ tắt", "Total: %zu macros"), config_.macros.size());
    ImGui::SameLine(0.0f, Px(16.0f));
    ImGui::SetNextItemWidth(Px(240.0f));
    ImGui::InputTextWithHint("##MacroFilter", T("Tìm từ tắt hoặc nội dung...", "Search trigger or replacement..."), macro_filter_, sizeof(macro_filter_));

    const char* clear_macros_modal = T("Xác nhận xóa toàn bộ gõ tắt###ClearMacrosModal", "Confirm Clear All Macros###ClearMacrosModal");
    if (!config_.macros.empty()) {
        ImGui::SameLine(0.0f, Px(16.0f));
        if (ImGui::SmallButton(T(NF_TRASH "  Xóa toàn bộ", NF_TRASH "  Clear All"))) {
            ImGui::OpenPopup(clear_macros_modal);
        }
    }

    if (ImGui::BeginPopupModal(clear_macros_modal, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted(T("Bạn có chắc chắn muốn xóa toàn bộ danh sách từ gõ tắt không?",
                                 "Are you sure you want to delete all macros?"));
        ImGui::Spacing();
        if (ImGui::Button(T("Xác nhận xóa", "Confirm Delete"), ImVec2(Px(120.0f), Px(30.0f)))) {
            config_.macros.clear();
            SaveConfig();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(T("Hủy bỏ", "Cancel"), ImVec2(Px(80.0f), Px(30.0f)))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    std::string remove_key;
    if (ImGui::BeginTable("MacroTable", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_BordersInnerH)) {
        ImGui::TableSetupColumn(T("Từ tắt", "Trigger"), ImGuiTableColumnFlags_WidthFixed, Px(120.0f));
        ImGui::TableSetupColumn(T("Cụm từ thay thế", "Replacement"), ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn(T("Thao tác", "Action"), ImGuiTableColumnFlags_WidthFixed, Px(76.0f));
        ImGui::TableHeadersRow();

        std::string filter_str = macro_filter_;
        LowerAsciiInPlace(filter_str);
        int match_count = 0;

        for (const auto& [k, v] : config_.macros) {
            if (!filter_str.empty()) {
                std::string lk = k; LowerAsciiInPlace(lk);
                std::string lv = v; LowerAsciiInPlace(lv);
                if (lk.find(filter_str) == std::string::npos && lv.find(filter_str) == std::string::npos) {
                    continue;
                }
            }
            ++match_count;

            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextUnformatted(k.c_str());

            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted(v.c_str());

            ImGui::TableSetColumnIndex(2);
            ImGui::PushID(k.c_str());
            if (ImGui::SmallButton(T(NF_TRASH " Xóa", NF_TRASH " Delete"))) {
                remove_key = k;
            }
            ImGui::PopID();
        }
        ImGui::EndTable();

        if (match_count == 0 && !filter_str.empty()) {
            ImGui::Spacing();
            ImGui::TextDisabled("%s", T("Không tìm thấy từ gõ tắt phù hợp với bộ lọc.", "No macros match the filter."));
        }
    }
    if (!remove_key.empty()) {
        config_.macros.erase(remove_key);
        SaveConfig();
    }
}

void UiManager::PageApps() {
    const bool tsf_active = TsfActive();
    bool open_running_apps_popup = false;

    auto AddExcludedApp = [this](std::string app) {
        app = TrimString(app);
        LowerAsciiInPlace(app);
        if (!app.empty() && std::find(config_.excluded_apps.begin(), config_.excluded_apps.end(), app) == config_.excluded_apps.end()) {
            config_.excluded_apps.push_back(app);
            SaveConfig();
        }
    };

    // Bố cục chia 2 bên đồng nhất với tab Gõ tiếng Việt:
    // Trái = Danh sách ứng dụng loại trừ, Phải = Tùy chọn & Thêm nhanh
    if (ImGui::BeginTable("AppsSplitLayout", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("LeftCol", ImGuiTableColumnFlags_WidthStretch, 0.52f);
        ImGui::TableSetupColumn("RightCol", ImGuiTableColumnFlags_WidthStretch, 0.48f);

        ImGui::TableNextRow();

        // ----------------- CỘT TRÁI: Danh sách ứng dụng loại trừ -----------------
        ImGui::TableSetColumnIndex(0);
        if (ImGui::BeginChild("AppsLeftPanel", ImVec2(0.0f, Px(295.0f)), true)) {
            std::string exclusion_title = std::string(T("Danh sách loại trừ (", "Excluded Apps (")) + std::to_string(config_.excluded_apps.size()) + ")";
            ImGui::TextUnformatted(exclusion_title.c_str());
            ImGui::Separator();
            ImGui::Spacing();

            // Hàng 1: Nhập tên app + Thêm
            float add_btn_w = Px(74.0f);
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - add_btn_w - Px(6.0f));
#ifdef _WIN32
            const char* excl_hint = T("Nhập tên .exe (vd: cs2.exe)...", "Enter .exe name (e.g. cs2.exe)...");
#else
            const char* excl_hint = T("Nhập tên tiến trình (vd: code, kitty)...", "Enter process name (e.g. code, kitty)...");
#endif
            bool excl_enter = ImGui::InputTextWithHint("##NewExclApp", excl_hint, new_excluded_app_, sizeof(new_excluded_app_), ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SameLine(0.0f, Px(6.0f));
            if (ImGui::Button(T(NF_PLUS " Thêm", NF_PLUS " Add"), ImVec2(add_btn_w, Px(30.0f))) || excl_enter) {
                if (strlen(new_excluded_app_) > 0) {
                    AddExcludedApp(new_excluded_app_);
                    new_excluded_app_[0] = '\0';
                }
            }

            // Hàng 2: Chọn file / Chọn app đang chạy
            float half_w = (ImGui::GetContentRegionAvail().x - Px(6.0f)) * 0.5f;
            if (ImGui::Button(T(NF_FOLDER " Chọn file...", NF_FOLDER " Browse..."), ImVec2(half_w, Px(30.0f)))) {
#ifdef _WIN32
                OPENFILENAMEW ofn = { sizeof(ofn) };
                wchar_t szFile[MAX_PATH] = { 0 };
                ofn.hwndOwner = (HWND)hwnd_;
                ofn.lpstrFile = szFile;
                ofn.nMaxFile = MAX_PATH;
                ofn.lpstrFilter = config_.ui_language == 1
                    ? L"Executable (*.exe)\0*.exe\0All files (*.*)\0*.*\0"
                    : L"File thực thi (*.exe)\0*.exe\0Tất cả tập tin (*.*)\0*.*\0";
                ofn.nFilterIndex = 1;
                ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;

                if (GetOpenFileNameW(&ofn)) {
                    std::filesystem::path fp(szFile);
                    AddExcludedApp(fp.filename().string());
                }
#else
                std::string picked = RunZenityFileDialog({
                    "zenity", "--file-selection",
                    "--title", config_.ui_language == 1 ? "Select Application Binary" : "Chọn file thực thi"
                });
                if (!picked.empty()) {
                    std::filesystem::path fp(picked);
                    AddExcludedApp(fp.filename().string());
                }
#endif
            }
            ImGui::SameLine(0.0f, Px(6.0f));
            if (ImGui::Button(T(NF_GAMEPAD " App đang chạy...", NF_GAMEPAD " Running Apps..."), ImVec2(half_w, Px(30.0f)))) {
                running_apps_list_ = GetRunningApps();
                app_search_filter_[0] = '\0';
                open_running_apps_popup = true;
            }

            ImGui::Spacing();

            // Bảng danh sách app loại trừ
            if (ImGui::BeginTable("ExcludedAppsTable", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY, ImVec2(0.0f, -1.0f))) {
#ifdef _WIN32
                ImGui::TableSetupColumn(T("Ứng dụng (.exe)", "Application (.exe)"), ImGuiTableColumnFlags_WidthStretch);
#else
                ImGui::TableSetupColumn(T("Ứng dụng", "Application"), ImGuiTableColumnFlags_WidthStretch);
#endif
                ImGui::TableSetupColumn(T("Xóa", "Del"), ImGuiTableColumnFlags_WidthFixed, Px(64.0f));
                ImGui::TableHeadersRow();

                int remove_idx = -1;
                if (config_.excluded_apps.empty()) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextDisabled("%s", T("Chưa có ứng dụng nào.", "No excluded apps yet."));
                } else {
                    for (size_t i = 0; i < config_.excluded_apps.size(); ++i) {
                        ImGui::TableNextRow();
                        ImGui::PushID((int)i);
                        ImGui::TableSetColumnIndex(0);
                        ImGui::AlignTextToFramePadding();
                        ImGui::TextUnformatted(config_.excluded_apps[i].c_str());

                        ImGui::TableSetColumnIndex(1);
                        if (ImGui::SmallButton(T(NF_TRASH " Xóa", NF_TRASH " Del"))) {
                            remove_idx = (int)i;
                        }
                        ImGui::PopID();
                    }
                }
                ImGui::EndTable();

                if (remove_idx >= 0 && (size_t)remove_idx < config_.excluded_apps.size()) {
                    config_.excluded_apps.erase(config_.excluded_apps.begin() + remove_idx);
                    SaveConfig();
                }
            }
        }
        ImGui::EndChild();

        // ----------------- CỘT PHẢI: Tùy chọn & Thêm nhanh -----------------
        ImGui::TableSetColumnIndex(1);
        if (ImGui::BeginChild("AppsRightPanel", ImVec2(0.0f, Px(295.0f)), true)) {
            ImGui::TextUnformatted(T("Tùy chọn & Thêm nhanh", "Options & Quick Add"));
            ImGui::Separator();
            ImGui::Spacing();

            if (CheckboxHelp(T("Khóa phím chuyển trong app loại trừ", "Lock Switch Keys in Excluded Apps"),
                             &config_.lock_hotkeys_in_excluded_apps,
                             T("Bật: Phím tắt V/E và phím mở bảng điều khiển tạm thời bị khóa trong app loại trừ để tránh xung đột với phím tắt của game/app.\nBấm biểu tượng khay một lần để bật V cho riêng app; bấm lần nữa để khóa lại.",
                               "On: V/E and settings hotkeys are temporarily locked in excluded apps to avoid game/app keybind conflicts.\nClick the tray icon once to enable Vietnamese for that app."))) {
                SaveConfig();
            }
            if (CheckboxHelp(T("Dùng E/V riêng cho từng ứng dụng", "Remember E/V per App"),
                             &config_.remember_per_app_mode,
                             T("VietFlow tự động ghi nhớ và chuyển chế độ gõ tương ứng khi bạn chuyển qua lại giữa các cửa sổ ứng dụng.",
                               "Automatically remembers and restores Vietnamese/English mode per window."))) {
                SaveConfig();
            }
            if (CheckboxHelp(T("Tự loại trừ Terminal & dòng lệnh", "Auto-Exclude Terminals & Shells"),
                             &config_.auto_exclude_apps,
                             T("Tự động chuyển sang chế độ Tiếng Anh [E] cho cmd, PowerShell, Windows Terminal, WSL, Git Bash...",
                               "Automatically uses English [E] in cmd, PowerShell, Windows Terminal, WSL, Git Bash..."))) {
                SaveConfig();
            }

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            ImGui::TextDisabled("%s", T("Thêm nhanh game & terminal:", "Quick add games & terminals:"));
            ImGui::Spacing();

            struct QuickExcl { const char* label; const char* exe; const char* alt_exe; };
            static const QuickExcl s_quick_excls[] = {
#ifdef _WIN32
                { "Roblox", "robloxplayerbeta.exe", "roblox.exe" },
                { "CS2", "cs2.exe", nullptr },
                { "Valorant", "valorant.exe", nullptr },
                { "LoL", "league of legends.exe", "leagueclient.exe" },
                { "Dota 2", "dota2.exe", nullptr },
                { "Genshin", "genshinimpact.exe", nullptr },
                { "Terminal", "windowsterminal.exe", nullptr },
                { "CMD", "cmd.exe", nullptr },
                { "PowerShell", "powershell.exe", nullptr },
#else
                { "VS Code", "code", nullptr },
                { "Kitty", "kitty", nullptr },
                { "Alacritty", "alacritty", nullptr },
                { "Ghostty", "ghostty", nullptr },
                { "Konsole", "konsole", nullptr },
                { "GNOME Term", "gnome-terminal", "ptyxis" },
                { "WezTerm", "wezterm-gui", "wezterm" },
                { "CS2", "cs2", nullptr },
                { "Dota 2", "dota2", nullptr },
#endif
            };

            if (ImGui::BeginTable("QuickExclGrid", 3, ImGuiTableFlags_SizingStretchSame)) {
                for (int i = 0; i < IM_ARRAYSIZE(s_quick_excls); ++i) {
                    if (i % 3 == 0) ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(i % 3);
                    bool already = (std::find(config_.excluded_apps.begin(), config_.excluded_apps.end(), s_quick_excls[i].exe) != config_.excluded_apps.end());
                    if (already) {
                        ImGui::BeginDisabled();
                        ImGui::Button((std::string(NF_CHECK " ") + s_quick_excls[i].label).c_str(), ImVec2(-FLT_MIN, Px(30.0f)));
                        ImGui::EndDisabled();
                    } else {
                        if (ImGui::Button((std::string(NF_PLUS " ") + s_quick_excls[i].label).c_str(), ImVec2(-FLT_MIN, Px(30.0f)))) {
                            config_.excluded_apps.push_back(s_quick_excls[i].exe);
                            if (s_quick_excls[i].alt_exe && std::find(config_.excluded_apps.begin(), config_.excluded_apps.end(), s_quick_excls[i].alt_exe) == config_.excluded_apps.end()) {
                                config_.excluded_apps.push_back(s_quick_excls[i].alt_exe);
                            }
                            SaveConfig();
                        }
                    }
                }
                ImGui::EndTable();
            }
        }
        ImGui::EndChild();

        ImGui::EndTable();
    }

    const char* running_apps_modal = T("Chọn ứng dụng đang chạy###RunningAppsModal", "Select Running App###RunningAppsModal");
    if (open_running_apps_popup) {
        ImGui::OpenPopup(running_apps_modal);
    }

    // Modal popup to select running applications
    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(Px(620.0f), Px(400.0f)), ImGuiCond_Appearing);

    if (ImGui::BeginPopupModal(running_apps_modal, nullptr, ImGuiWindowFlags_NoResize)) {
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##AppSearchFilter", T("Tìm theo tên file .exe hoặc tiêu đề cửa sổ...", "Filter by .exe name or window title..."), app_search_filter_, sizeof(app_search_filter_));
        ImGui::Spacing();

        std::string filter_str = app_search_filter_;
        LowerAsciiInPlace(filter_str);

        if (ImGui::BeginTable("RunningAppsTable", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY, ImVec2(0.0f, Px(275.0f)))) {
            ImGui::TableSetupColumn(T("Thao tác", "Action"), ImGuiTableColumnFlags_WidthFixed, Px(76.0f));
            ImGui::TableSetupColumn(T("Ứng dụng (.exe)", "Application (.exe)"), ImGuiTableColumnFlags_WidthFixed, Px(180.0f));
            ImGui::TableSetupColumn(T("Tiêu đề cửa sổ", "Window Title"), ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableHeadersRow();

            if (running_apps_list_.empty()) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(1);
                ImGui::TextDisabled("%s", T("Không có cửa sổ đang mở.", "No open windows found."));
            } else {
                for (const auto& app : running_apps_list_) {
                    if (!filter_str.empty()) {
                        std::string lower_title = app.window_title;
                        LowerAsciiInPlace(lower_title);
                        if (app.exe_name.find(filter_str) == std::string::npos &&
                            lower_title.find(filter_str) == std::string::npos) {
                            continue;
                        }
                    }

                    bool already_added = (std::find(config_.excluded_apps.begin(), config_.excluded_apps.end(), app.exe_name) != config_.excluded_apps.end());

                    ImGui::TableNextRow();
                    ImGui::PushID(app.exe_name.c_str());

                    ImGui::TableSetColumnIndex(0);
                    if (already_added) {
                        ImGui::BeginDisabled();
                        ImGui::SmallButton(T(NF_CHECK " Đã có", NF_CHECK " Added"));
                        ImGui::EndDisabled();
                    } else {
                        if (ImGui::SmallButton(T(NF_PLUS " Thêm", NF_PLUS " Add"))) {
                            config_.excluded_apps.push_back(app.exe_name);
                            SaveConfig();
                        }
                    }

                    ImGui::TableSetColumnIndex(1);
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextUnformatted(app.exe_name.c_str());

                    ImGui::TableSetColumnIndex(2);
                    if (!app.window_title.empty()) {
                        ImGui::TextDisabled("%s", app.window_title.c_str());
                    }

                    ImGui::PopID();
                }
            }
            ImGui::EndTable();
        }

        ImGui::Spacing();
        if (ImGui::Button(T("Đóng", "Close"), ImVec2(Px(100.0f), Px(30.0f)))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // 3. Cấu hình nâng cao theo app (App Profiles - toàn chiều rộng bên dưới)
    SectionHeaderHelp(T("Cấu hình nâng cao theo app", "Per-App Profiles"),
                      T("Thiết lập kiểu gõ, bảng mã, cách gửi phím riêng cho từng app. Chọn 'Theo mặc định' để dùng cài đặt chung.",
                        "Override input method, charset, or injection mode per app. Choose 'Default' to inherit global settings."));
    ImGui::AlignTextToFramePadding();
#ifdef _WIN32
    ImGui::TextUnformatted(T("Tên .exe:", "Exe name:"));
    ImGui::SameLine(0.0f, Px(6.0f));
    ImGui::SetNextItemWidth(Px(200.0f));
    bool profile_enter = ImGui::InputTextWithHint("##NewProfileApp", T("vd: code.exe, chrome.exe...", "e.g. code.exe, chrome.exe..."), new_profile_app_, sizeof(new_profile_app_), ImGuiInputTextFlags_EnterReturnsTrue);
#else
    ImGui::TextUnformatted(T("Tên app:", "App name:"));
    ImGui::SameLine(0.0f, Px(6.0f));
    ImGui::SetNextItemWidth(Px(200.0f));
    bool profile_enter = ImGui::InputTextWithHint("##NewProfileApp", T("vd: code, firefox, chrome...", "e.g. code, firefox, chrome..."), new_profile_app_, sizeof(new_profile_app_), ImGuiInputTextFlags_EnterReturnsTrue);
#endif
    ImGui::SameLine(0.0f, Px(6.0f));
    if (ImGui::Button(T(NF_PLUS " Thêm cấu hình", NF_PLUS " Add Profile"), ImVec2(Px(130.0f), Px(30.0f))) || profile_enter) {
        std::string app = TrimString(new_profile_app_);
        LowerAsciiInPlace(app);
        if (!app.empty() && config_.app_profiles.find(app) == config_.app_profiles.end()) {
            config_.app_profiles[app] = AppProfile{};
            SaveConfig();
        }
        new_profile_app_[0] = '\0';
    }
    const char* profile_methods[] = {
        T("Theo mặc định", "Default"), "Telex", "VNI", "VIQR",
        T("Telex cơ bản", "Simple Telex"), T("Telex cơ bản 2", "Simple Telex 2"), "Telex + VNI"
    };
    const char* profile_charsets[] = {
        T("Theo mặc định", "Default"), "Unicode", T("Unicode tổ hợp", "Unicode Composite"), "TCVN3", "VNI Windows"
    };
    const char* profile_injections[] = {
        T("Theo mặc định", "Default"), T("Tự động", "Auto"), "Unicode", "Scan-code", T("An toàn", "Safe")
    };
    static const int profile_injection_values[] = {-1, 0, 1, 2, 4};
    const char* profile_macros[] = {
        T("Theo mặc định", "Default"), T("Tắt gõ tắt", "Macros Off"), T("Bật gõ tắt", "Macros On")
    };

    ImGui::Spacing();
    std::string remove_profile;
    if (config_.app_profiles.empty()) {
        ImGui::TextDisabled("%s", T("Chưa có cấu hình riêng cho ứng dụng nào.", "No per-app profiles configured."));
    } else {
#ifdef _WIN32
        const int profile_cols = 6;
#else
        (void)tsf_active;
        (void)profile_injections;
        (void)profile_injection_values;
        const int profile_cols = 5;
#endif
        if (ImGui::BeginTable("AppProfiles", profile_cols, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn(T("Ứng dụng", "App"), ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn(T("Kiểu gõ", "Method"), ImGuiTableColumnFlags_WidthFixed, Px(120.0f));
            ImGui::TableSetupColumn(T("Bảng mã", "Charset"), ImGuiTableColumnFlags_WidthFixed, Px(115.0f));
#ifdef _WIN32
            ImGui::TableSetupColumn(T("Cách gửi", "Injection"), ImGuiTableColumnFlags_WidthFixed, Px(115.0f));
#endif
            ImGui::TableSetupColumn(T("Gõ tắt", "Macros"), ImGuiTableColumnFlags_WidthFixed, Px(105.0f));
            ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, Px(36.0f));
            ImGui::TableHeadersRow();

            for (auto& [name, profile] : config_.app_profiles) {
                ImGui::TableNextRow();
                ImGui::PushID(name.c_str());
                ImGui::TableSetColumnIndex(0);
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(name.c_str());

                int method = std::clamp(profile.method, -1, 5) + 1;
                ImGui::TableSetColumnIndex(1);
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (ImGui::Combo("##PMethod", &method, profile_methods, IM_ARRAYSIZE(profile_methods))) {
                    profile.method = method - 1;
                    SaveConfig();
                }
                ImGui::SetItemTooltip("%s", T("Kiểu gõ riêng cho app này. 'Theo mặc định' dùng cài đặt chung.",
                                              "Input method override for this app. 'Default' uses global setting."));

                int charset = std::clamp(profile.charset, -1, 3) + 1;
                ImGui::TableSetColumnIndex(2);
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (ImGui::Combo("##PCharset", &charset, profile_charsets, IM_ARRAYSIZE(profile_charsets))) {
                    profile.charset = charset - 1;
                    SaveConfig();
                }
                ImGui::SetItemTooltip("%s", T("Bảng mã riêng cho app này. 'Theo mặc định' dùng cài đặt chung.",
                                              "Charset override for this app. 'Default' uses global setting."));

#ifdef _WIN32
                int injection = 0;
                for (int i = 0; i < IM_ARRAYSIZE(profile_injection_values); ++i) {
                    if (profile_injection_values[i] == profile.injection_mode) {
                        injection = i;
                        break;
                    }
                }
                ImGui::TableSetColumnIndex(3);
                ImGui::SetNextItemWidth(-FLT_MIN);
                ImGui::BeginDisabled(tsf_active);
                if (ImGui::Combo("##PInject", &injection, profile_injections, IM_ARRAYSIZE(profile_injections))) {
                    profile.injection_mode = profile_injection_values[injection];
                    SaveConfig();
                }
                ImGui::SetItemTooltip("%s", T("Cách gửi ký tự cho app này. 'Theo mặc định' dùng cài đặt chung.",
                                              "Injection override for this app. 'Default' uses global setting."));
                ImGui::EndDisabled();

                const int macro_col = 4;
                const int del_col = 5;
#else
                const int macro_col = 3;
                const int del_col = 4;
#endif

                int macro = std::clamp(profile.allow_macro, -1, 1) + 1;
                ImGui::TableSetColumnIndex(macro_col);
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (ImGui::Combo("##PMacro", &macro, profile_macros, IM_ARRAYSIZE(profile_macros))) {
                    profile.allow_macro = macro - 1;
                    SaveConfig();
                }
                ImGui::SetItemTooltip("%s", T("Cho phép gõ tắt trong app này.", "Allow macro expansion in this app."));

                ImGui::TableSetColumnIndex(del_col);
                if (ImGui::SmallButton(NF_TRASH)) remove_profile = name;
                if (ImGui::IsItemHovered()) ImGui::SetTooltip(T("Xóa cấu hình riêng của %s", "Remove profile for %s"), name.c_str());
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
    }
    if (!remove_profile.empty()) {
        config_.app_profiles.erase(remove_profile);
        SaveConfig();
    }
}

void UiManager::PageTrayIcon() {
#ifdef _WIN32
    const bool tsf_active = TsfActive();

    // Biểu tượng khay
    SectionHeader(T("Biểu tượng khay", "Tray Icon"));

    if (tsf_active) {
        const ImVec4 info_col = IsDarkTheme() ? ImVec4(0.38f, 0.74f, 1.0f, 1.0f) : ImVec4(0.02f, 0.42f, 0.78f, 1.0f);
        ImGui::TextColored(info_col, "%s", T("TSF đang bật: khay dùng biểu tượng TSF.", "TSF is active: tray displays the TSF icon."));
        ImGui::Spacing();
    }

    ImGui::BeginDisabled(tsf_active);

    ImVec4 e_fill_col = HexToImVec4(config_.tray_icon_e_fill_color, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
    ImVec4 e_border_col = HexToImVec4(config_.tray_icon_e_border_color, ImVec4(0.0f, 0.47f, 0.84f, 1.0f));
    ImVec4 v_fill_col = HexToImVec4(config_.tray_icon_v_fill_color, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
    ImVec4 v_border_col = HexToImVec4(config_.tray_icon_v_border_color, ImVec4(1.0f, 0.0f, 0.5f, 1.0f));

    if (ImGui::BeginTable("EVKeyTrayGrid", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("ColE", ImGuiTableColumnFlags_WidthStretch, 0.5f);
        ImGui::TableSetupColumn("ColV", ImGuiTableColumnFlags_WidthStretch, 0.5f);

        ImGui::TableNextRow();

        // ----------------- Group E -----------------
        ImGui::TableSetColumnIndex(0);
        if (ImGui::BeginChild("GroupE", ImVec2(0.0f, Px(145.0f)), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            ImGui::TextUnformatted(T("Chế độ tiếng Anh [E]", "English Mode [E]"));
            ImGui::Separator();
            ImGui::Spacing();

            if (ImGui::BeginTable("ECols", 2, ImGuiTableFlags_None)) {
                ImGui::TableSetupColumn("Ctrl", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Prev", ImGuiTableColumnFlags_WidthFixed, Px(76.0f));
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);

                if (CheckboxHelp(T("Tô chữ##E", "Fill##E"), &config_.tray_icon_e_fill,
                                 T("Bật màu tô bên trong chữ.", "Enable glyph fill color."))) {
                    SaveConfig();
                }
                ImGui::SameLine(0.0f, Px(10.0f));
                if (ImGui::ColorEdit3("##EFillCol", (float*)&e_fill_col, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel)) {
                    config_.tray_icon_e_fill_color = ImVec4ToHex(e_fill_col);
                    SaveConfig();
                }

                ImGui::Spacing();
                if (CheckboxHelp(T("Viền chữ##E", "Outline##E"), &config_.tray_icon_e_border,
                                 T("Bật viền mảnh quanh chữ.", "Enable thin outline around glyph."))) {
                    SaveConfig();
                }
                ImGui::SameLine(0.0f, Px(10.0f));
                if (ImGui::ColorEdit3("##EBorderCol", (float*)&e_border_col, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel)) {
                    config_.tray_icon_e_border_color = ImVec4ToHex(e_border_col);
                    SaveConfig();
                }

                ImGui::TableSetColumnIndex(1);
                DrawTrayIconPreview("E", config_.tray_icon_e_fill, e_fill_col, config_.tray_icon_e_border, e_border_col);
                ImGui::EndTable();
            }
        }
        ImGui::EndChild();

        // ----------------- Group V -----------------
        ImGui::TableSetColumnIndex(1);
        if (ImGui::BeginChild("GroupV", ImVec2(0.0f, Px(145.0f)), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            ImGui::TextUnformatted(T("Chế độ tiếng Việt [V]", "Vietnamese Mode [V]"));
            ImGui::Separator();
            ImGui::Spacing();

            if (ImGui::BeginTable("VCols", 2, ImGuiTableFlags_None)) {
                ImGui::TableSetupColumn("Ctrl", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Prev", ImGuiTableColumnFlags_WidthFixed, Px(76.0f));
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);

                if (CheckboxHelp(T("Tô chữ##V", "Fill##V"), &config_.tray_icon_v_fill,
                                 T("Bật màu tô bên trong chữ.", "Enable glyph fill color."))) {
                    SaveConfig();
                }
                ImGui::SameLine(0.0f, Px(10.0f));
                if (ImGui::ColorEdit3("##VFillCol", (float*)&v_fill_col, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel)) {
                    config_.tray_icon_v_fill_color = ImVec4ToHex(v_fill_col);
                    SaveConfig();
                }

                ImGui::Spacing();
                if (CheckboxHelp(T("Viền chữ##V", "Outline##V"), &config_.tray_icon_v_border,
                                 T("Bật viền mảnh quanh chữ.", "Enable thin outline around glyph."))) {
                    SaveConfig();
                }
                ImGui::SameLine(0.0f, Px(10.0f));
                if (ImGui::ColorEdit3("##VBorderCol", (float*)&v_border_col, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel)) {
                    config_.tray_icon_v_border_color = ImVec4ToHex(v_border_col);
                    SaveConfig();
                }

                ImGui::TableSetColumnIndex(1);
                DrawTrayIconPreview("V", config_.tray_icon_v_fill, v_fill_col, config_.tray_icon_v_border, v_border_col);
                ImGui::EndTable();
            }
        }
        ImGui::EndChild();

        ImGui::EndTable();
    }

    ImGui::Spacing();
    ImGui::TextDisabled("%s", T("Icon riêng (tùy chọn):", "Custom Icons (optional):"));
    ImGui::SameLine();
    HelpMarker(T("Chọn file .ico hoặc .png. Icon riêng sẽ thay cho chữ V/E và bỏ qua màu tô/viền của chữ đó.",
                 "Select a .ico or .png file. Custom icons replace the V/E glyph and ignore fill/outline colors."));
    auto RenderCustomIcon = [this](const char* label, const char* id, std::string& path) {
        ImGui::PushID(id);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        ImGui::SameLine(Px(140.0f));
        char path_buf[512] = {0};
        strncpy_s(path_buf, sizeof(path_buf), path.c_str(), _TRUNCATE);
        ImGui::SetNextItemWidth(Px(260.0f));
        if (ImGui::InputTextWithHint(id, T("Chưa chọn file...", "No file selected..."), path_buf, sizeof(path_buf),
                                     ImGuiInputTextFlags_EnterReturnsTrue)) {
            path = path_buf;
            SaveConfig();
        } else if (ImGui::IsItemDeactivatedAfterEdit()) {
            path = path_buf;
            SaveConfig();
        }
        ImGui::SameLine(0.0f, Px(6.0f));
        if (ImGui::Button(T("Chọn...", "Browse..."), ImVec2(Px(78.0f), Px(30.0f)))) {
            const std::string picked = PickIconFile(path, config_.ui_language == 1);
            if (!picked.empty()) {
                path = picked;
                SaveConfig();
            }
        }
        ImGui::SameLine(0.0f, Px(6.0f));
        if (ImGui::Button(T("Bỏ", "Clear"), ImVec2(Px(52.0f), Px(30.0f)))) {
            path.clear();
            SaveConfig();
        }
        if (!path.empty()) {
            ImGui::SameLine();
            const ImVec4 ok_col = IsDarkTheme() ? ImVec4(0.38f, 0.76f, 1.0f, 1.0f) : ImVec4(0.02f, 0.42f, 0.78f, 1.0f);
            ImGui::TextColored(ok_col, "%s", T("Đang dùng", "Active"));
        }
        ImGui::PopID();
    };
    RenderCustomIcon(T("Tiếng Anh [E]:", "English [E]:"), "##CustomIconE", config_.custom_icon_e);
    RenderCustomIcon(T("Tiếng Việt [V]:", "Vietnamese [V]:"), "##CustomIconV", config_.custom_icon_v);
    ImGui::TextDisabled("%s", T("Màu tô/viền chỉ áp dụng cho icon chữ V/E, không áp dụng cho icon riêng.",
                                "Fill/outline colors apply only to generated V/E icons, not custom files."));

    ImGui::Spacing();
    if (ImGui::Button(T(NF_SAVE " Lưu & Áp dụng icon khay", NF_SAVE " Save & Apply Tray Icon"), ImVec2(0.0f, Px(30.0f)))) {
        config_.tray_icon_e_fill_color = ImVec4ToHex(e_fill_col);
        config_.tray_icon_e_border_color = ImVec4ToHex(e_border_col);
        config_.tray_icon_v_fill_color = ImVec4ToHex(v_fill_col);
        config_.tray_icon_v_border_color = ImVec4ToHex(v_border_col);
        SaveConfig();
    }
    ImGui::SameLine(0.0f, Px(10.0f));
    if (ImGui::Button(T("Khôi phục mặc định", "Restore Defaults"), ImVec2(0.0f, Px(30.0f)))) {
        config_.custom_icon_v.clear();
        config_.custom_icon_e.clear();
        config_.tray_icon_e_fill = true;
        config_.tray_icon_e_fill_color = "#FFFFFF";
        config_.tray_icon_e_border = true;
        config_.tray_icon_e_border_color = "#0078D7";
        config_.tray_icon_v_fill = true;
        config_.tray_icon_v_fill_color = "#FFFFFF";
        config_.tray_icon_v_border = true;
        config_.tray_icon_v_border_color = "#FF007F";
        e_fill_col = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
        e_border_col = ImVec4(0.0f, 0.47f, 0.84f, 1.0f);
        v_fill_col = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
        v_border_col = ImVec4(1.0f, 0.0f, 0.5f, 1.0f);
        SaveConfig();
    }
    ImGui::EndDisabled();
#endif
}

void UiManager::PageAbout() {
    SectionHeader(T("Thông tin phần mềm", "About VietFlow"));
    ImGui::TextUnformatted(T("VietFlow - Bộ gõ tiếng Việt nhẹ, hiện đại", "VietFlow - Lightweight, Modern Vietnamese IME"));
    ImGui::TextUnformatted(T("Phiên bản: v" VIETFLOW_VERSION, "Version: v" VIETFLOW_VERSION));
    ImGui::TextUnformatted(T("Giấy phép: GPLv3", "License: GPLv3"));

    ImGui::Spacing();
    ImGui::TextUnformatted(T("Trang chủ dự án:", "Project Homepage:"));
    ImGui::SameLine();
    if (ImGui::SmallButton("github.com/KienPC1234/VietFlow")) {
#ifdef _WIN32
        ShellExecuteA(NULL, "open", REPO_URL, NULL, NULL, SW_SHOWNORMAL);
#else
        LinuxOpenPathOrUrl(REPO_URL);
#endif
    }

    ImGui::Spacing();
    const char* chk_label = T(NF_CONVERT " Kiểm tra bản cập nhật", NF_CONVERT " Check for Updates");
    float chk_w = ImGui::CalcTextSize(chk_label).x + ImGui::GetStyle().FramePadding.x * 2.0f + Px(20.0f);
    if (ImGui::Button(chk_label, ImVec2(chk_w, Px(30.0f)))) {
#ifdef _WIN32
        HWND hwndDaemon = FindWindowW(WINDOW_CLASS_DAEMON, WINDOW_TITLE_DAEMON);
        if (hwndDaemon) {
            PostMessageW(hwndDaemon, WM_COMMAND, IDM_VF_CHECK_UPDATE, 0);
        } else {
            ShellExecuteA(NULL, "open", RELEASES_URL, NULL, NULL, SW_SHOWNORMAL);
        }
#else
        LinuxOpenPathOrUrl(RELEASES_URL);
#endif
    }

    ImGui::SameLine(0.0f, Px(12.0f));
    const char* dir_label = T(NF_FOLDER " Mở thư mục cấu hình", NF_FOLDER " Open Config Folder");
    float dir_w = ImGui::CalcTextSize(dir_label).x + ImGui::GetStyle().FramePadding.x * 2.0f + Px(20.0f);
    if (ImGui::Button(dir_label, ImVec2(dir_w, Px(30.0f)))) {
        std::string p = Config::GetDefaultConfigPath();
        std::filesystem::path fp(p);
#ifdef _WIN32
        std::wstring parent_dir = fp.parent_path().wstring();
        ShellExecuteW(NULL, L"open", parent_dir.c_str(), NULL, NULL, SW_SHOWNORMAL);
#else
        LinuxOpenPathOrUrl(fp.parent_path().string());
#endif
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    SectionHeader(T("Ủng hộ tác giả", "Support the Author"));
    ImGui::TextUnformatted(T("Nếu thấy VietFlow hữu ích, bạn có thể ủng hộ tác giả:",
                             "If you find VietFlow helpful, consider supporting the author:"));

    ImGui::Spacing();
    if (ImGui::BeginTable("DonationTable", 2, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg, ImVec2(Px(500.0f), 0.0f))) {
        ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, Px(130.0f));
        ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);

        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(T("Ngân hàng:", "Bank:"));
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(DONATION_BANK_NAME);

        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(T("Số tài khoản:", "Account No:"));
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(DONATION_ACCOUNT_DISPLAY);
        ImGui::SameLine();
        if (ImGui::SmallButton(T("Sao chép STK", "Copy Account"))) {
            ImGui::SetClipboardText(DONATION_ACCOUNT_NO);
        }

        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(T("Chủ tài khoản:", "Account Holder:"));
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(DONATION_ACCOUNT_HOLDER);

        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(T("Nội dung:", "Message:"));
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(DONATION_MESSAGE);
        ImGui::SameLine();
        if (ImGui::SmallButton(T("Sao chép nội dung", "Copy Message"))) {
            ImGui::SetClipboardText(DONATION_MESSAGE);
        }

        ImGui::EndTable();
    }

    ImGui::Spacing();
    const char* qr_label = T(NF_CONVERT " Mở mã QR chuyển khoản (VietQR)", NF_CONVERT " Open VietQR Transfer Code");
    float qr_w = ImGui::CalcTextSize(qr_label).x + ImGui::GetStyle().FramePadding.x * 2.0f + Px(20.0f);
    if (ImGui::Button(qr_label, ImVec2(qr_w, Px(30.0f)))) {
#ifdef _WIN32
        ShellExecuteA(NULL, "open", DONATION_VIETQR_URL, NULL, NULL, SW_SHOWNORMAL);
#else
        LinuxOpenPathOrUrl(DONATION_VIETQR_URL);
#endif
    }
}

} // namespace vietflow
