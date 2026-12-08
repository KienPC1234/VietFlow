#include "engine.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcitx-utils/capabilityflags.h>
#include <fcitx-utils/key.h>
#include <fcitx-utils/keysym.h>
#include <fcitx-utils/utf8.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputpanel.h>
#include <fcitx/statusarea.h>
#include <fcitx/surroundingtext.h>
#include <fcitx/text.h>
#include <fcitx/userinterface.h>
#include <fcitx/userinterfacemanager.h>
#include <fcntl.h>
#include <fstream>
#include <nlohmann/json.hpp>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>

namespace vietflow {

namespace {

using json = nlohmann::json;

constexpr const char *kConfigPath = "conf/vietflow.conf";
// Matches crate::macro_table::CLIPBOARD_PLACEHOLDER ('\u{E000}').
constexpr const char *kClipboardPlaceholderUtf8 = "\xEE\x80\x80";
constexpr int kClipboardTimeoutMs = 150;
constexpr size_t kClipboardMaxBytes = 64 * 1024;
constexpr uint64_t kManualTogglePauseMs = 5000;

constexpr std::array<const char *, 16> kLinuxTerminals = {
    "kitty",          "alacritty",   "wezterm",       "wezterm-gui",
    "foot",           "konsole",     "gnome-terminal", "gnome-terminal-server",
    "kgx",            "ptyxis",      "tilix",         "terminator",
    "xterm",          "urxvt",       "st",            "ghostty",
};

uint64_t nowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch())
            .count());
}

std::string takeOwnedUtf8(VfOwnedUtf8 &owned) {
    std::string out;
    if (owned.data != nullptr && owned.len > 0) {
        out.assign(reinterpret_cast<const char *>(owned.data), owned.len);
    }
    vf_owned_utf8_free(owned);
    owned.data = nullptr;
    owned.len = 0;
    return out;
}

std::string toLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::string trimAscii(std::string s) {
    auto isSpace = [](unsigned char c) { return std::isspace(c) != 0; };
    while (!s.empty() && isSpace(static_cast<unsigned char>(s.front()))) {
        s.erase(s.begin());
    }
    while (!s.empty() && isSpace(static_cast<unsigned char>(s.back()))) {
        s.pop_back();
    }
    return s;
}

std::string basenameLower(const std::string &path) {
    const size_t pos = path.find_last_of('/');
    return toLowerAscii(pos == std::string::npos ? path : path.substr(pos + 1));
}

std::string joinNewline(const std::vector<std::string> &items) {
    std::string out;
    for (const auto &item : items) {
        if (!item.empty()) {
            out.append(item);
            out.push_back('\n');
        }
    }
    return out;
}

// Run a clipboard helper via direct execvp with a hard wall-clock timeout so a
// stalled Wayland/X11 clipboard owner can never freeze Fcitx5's main loop.
std::string readCommandWithTimeout(const char *const argv[]) {
    int pipeFds[2] = {-1, -1};
    if (pipe2(pipeFds, O_CLOEXEC) != 0) {
        return {};
    }

    const pid_t pid = fork();
    if (pid < 0) {
        close(pipeFds[0]);
        close(pipeFds[1]);
        return {};
    }

    if (pid == 0) {
        dup2(pipeFds[1], STDOUT_FILENO);
        const int devNull = open("/dev/null", O_RDWR);
        if (devNull >= 0) {
            dup2(devNull, STDIN_FILENO);
            dup2(devNull, STDERR_FILENO);
            if (devNull > STDERR_FILENO) {
                close(devNull);
            }
        }
        close(pipeFds[0]);
        close(pipeFds[1]);
        execvp(argv[0], const_cast<char *const *>(argv));
        _exit(127);
    }

    close(pipeFds[1]);
    const int flags = fcntl(pipeFds[0], F_GETFL, 0);
    if (flags >= 0) {
        fcntl(pipeFds[0], F_SETFL, flags | O_NONBLOCK);
    }

    std::string result;
    const uint64_t deadline = nowMs() + kClipboardTimeoutMs;
    bool timedOut = false;

    while (true) {
        const uint64_t now = nowMs();
        if (now >= deadline) {
            timedOut = true;
            break;
        }
        struct pollfd pfd {};
        pfd.fd = pipeFds[0];
        pfd.events = POLLIN;
        const int remaining = static_cast<int>(deadline - now);
        const int pr = poll(&pfd, 1, remaining);
        if (pr < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (pr == 0) {
            timedOut = true;
            break;
        }
        std::array<char, 1024> buf{};
        const ssize_t n = read(pipeFds[0], buf.data(), buf.size());
        if (n > 0) {
            const size_t take = std::min(static_cast<size_t>(n),
                                         kClipboardMaxBytes - result.size());
            result.append(buf.data(), take);
            if (result.size() >= kClipboardMaxBytes) {
                break;
            }
        } else if (n == 0) {
            break;
        } else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
            break;
        }
    }

    close(pipeFds[0]);
    if (timedOut) {
        kill(pid, SIGKILL);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    if (timedOut || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        return {};
    }
    return result;
}

std::string readSystemClipboard() {
    if (std::getenv("WAYLAND_DISPLAY") != nullptr) {
        static const char *const kWlPaste[] = {"wl-paste", "-n", nullptr};
        std::string out = readCommandWithTimeout(kWlPaste);
        if (!out.empty()) {
            return out;
        }
    }
    if (std::getenv("DISPLAY") != nullptr) {
        static const char *const kXclip[] = {"xclip", "-o", "-selection",
                                             "clipboard", nullptr};
        std::string out = readCommandWithTimeout(kXclip);
        if (!out.empty()) {
            return out;
        }
        static const char *const kXsel[] = {"xsel", "-ob", nullptr};
        return readCommandWithTimeout(kXsel);
    }
    return {};
}

void expandClipboardPlaceholder(std::string &text) {
    if (text.find(kClipboardPlaceholderUtf8) == std::string::npos) {
        return;
    }
    const std::string clip = readSystemClipboard();
    const std::string placeholder(kClipboardPlaceholderUtf8);
    size_t pos = 0;
    while ((pos = text.find(placeholder, pos)) != std::string::npos) {
        text.replace(pos, placeholder.size(), clip);
        pos += clip.size();
    }
}

void spawnDetachedSettingsApp() {
    const pid_t pid = fork();
    if (pid < 0) {
        return;
    }
    if (pid == 0) {
        setsid();
        const pid_t grand = fork();
        if (grand == 0) {
            const int devNull = open("/dev/null", O_RDWR);
            if (devNull >= 0) {
                dup2(devNull, STDIN_FILENO);
                dup2(devNull, STDOUT_FILENO);
                dup2(devNull, STDERR_FILENO);
                if (devNull > STDERR_FILENO) {
                    close(devNull);
                }
            }
            const char *argv[] = {"vietflow-settings", nullptr};
            execvp(argv[0], const_cast<char *const *>(argv));
            _exit(127);
        }
        _exit(0);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
}

bool isNavigationKey(fcitx::KeySym sym) {
    switch (sym) {
    case FcitxKey_Left:
    case FcitxKey_Up:
    case FcitxKey_Right:
    case FcitxKey_Down:
    case FcitxKey_Home:
    case FcitxKey_End:
    case FcitxKey_Page_Up:
    case FcitxKey_Page_Down:
    case FcitxKey_Delete:
        return true;
    default:
        return false;
    }
}

uint32_t keySymToChar(fcitx::KeySym sym) {
    if (const uint32_t ch = fcitx::Key::keySymToUnicode(sym); ch != 0) {
        return ch;
    }
    if (sym >= FcitxKey_KP_0 && sym <= FcitxKey_KP_9) {
        return static_cast<uint32_t>('0' + (sym - FcitxKey_KP_0));
    }
    switch (sym) {
    case FcitxKey_KP_Decimal:
        return '.';
    case FcitxKey_KP_Divide:
        return '/';
    case FcitxKey_KP_Multiply:
        return '*';
    case FcitxKey_KP_Subtract:
        return '-';
    case FcitxKey_KP_Add:
        return '+';
    default:
        return 0;
    }
}

bool isWordCompositionChar(uint32_t ch, int method) {
    if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')) {
        return true;
    }
    if ((method == VF_METHOD_VNI || method == VF_METHOD_TELEX_VNI) &&
        ch >= '0' && ch <= '9') {
        return true;
    }
    if ((method == VF_METHOD_TELEX || method == VF_METHOD_TELEX_VNI) &&
        (ch == '[' || ch == ']' || ch == '{' || ch == '}')) {
        return true;
    }
    if (method == VF_METHOD_VIQR &&
        (ch == '\'' || ch == '`' || ch == '?' || ch == '~' || ch == '.' ||
         ch == '^' || ch == '+' || ch == '(' || ch == '*' || ch == '-' ||
         ch == '\\')) {
        return true;
    }
    return false;
}

// Verify that the client's surrounding text immediately before the cursor
// ends with `expectedUtf8` (with no active selection), then delete it in
// exact Unicode codepoints. Returns true only when verified and deleted.
bool verifyAndDeleteSurroundingSuffix(fcitx::InputContext *ic,
                                      const std::string &expectedUtf8) {
    if (ic == nullptr || expectedUtf8.empty()) {
        return false;
    }
    if (!ic->capabilityFlags().test(fcitx::CapabilityFlag::SurroundingText)) {
        return false;
    }
    const auto &st = ic->surroundingText();
    if (!st.isValid() || st.cursor() != st.anchor()) {
        return false;
    }
    const std::string &full = st.text();
    const size_t totalChars = fcitx::utf8::lengthValidated(full);
    if (totalChars == fcitx::utf8::INVALID_LENGTH || st.cursor() > totalChars) {
        return false;
    }
    const char *cursorPtr = fcitx::utf8::nextNChar(full.c_str(), st.cursor());
    const size_t cursorByte = static_cast<size_t>(cursorPtr - full.c_str());
    if (cursorByte < expectedUtf8.size() || cursorByte > full.size()) {
        return false;
    }
    if (full.compare(cursorByte - expectedUtf8.size(), expectedUtf8.size(),
                     expectedUtf8) != 0) {
        return false;
    }
    const size_t cpLen = fcitx::utf8::lengthValidated(expectedUtf8);
    if (cpLen == 0 || cpLen == fcitx::utf8::INVALID_LENGTH) {
        return false;
    }
    ic->deleteSurroundingText(-static_cast<int>(cpLen),
                              static_cast<unsigned int>(cpLen));
    return true;
}

bool matchAppName(const std::string &progBase, const std::string &progFull,
                  const std::string &rawPattern, bool smartPrefix) {
    const std::string pattern = toLowerAscii(trimAscii(rawPattern));
    if (pattern.empty()) {
        return false;
    }
    if (progBase == pattern || progFull == pattern) {
        return true;
    }
    if (smartPrefix && progBase.rfind(pattern, 0) == 0) {
        return true;
    }
    return false;
}

} // namespace

std::string RuntimeConfig::defaultJsonPath() {
    if (const char *xdg = std::getenv("XDG_CONFIG_HOME");
        xdg != nullptr && xdg[0] != '\0') {
        return std::string(xdg) + "/vietflow/vietflow_config.json";
    }
    if (const char *home = std::getenv("HOME");
        home != nullptr && home[0] != '\0') {
        return std::string(home) + "/.config/vietflow/vietflow_config.json";
    }
    return "vietflow_config.json";
}

bool RuntimeConfig::loadFromJsonFile(const std::string &path) {
    try {
        std::ifstream f(path, std::ios::binary);
        if (!f) {
            return false;
        }
        json j = json::parse(f);
        if (!j.is_object()) {
            return false;
        }

        enabled = j.value("enabled", enabled);
        inputMethod = std::clamp(j.value("method", inputMethod), 0, 5);
        charset = std::clamp(j.value("charset", charset), 0, 4);
        spellCheck = j.value("spell_check", spellCheck);
        modernStyle = j.value("modern_style", modernStyle);
        autoRestore = j.value("auto_restore", autoRestore);
        freeMarking = j.value("free_marking", freeMarking);
        enableMacro = j.value("enable_macro", enableMacro);
        allowMacroWhenDisabled =
            j.value("allow_macro_when_disabled", allowMacroWhenDisabled);
        autoSwitchByTyping =
            j.value("auto_switch_by_typing", autoSwitchByTyping);
        pauseAutoAfterManual =
            j.value("pause_auto_after_manual", pauseAutoAfterManual);
        fixShiftLag = j.value("fix_shift_lag", fixShiftLag);
        typingTimeoutMs = std::clamp<uint64_t>(
            j.value("typing_timeout_ms", typingTimeoutMs), 0, 10000);
        uiLanguage = std::clamp(j.value("ui_language", uiLanguage), 0, 1);
        hotkeyMode = j.value("hotkey_mode", hotkeyMode);

        smartPrefixMatching =
            j.value("smart_prefix_matching", smartPrefixMatching);
        lockHotkeysInExcludedApps =
            j.value("lock_hotkeys_in_excluded_apps", lockHotkeysInExcludedApps);
        rememberPerAppMode =
            j.value("remember_per_app_mode", rememberPerAppMode);
        autoExcludeApps = j.value("auto_exclude_apps", autoExcludeApps);

        if (j.contains("excluded_apps") && j["excluded_apps"].is_array()) {
            excludedApps = j["excluded_apps"].get<std::vector<std::string>>();
        }
        if (j.contains("app_profiles") && j["app_profiles"].is_object()) {
            appProfiles.clear();
            for (const auto &[name, val] : j["app_profiles"].items()) {
                if (!val.is_object()) {
                    continue;
                }
                AppProfileOverride prof;
                if (val.contains("method") && val["method"].is_number_integer()) {
                    prof.method = std::clamp(val["method"].get<int>(), 0, 5);
                }
                if (val.contains("charset") &&
                    val["charset"].is_number_integer()) {
                    prof.charset = std::clamp(val["charset"].get<int>(), 0, 4);
                }
                if (val.contains("allow_macro") &&
                    val["allow_macro"].is_boolean()) {
                    prof.allowMacro = val["allow_macro"].get<bool>() ? 1 : 0;
                }
                appProfiles[toLowerAscii(name)] = prof;
            }
        }

        foreignInitials = j.value("foreign_initials", foreignInitials);
        if (j.contains("english_keywords") &&
            j["english_keywords"].is_array()) {
            customEnglishWords =
                j["english_keywords"].get<std::vector<std::string>>();
        }
        if (j.contains("english_keywords_removed") &&
            j["english_keywords_removed"].is_array()) {
            removedEnglishWords =
                j["english_keywords_removed"].get<std::vector<std::string>>();
        }
        if (j.contains("macros") && j["macros"].is_object()) {
            macros.clear();
            for (const auto &[k, v] : j["macros"].items()) {
                if (v.is_string() && !k.empty()) {
                    macros[toLowerAscii(k)] = v.get<std::string>();
                }
            }
        }

        toggleModeKeys = VietFlowEngine::parseHotkeyMode(hotkeyMode);
        return true;
    } catch (...) {
        return false;
    }
}

void RuntimeConfig::loadFromFcitxConfig(const VietFlowConfig &cfg) {
    enabled = true;
    inputMethod = static_cast<int>(*cfg.inputMethod);
    charset = static_cast<int>(*cfg.charset);
    spellCheck = *cfg.spellCheck;
    modernStyle = *cfg.modernStyle;
    autoRestore = *cfg.autoRestore;
    freeMarking = *cfg.freeMarking;
    enableMacro = *cfg.enableMacro;
    allowMacroWhenDisabled = false;
    autoSwitchByTyping = *cfg.autoSwitchByTyping;
    pauseAutoAfterManual = true;
    fixShiftLag = *cfg.fixShiftLag;
    typingTimeoutMs = 0;
    smartPrefixMatching = false;
    lockHotkeysInExcludedApps = true;
    rememberPerAppMode = false;
    autoExcludeApps = false;
    excludedApps = *cfg.excludedApps;
    appProfiles.clear();
    foreignInitials = *cfg.foreignInitials;
    customEnglishWords = *cfg.customEnglishWords;
    removedEnglishWords = *cfg.removedEnglishWords;
    macros.clear();
    for (const auto &entry : *cfg.macros) {
        if (!entry.trigger->empty()) {
            macros[toLowerAscii(*entry.trigger)] = *entry.replacement;
        }
    }
    toggleModeKeys = *cfg.toggleModeKey;
}

fcitx::KeyList VietFlowEngine::parseHotkeyMode(const std::string &hotkeyMode) {
    fcitx::KeyList keys;
    const std::string trimmed = trimAscii(hotkeyMode);
    if (trimmed.empty()) {
        return keys;
    }

    auto addKey = [&keys](const char *spec) {
        fcitx::Key k(spec);
        if (k.isValid()) {
            keys.push_back(k);
        }
    };

    if (trimmed == "CtrlShift") {
        addKey("Control+Shift_L");
        addKey("Control+Shift_R");
        addKey("Shift+Control_L");
        addKey("Shift+Control_R");
        return keys;
    }
    if (trimmed == "AltShift") {
        addKey("Alt+Shift_L");
        addKey("Alt+Shift_R");
        addKey("Shift+Alt_L");
        addKey("Shift+Alt_R");
        return keys;
    }
    if (trimmed == "AltZ") {
        addKey("Alt+z");
        addKey("Alt+Z");
        return keys;
    }
    if (trimmed == "CtrlSpace") {
        addKey("Control+space");
        return keys;
    }
    if (trimmed == "ShiftSpace") {
        addKey("Shift+space");
        return keys;
    }
    if (trimmed == "CapsLock") {
        addKey("Caps_Lock");
        return keys;
    }
    if (trimmed == "WinSpace") {
        addKey("Super+space");
        return keys;
    }

    // Parse custom "Ctrl + Alt + V" style strings into Fcitx key spec.
    std::string normalized;
    size_t start = 0;
    while (start < trimmed.size()) {
        size_t plus = trimmed.find('+', start);
        std::string token = trimAscii(
            plus == std::string::npos ? trimmed.substr(start)
                                      : trimmed.substr(start, plus - start));
        const std::string lower = toLowerAscii(token);
        if (!token.empty()) {
            if (!normalized.empty()) {
                normalized.push_back('+');
            }
            if (lower == "ctrl" || lower == "control") {
                normalized += "Control";
            } else if (lower == "alt") {
                normalized += "Alt";
            } else if (lower == "shift") {
                normalized += "Shift";
            } else if (lower == "win" || lower == "super") {
                normalized += "Super";
            } else if (lower == "space") {
                normalized += "space";
            } else if (lower == "capslock") {
                normalized += "Caps_Lock";
            } else if (lower == "tab") {
                normalized += "Tab";
            } else if (lower == "~") {
                normalized += "grave";
            } else if (token.size() == 1 &&
                       std::isalpha(static_cast<unsigned char>(token[0]))) {
                normalized.push_back(static_cast<char>(
                    std::tolower(static_cast<unsigned char>(token[0]))));
            } else {
                normalized += token;
            }
        }
        if (plus == std::string::npos) {
            break;
        }
        start = plus + 1;
    }
    if (!normalized.empty()) {
        addKey(normalized.c_str());
    }
    return keys;
}

VietFlowState::VietFlowState() : engine_(vf_engine_create()) {}

VietFlowState::~VietFlowState() {
    if (engine_ != nullptr) {
        vf_engine_destroy(engine_);
        engine_ = nullptr;
    }
}

void VietFlowState::syncConfig(const RuntimeConfig &config, uint64_t version,
                               const std::string &programBase,
                               bool canSurrounding) {
    if (engine_ == nullptr) {
        return;
    }

    int method = config.inputMethod;
    int charset = config.charset;
    bool enableMacro = config.enableMacro;

    if (!programBase.empty()) {
        auto it = config.appProfiles.find(programBase);
        if (it == config.appProfiles.end() && config.smartPrefixMatching) {
            for (const auto &[name, prof] : config.appProfiles) {
                if (!name.empty() && programBase.rfind(name, 0) == 0) {
                    it = config.appProfiles.find(name);
                    break;
                }
            }
        }
        if (it != config.appProfiles.end()) {
            if (it->second.method >= 0) {
                method = it->second.method;
            }
            if (it->second.charset >= 0) {
                charset = it->second.charset;
            }
            if (it->second.allowMacro >= 0) {
                enableMacro = (it->second.allowMacro != 0);
            }
        }
    }

    effectiveMethod_ = method;
    vf_engine_set_method(engine_, static_cast<uint8_t>(method));
    vf_engine_set_charset(engine_, static_cast<uint8_t>(charset));
    vf_engine_set_spell_check(engine_, config.spellCheck);
    vf_engine_set_modern_style(engine_, config.modernStyle);
    vf_engine_set_auto_restore(engine_, config.autoRestore);
    vf_engine_set_free_marking(engine_, config.freeMarking);
    vf_engine_set_enable_macro(engine_, enableMacro);
    vf_engine_set_auto_switch_by_typing(engine_, config.autoSwitchByTyping);
    vf_engine_set_fix_shift_lag(engine_, config.fixShiftLag);
    vf_engine_set_typing_timeout_ms(engine_, config.typingTimeoutMs);
    vf_engine_set_can_rewrite_previous_word(engine_, canSurrounding);

    vf_engine_set_foreign_initials(
        engine_,
        reinterpret_cast<const uint8_t *>(config.foreignInitials.data()),
        config.foreignInitials.size());

    const std::string customKw = joinNewline(config.customEnglishWords);
    vf_engine_set_custom_english_keywords(
        engine_, reinterpret_cast<const uint8_t *>(customKw.data()),
        customKw.size());

    const std::string removedKw = joinNewline(config.removedEnglishWords);
    vf_engine_set_removed_english_keywords(
        engine_, reinterpret_cast<const uint8_t *>(removedKw.data()),
        removedKw.size());

    vf_engine_clear_macros(engine_);
    for (const auto &[trig, repl] : config.macros) {
        if (!trig.empty()) {
            vf_engine_add_macro(
                engine_, reinterpret_cast<const uint8_t *>(trig.data()),
                trig.size(), reinterpret_cast<const uint8_t *>(repl.data()),
                repl.size());
        }
    }

    syncedVersion_ = version;
    syncedProgram_ = programBase;
    syncedSurrounding_ = canSurrounding;
}

void VietFlowState::resetEngine() {
    if (engine_ != nullptr) {
        vf_engine_reset(engine_);
    }
}

void VietFlowState::resetWord() {
    if (engine_ != nullptr) {
        vf_engine_reset_word(engine_);
    }
}

VietFlowEngine::VietFlowEngine(fcitx::Instance *instance)
    : instance_(instance), factory_([this](fcitx::InputContext &ic) {
          auto *state = new VietFlowState();
          state->setVietnameseMode(runtimeConfig_.enabled);
          const bool canSurrounding = ic.capabilityFlags().test(
              fcitx::CapabilityFlag::SurroundingText);
          state->syncConfig(runtimeConfig_, configVersion_,
                            basenameLower(ic.program()), canSurrounding);
          return state;
      }) {
    instance_->inputContextManager().registerProperty("vietflowState",
                                                      &factory_);

    settingsAction_.setIcon("fcitx-vietflow");
    settingsActionConn_ = settingsAction_.connect<fcitx::SimpleAction::Activated>(
        [](fcitx::InputContext *) { spawnDetachedSettingsApp(); });
    instance_->userInterfaceManager().registerAction("vietflow-settings",
                                                     &settingsAction_);

    reloadConfig();
}

void VietFlowEngine::updateTrayActionLabels() {
    if (runtimeConfig_.uiLanguage == 1) {
        settingsAction_.setShortText("VietFlow Settings");
        settingsAction_.setLongText("Open VietFlow ImGui Control Panel");
    } else {
        settingsAction_.setShortText("Cài đặt VietFlow");
        settingsAction_.setLongText("Mở bảng điều khiển VietFlow (ImGui)");
    }
}

void VietFlowEngine::reloadConfig() {
    fcitx::readAsIni(config_, kConfigPath);

    RuntimeConfig next;
    next.loadFromFcitxConfig(config_);
    const std::string jsonPath = RuntimeConfig::defaultJsonPath();
    if (next.loadFromJsonFile(jsonPath)) {
        // Merge Fcitx5 ToggleModeKey if explicitly configured in INI.
        for (const auto &k : *config_.toggleModeKey) {
            next.toggleModeKeys.push_back(k);
        }
    }

    const bool enabledChanged = (next.enabled != runtimeConfig_.enabled);
    runtimeConfig_ = std::move(next);
    ++configVersion_;
    updateTrayActionLabels();

    instance_->inputContextManager().foreach([this, enabledChanged](
                                                 fcitx::InputContext *ic) {
        if (auto *state = ic->propertyFor(&factory_)) {
            if (enabledChanged) {
                state->setVietnameseMode(runtimeConfig_.enabled);
                state->clearEnBuffer();
            }
            const bool canSurrounding = ic->capabilityFlags().test(
                fcitx::CapabilityFlag::SurroundingText);
            state->syncConfig(runtimeConfig_, configVersion_,
                              basenameLower(ic->program()), canSurrounding);
        }
        settingsAction_.update(ic);
        ic->updateUserInterface(fcitx::UserInterfaceComponent::StatusArea);
        return true;
    });
}

void VietFlowEngine::setConfig(const fcitx::RawConfig &rawConfig) {
    config_.load(rawConfig, true);
    fcitx::safeSaveAsIni(config_, kConfigPath);
    reloadConfig();
}

std::string VietFlowEngine::subModeLabelImpl(const fcitx::InputMethodEntry &,
                                             fcitx::InputContext &ic) {
    if (isAppExcluded(&ic)) {
        return "EN";
    }
    int method = runtimeConfig_.inputMethod;
    if (const auto *state = ic.propertyFor(&factory_)) {
        if (!state->vietnameseMode()) {
            return "EN";
        }
        method = state->effectiveMethod();
    }
    switch (method) {
    case VF_METHOD_TELEX:
        return "Telex";
    case VF_METHOD_VNI:
        return "VNI";
    case VF_METHOD_VIQR:
        return "VIQR";
    case VF_METHOD_SIMPLE_TELEX:
        return "STelex";
    case VF_METHOD_TELEX_SIMPLE2:
        return "STelex2";
    case VF_METHOD_TELEX_VNI:
        return "T+VNI";
    default:
        return "VI";
    }
}

void VietFlowEngine::clearPreeditVisual(fcitx::InputContext *ic,
                                        VietFlowState *state) {
    ic->inputPanel().reset();
    ic->updatePreedit();
    ic->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
    state->setHasPreedit(false);
}

void VietFlowEngine::clearPreeditAndResetWord(fcitx::InputContext *ic,
                                              VietFlowState *state) {
    clearPreeditVisual(ic, state);
    state->resetWord();
}

void VietFlowEngine::clearPreeditAndResetFull(fcitx::InputContext *ic,
                                              VietFlowState *state) {
    clearPreeditVisual(ic, state);
    state->resetEngine();
}

void VietFlowEngine::updatePreeditText(fcitx::InputContext *ic,
                                       VietFlowState *state,
                                       const std::string &utf8) {
    const bool useClientPreedit =
        ic->capabilityFlags().test(fcitx::CapabilityFlag::Preedit) &&
        ic->isPreeditEnabled();

    fcitx::Text preedit;
    if (!utf8.empty()) {
        const auto formatFlag =
            (useClientPreedit &&
             ic->capabilityFlags().test(fcitx::CapabilityFlag::FormattedPreedit))
                ? fcitx::TextFormatFlag::Underline
                : fcitx::TextFormatFlag::NoFlag;
        preedit.append(utf8, formatFlag);
        preedit.setCursor(static_cast<int>(utf8.size()));
    }

    if (useClientPreedit) {
        ic->inputPanel().setClientPreedit(preedit);
        ic->updatePreedit();
    } else {
        ic->inputPanel().setPreedit(preedit);
        ic->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
    }
    state->setHasPreedit(!utf8.empty());
}

bool VietFlowEngine::tryConsumeReopenedPreedit(fcitx::InputContext *ic,
                                               VietFlowState *state) {
    if (state->hasPreedit()) {
        return true;
    }
    VfOwnedUtf8 reopenedRaw = {};
    if (!vf_engine_take_reopened_preedit_owned(state->engine(), &reopenedRaw)) {
        return true;
    }
    const std::string reopened = takeOwnedUtf8(reopenedRaw);
    if (reopened.empty()) {
        return true;
    }
    if (!verifyAndDeleteSurroundingSuffix(ic, reopened)) {
        state->resetEngine();
        return false;
    }
    return true;
}

void VietFlowEngine::commitCurrentPreedit(fcitx::InputContext *ic,
                                          VietFlowState *state,
                                          bool resetFull) {
    VfOwnedUtf8 output = {};
    std::string text;
    if (vf_engine_get_preedit_owned(state->engine(), &output)) {
        text = takeOwnedUtf8(output);
    }
    if (resetFull) {
        clearPreeditAndResetFull(ic, state);
    } else {
        clearPreeditAndResetWord(ic, state);
    }
    if (!text.empty()) {
        ic->commitString(text);
    }
}

void VietFlowEngine::commitWithBreak(fcitx::InputContext *ic,
                                     VietFlowState *state, uint32_t breakChar,
                                     bool resetFull) {
    const uint32_t effectiveBreak = (breakChar != 0) ? breakChar : '\n';
    VfOwnedUtf8 output = {};
    if (vf_engine_finish_on_break_owned(state->engine(), effectiveBreak,
                                        &output)) {
        std::string text = takeOwnedUtf8(output);
        expandClipboardPlaceholder(text);
        if (breakChar != 0 && breakChar < 0x80) {
            text.push_back(static_cast<char>(breakChar));
        }
        // Apply AutoSwitch BEFORE any reset (vf_engine_reset clears the request).
        applyAutoSwitchRequest(ic, state);
        if (resetFull) {
            clearPreeditAndResetFull(ic, state);
        } else {
            clearPreeditAndResetWord(ic, state);
        }
        if (!text.empty()) {
            ic->commitString(text);
        }
    } else {
        if (resetFull) {
            clearPreeditAndResetFull(ic, state);
        } else {
            clearPreeditAndResetWord(ic, state);
        }
    }
}

bool VietFlowEngine::isProgramExcluded(const std::string &program) const {
    if (program.empty()) {
        return false;
    }
    const std::string progBase = basenameLower(program);
    const std::string progFull = toLowerAscii(program);

    if (runtimeConfig_.autoExcludeApps) {
        for (const char *term : kLinuxTerminals) {
            if (progBase == term) {
                return true;
            }
        }
    }

    for (const auto &rawPattern : runtimeConfig_.excludedApps) {
        if (matchAppName(progBase, progFull, rawPattern,
                         runtimeConfig_.smartPrefixMatching)) {
            return true;
        }
    }
    return false;
}

bool VietFlowEngine::isAppExcluded(const fcitx::InputContext *ic) const {
    if (ic == nullptr) {
        return false;
    }
    return isProgramExcluded(ic->program());
}

bool VietFlowEngine::matchesToggleHotkey(const fcitx::Key &key) const {
    if (runtimeConfig_.toggleModeKeys.empty()) {
        return false;
    }
    return key.checkKeyList(runtimeConfig_.toggleModeKeys);
}

void VietFlowEngine::ensureStateSynced(fcitx::InputContext *ic,
                                       VietFlowState *state) {
    const std::string progBase = basenameLower(ic->program());
    const bool canSurrounding =
        ic->capabilityFlags().test(fcitx::CapabilityFlag::SurroundingText);
    if (state->syncedVersion() != configVersion_ ||
        state->syncedProgram() != progBase ||
        state->syncedSurrounding() != canSurrounding) {
        state->syncConfig(runtimeConfig_, configVersion_, progBase,
                          canSurrounding);
    }
}

void VietFlowEngine::applyAutoSwitchRequest(fcitx::InputContext *ic,
                                            VietFlowState *state) {
    const int8_t req = vf_engine_take_auto_switch_request(state->engine());
    if (req < 0) {
        return;
    }
    if (runtimeConfig_.pauseAutoAfterManual &&
        nowMs() < state->manualTogglePauseUntilMs()) {
        return;
    }
    if (req == 0 && state->vietnameseMode()) {
        // Only enter raw English passthrough when the client supports
        // SurroundingText so [E] -> [V] can rewrite the transition word.
        if (ic->capabilityFlags().test(
                fcitx::CapabilityFlag::SurroundingText)) {
            state->setVietnameseMode(false);
            state->clearEnBuffer();
            ic->updateUserInterface(fcitx::UserInterfaceComponent::StatusArea);
        }
    } else if (req == 1 && !state->vietnameseMode()) {
        state->setVietnameseMode(true);
        state->clearEnBuffer();
        ic->updateUserInterface(fcitx::UserInterfaceComponent::StatusArea);
    }
}

void VietFlowEngine::handleEnglishModeBreak(fcitx::InputContext *ic,
                                            VietFlowState *state,
                                            uint32_t breakChar,
                                            fcitx::KeyEvent &event,
                                            bool consumeOnCommit) {
    if (state->enBuffer().empty()) {
        return;
    }

    const std::string rawWord = state->enBuffer();
    state->clearEnBuffer();

    // Expand macros while in English mode if explicitly allowed.
    if (runtimeConfig_.enableMacro && runtimeConfig_.allowMacroWhenDisabled) {
        const auto it = runtimeConfig_.macros.find(toLowerAscii(rawWord));
        if (it != runtimeConfig_.macros.end()) {
            std::string expanded = it->second;
            expandClipboardPlaceholder(expanded);
            if (breakChar != 0 && breakChar < 0x80) {
                expanded.push_back(static_cast<char>(breakChar));
            }
            if (verifyAndDeleteSurroundingSuffix(ic, rawWord)) {
                ic->commitString(expanded);
                if (consumeOnCommit) {
                    event.filterAndAccept();
                }
                return;
            }
        }
    }

    VfOwnedUtf8 output = {};
    size_t backspaces = 0;
    if (vf_engine_check_english_word_at_break_owned(
            state->engine(), reinterpret_cast<const uint8_t *>(rawWord.data()),
            rawWord.size(), breakChar, &output, &backspaces)) {
        const std::string composed = takeOwnedUtf8(output);
        applyAutoSwitchRequest(ic, state);
        if (!composed.empty() && backspaces > 0 &&
            verifyAndDeleteSurroundingSuffix(ic, rawWord)) {
            ic->commitString(composed);
            if (consumeOnCommit) {
                event.filterAndAccept();
            }
        }
        return;
    }

    vf_engine_push_english_word_lookback(
        state->engine(), reinterpret_cast<const uint8_t *>(rawWord.data()),
        rawWord.size());
}

void VietFlowEngine::handleEnglishModeKey(fcitx::InputContext *ic,
                                          VietFlowState *state,
                                          fcitx::KeyEvent &event) {
    const fcitx::Key key = event.key();
    const fcitx::KeyStates nonShiftMods{
        fcitx::KeyState::Ctrl, fcitx::KeyState::Alt, fcitx::KeyState::Super,
        fcitx::KeyState::Hyper};
    if (key.states().testAny(nonShiftMods)) {
        state->clearEnBuffer();
        return;
    }

    const fcitx::KeySym sym = key.sym();
    if (sym == FcitxKey_BackSpace) {
        if (!state->enBuffer().empty()) {
            state->enBuffer().pop_back();
        }
        return;
    }

    if (sym == FcitxKey_Escape || isNavigationKey(sym)) {
        state->clearEnBuffer();
        return;
    }

    if (sym == FcitxKey_Return || sym == FcitxKey_KP_Enter ||
        sym == FcitxKey_Tab) {
        handleEnglishModeBreak(ic, state, 0, event, false);
        return;
    }

    if (sym == FcitxKey_space) {
        handleEnglishModeBreak(ic, state, ' ', event, true);
        return;
    }

    const uint32_t ch = keySymToChar(sym);
    if (ch == 0) {
        state->clearEnBuffer();
        return;
    }

    const bool isWordChar =
        (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
        (ch >= '0' && ch <= '9') ||
        (state->effectiveMethod() == VF_METHOD_TELEX &&
         (ch == '[' || ch == ']' || ch == '{' || ch == '}'));

    if (isWordChar) {
        if (state->enBuffer().size() < 32) {
            state->enBuffer().push_back(static_cast<char>(ch));
        } else {
            state->clearEnBuffer();
        }
        return;
    }

    handleEnglishModeBreak(ic, state, ch, event, true);
}

void VietFlowEngine::handleBackspace(fcitx::InputContext *ic,
                                     VietFlowState *state,
                                     fcitx::KeyEvent &event) {
    if (!state->hasPreedit()) {
        if (vf_engine_is_empty(state->engine())) {
            // Notify core of an external Backspace while no preedit is open so
            // Space + Backspace can reopen the committed syllable or rebalance
            // an earlier vowel when SurroundingText is supported.
            VfOwnedUtf8 expectedRaw = {};
            VfOwnedUtf8 updatedRaw = {};
            const uint8_t rewrite = vf_engine_notify_external_backspace_owned(
                state->engine(), &expectedRaw, &updatedRaw);
            const std::string expected = takeOwnedUtf8(expectedRaw);
            const std::string updated = takeOwnedUtf8(updatedRaw);
            if (rewrite != 0 && !expected.empty()) {
                if (verifyAndDeleteSurroundingSuffix(ic, expected)) {
                    if (!updated.empty()) {
                        ic->commitString(updated);
                    }
                    event.filterAndAccept();
                } else {
                    state->resetEngine();
                }
            }
            return;
        }

        // Core holds a reopened committed word from the previous Backspace.
        // We MUST delete that committed word from SurroundingText before
        // editing it in preedit, otherwise the word will be duplicated.
        if (!tryConsumeReopenedPreedit(ic, state)) {
            return;
        }
    }

    VfOwnedUtf8 output = {};
    if (!vf_engine_process_backspace_owned(state->engine(), &output)) {
        clearPreeditAndResetWord(ic, state);
        return;
    }

    std::string remaining = takeOwnedUtf8(output);
    if (remaining.empty()) {
        clearPreeditAndResetWord(ic, state);
    } else {
        updatePreeditText(ic, state, remaining);
    }
    event.filterAndAccept();
}

void VietFlowEngine::keyEvent(const fcitx::InputMethodEntry &,
                              fcitx::KeyEvent &event) {
    if (event.isRelease()) {
        return;
    }

    auto *ic = event.inputContext();
    auto *state = ic->propertyFor(&factory_);
    if (state == nullptr || state->engine() == nullptr) {
        return;
    }

    ensureStateSynced(ic, state);

    const bool excluded = isAppExcluded(ic);
    if (ic->capabilityFlags().test(fcitx::CapabilityFlag::Password) ||
        (excluded && runtimeConfig_.lockHotkeysInExcludedApps)) {
        if (state->hasPreedit()) {
            clearPreeditAndResetFull(ic, state);
        } else {
            state->resetEngine();
        }
        state->clearEnBuffer();
        return;
    }

    const fcitx::Key key = event.key();
    if (matchesToggleHotkey(key)) {
        if (state->hasPreedit()) {
            commitCurrentPreedit(ic, state, true);
        } else {
            state->resetEngine();
        }
        state->clearEnBuffer();
        const bool nextMode = !state->vietnameseMode();
        state->setVietnameseMode(nextMode);
        if (runtimeConfig_.pauseAutoAfterManual) {
            state->setManualTogglePauseUntilMs(nowMs() + kManualTogglePauseMs);
        }
        if (runtimeConfig_.rememberPerAppMode && !ic->program().empty()) {
            perAppModes_[basenameLower(ic->program())] = nextMode;
        }
        ic->updateUserInterface(fcitx::UserInterfaceComponent::StatusArea);
        event.filterAndAccept();
        return;
    }

    if (excluded) {
        if (state->hasPreedit()) {
            clearPreeditAndResetFull(ic, state);
        } else {
            state->resetEngine();
        }
        state->clearEnBuffer();
        return;
    }

    if (key.isModifier()) {
        return;
    }

    if (!state->vietnameseMode()) {
        handleEnglishModeKey(ic, state, event);
        return;
    }

    const fcitx::KeyStates nonShiftMods{
        fcitx::KeyState::Ctrl, fcitx::KeyState::Alt, fcitx::KeyState::Super,
        fcitx::KeyState::Hyper};
    if (key.states().testAny(nonShiftMods)) {
        if (state->hasPreedit()) {
            commitWithBreak(ic, state, 0, true);
        } else {
            state->resetEngine();
        }
        return;
    }

    const fcitx::KeySym sym = key.sym();
    if (sym == FcitxKey_BackSpace) {
        handleBackspace(ic, state, event);
        return;
    }

    if (sym == FcitxKey_Escape) {
        if (state->hasPreedit()) {
            // Commit preedit without swallowing Escape so Vim/dialogs work on 1 press.
            commitCurrentPreedit(ic, state, true);
        } else {
            state->resetEngine();
        }
        return;
    }

    if (sym == FcitxKey_Return || sym == FcitxKey_KP_Enter ||
        sym == FcitxKey_Tab) {
        if (state->hasPreedit()) {
            commitWithBreak(ic, state, 0, true);
        } else {
            state->resetEngine();
        }
        return;
    }

    if (sym == FcitxKey_space) {
        if (state->hasPreedit()) {
            commitWithBreak(ic, state, ' ', false);
            event.filterAndAccept();
        } else {
            if (!vf_engine_is_empty(state->engine())) {
                // Reopened word is already committed in the editor; do NOT commit again.
                state->resetEngine();
            } else if (vf_engine_has_word_history(state->engine())) {
                vf_engine_notify_external_break(state->engine(), ' ');
            }
        }
        return;
    }

    if (isNavigationKey(sym)) {
        if (state->hasPreedit()) {
            commitWithBreak(ic, state, 0, true);
        } else {
            state->resetEngine();
        }
        return;
    }

    const uint32_t ch = keySymToChar(sym);
    if (ch == 0) {
        if (state->hasPreedit()) {
            commitWithBreak(ic, state, 0, true);
        } else {
            state->resetEngine();
        }
        return;
    }

    // When no live preedit is displayed on screen:
    // - Non-composition punctuation passes through (resetting any unconsumed
    //   reopened syllable so it is never duplicated).
    // - Composition keys consume any reopened syllable by verifying and
    //   deleting it from SurroundingText before feeding the key to core.
    if (!state->hasPreedit()) {
        if (!isWordCompositionChar(ch, state->effectiveMethod())) {
            if (!vf_engine_is_empty(state->engine())) {
                state->resetEngine();
            } else if (vf_engine_has_word_history(state->engine())) {
                vf_engine_notify_external_break(state->engine(), ch);
            }
            return;
        }
        tryConsumeReopenedPreedit(ic, state);
    }

    VfOwnedUtf8 output = {};
    const uint8_t action =
        vf_engine_process_ime_key_owned(state->engine(), ch, nowMs(), &output);
    const std::string text = takeOwnedUtf8(output);

    switch (action) {
    case VF_IME_PASSTHROUGH:
        return;
    case VF_IME_UPDATE_PREEDIT:
        if (text.empty()) {
            clearPreeditAndResetWord(ic, state);
        } else {
            updatePreeditText(ic, state, text);
        }
        event.filterAndAccept();
        return;
    case VF_IME_COMMIT_CONSUME: {
        std::string committed = text;
        expandClipboardPlaceholder(committed);
        applyAutoSwitchRequest(ic, state);
        clearPreeditAndResetWord(ic, state);
        if (!committed.empty()) {
            ic->commitString(committed);
        }
        event.filterAndAccept();
        return;
    }
    case VF_IME_COMMIT_FORWARD: {
        std::string committed = text;
        expandClipboardPlaceholder(committed);
        applyAutoSwitchRequest(ic, state);
        clearPreeditAndResetWord(ic, state);
        if (!committed.empty()) {
            ic->commitString(committed);
        }
        return;
    }
    default:
        return;
    }
}

void VietFlowEngine::activate(const fcitx::InputMethodEntry &,
                              fcitx::InputContextEvent &event) {
    auto *ic = event.inputContext();
    ic->statusArea().addAction(fcitx::StatusGroup::InputMethod,
                               &settingsAction_);
    if (auto *state = ic->propertyFor(&factory_)) {
        ensureStateSynced(ic, state);
        if (runtimeConfig_.rememberPerAppMode && !ic->program().empty()) {
            const std::string prog = basenameLower(ic->program());
            if (auto it = perAppModes_.find(prog); it != perAppModes_.end()) {
                state->setVietnameseMode(it->second);
            }
        }
    }
}

void VietFlowEngine::deactivate(const fcitx::InputMethodEntry &,
                                fcitx::InputContextEvent &event) {
    auto *ic = event.inputContext();
    if (auto *state = ic->propertyFor(&factory_)) {
        state->clearEnBuffer();
        if (state->hasPreedit()) {
            commitCurrentPreedit(ic, state, true);
        } else {
            clearPreeditAndResetFull(ic, state);
        }
    }
}

void VietFlowEngine::reset(const fcitx::InputMethodEntry &,
                           fcitx::InputContextEvent &event) {
    auto *ic = event.inputContext();
    if (auto *state = ic->propertyFor(&factory_)) {
        state->clearEnBuffer();
        clearPreeditAndResetFull(ic, state);
    }
}

} // namespace vietflow

#ifdef FCITX_ADDON_FACTORY_V2
FCITX_ADDON_FACTORY_V2(vietflow, vietflow::VietFlowFactory)
#else
FCITX_ADDON_FACTORY(vietflow::VietFlowFactory)
#endif
