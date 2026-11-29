// VietFlow TSF: separate immutable configuration and foreground focus mappings.
// Licensed under GPLv3.
#include "ipc.h"
#include <cstdlib>
#include <cstring>
#include <string>

static constexpr wchar_t CONFIG_MAP_NAME[] = L"Local\\VietFlow_TSF_Config_v2";
static constexpr wchar_t FOCUS_MAP_NAME[] = L"Local\\VietFlow_TSF_Focus_v2";

static TsfSharedConfig DisabledFallback() {
    TsfSharedConfig c = {};
    c.enabled = 0;
    c.method = 0;
    c.charset = 0;
    c.modern_style = 1;
    c.spell_check = 1;
    c.free_marking = 1;
    c.auto_restore = 1;
    c.auto_switch_by_typing = 1;
    c.enable_macro = 1;
    c.version = 2;
    return c;
}

static TsfSharedConfig EnabledStandaloneDefaults() {
    TsfSharedConfig c = DisabledFallback();
    c.enabled = 1;
    return c;
}

// Do not trust a mapping merely because its version and sequence match.
// Bad enum values otherwise wrap in the C ABI's uint8_t and malformed
// booleans get silently interpreted as enabled in the text processor.
static bool IsValidTsfConfig(const TsfSharedConfig& c) {
    auto validFlag = [](uint32_t value) { return value <= 1; };
    return c.version == 2
        && c.method <= 5     // core InputMethod (Telex .. TelexVni)
        && c.charset <= 4    // core CharsetId (Unicode .. VIQR)
        && c.reserved == 0
        && validFlag(c.enabled)
        && validFlag(c.modern_style)
        && validFlag(c.spell_check)
        && validFlag(c.free_marking)
        && validFlag(c.auto_restore)
        && validFlag(c.auto_switch_by_typing)
        && validFlag(c.enable_macro);
}

static void ParseJsonBoolField(const std::string& json, const char* key, uint32_t& out) {
    const std::string needle = std::string("\"") + key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) {
        ++pos;
    }
    if (json.compare(pos, 4, "true") == 0) out = 1;
    else if (json.compare(pos, 5, "false") == 0) out = 0;
}

static void ParseJsonUintField(const std::string& json, const char* key, uint32_t maxVal, uint32_t& out) {
    const std::string needle = std::string("\"") + key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) {
        ++pos;
    }
    if (pos >= json.size() || json[pos] < '0' || json[pos] > '9') return;
    unsigned long v = std::strtoul(json.c_str() + pos, nullptr, 10);
    if (v <= maxVal) {
        out = static_cast<uint32_t>(v);
    }
}

SharedConfigReader::SharedConfigReader(const wchar_t* configName, const wchar_t* focusName)
    : m_cached(DisabledFallback()),
      m_standaloneCached(EnabledStandaloneDefaults()),
      m_isDefaultMapping(configName == nullptr && focusName == nullptr),
      m_configName(configName ? configName : CONFIG_MAP_NAME),
      m_focusName(focusName ? focusName : FOCUS_MAP_NAME) {
    EnsureMaps();
}

void SharedConfigReader::EnsureMaps() {
    if (!m_pView) {
        if (!m_hMapping)
            m_hMapping = OpenFileMappingW(FILE_MAP_READ, FALSE, m_configName);
        if (m_hMapping) {
            m_pView = static_cast<const TsfSharedConfig*>(
                MapViewOfFile(m_hMapping, FILE_MAP_READ, 0, 0, sizeof(TsfSharedConfig)));
            if (!m_pView) { CloseHandle(m_hMapping); m_hMapping = nullptr; }
        }
    }
    if (!m_pFocus) {
        if (!m_hFocus)
            m_hFocus = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, m_focusName);
        if (m_hFocus) {
            m_pFocus = static_cast<TsfFocusState*>(
                MapViewOfFile(m_hFocus, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(TsfFocusState)));
            if (!m_pFocus) { CloseHandle(m_hFocus); m_hFocus = nullptr; }
            if (m_pFocus && m_focusRequested) {
                InterlockedExchange(reinterpret_cast<volatile LONG*>(&m_pFocus->last_active_pid),
                                    static_cast<LONG>(GetCurrentProcessId()));
                InterlockedExchange64(reinterpret_cast<volatile LONG64*>(&m_pFocus->last_active_tick),
                                      static_cast<LONG64>(GetTickCount64()));
            }
        }
    }
}

SharedConfigReader::~SharedConfigReader() {
    if (m_pView) { UnmapViewOfFile(m_pView); m_pView = nullptr; }
    if (m_pFocus) { UnmapViewOfFile(m_pFocus); m_pFocus = nullptr; }
    if (m_hMapping) { CloseHandle(m_hMapping); m_hMapping = nullptr; }
    if (m_hFocus) { CloseHandle(m_hFocus); m_hFocus = nullptr; }
}

TsfSharedConfig SharedConfigReader::ReadStandaloneConfigFallback() {
    const ULONGLONG now = GetTickCount64();
    if (m_lastStandaloneReadTick != 0 && (now - m_lastStandaloneReadTick) < 1000) {
        return m_standaloneCached;
    }
    m_lastStandaloneReadTick = now;

    TsfSharedConfig cfg = EnabledStandaloneDefaults();
    wchar_t appData[MAX_PATH] = {};
    DWORD len = GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        std::wstring cfgPath = std::wstring(appData) + L"\\VietFlow\\vietflow_config.json";
        HANDLE hFile = CreateFileW(cfgPath.c_str(), GENERIC_READ,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                   nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hFile != INVALID_HANDLE_VALUE) {
            DWORD fileSize = GetFileSize(hFile, nullptr);
            if (fileSize > 0 && fileSize <= 256 * 1024) {
                std::string json(fileSize, '\0');
                DWORD bytesRead = 0;
                if (ReadFile(hFile, &json[0], fileSize, &bytesRead, nullptr) && bytesRead > 0) {
                    json.resize(bytesRead);
                    ParseJsonUintField(json, "method", 5, cfg.method);
                    ParseJsonUintField(json, "charset", 4, cfg.charset);
                    ParseJsonBoolField(json, "modern_style", cfg.modern_style);
                    ParseJsonBoolField(json, "spell_check", cfg.spell_check);
                    ParseJsonBoolField(json, "free_marking", cfg.free_marking);
                    ParseJsonBoolField(json, "auto_restore", cfg.auto_restore);
                    ParseJsonBoolField(json, "auto_switch_by_typing", cfg.auto_switch_by_typing);
                    ParseJsonBoolField(json, "enable_macro", cfg.enable_macro);
                }
            }
            CloseHandle(hFile);
        }
    }
    m_standaloneCached = cfg;
    return cfg;
}

TsfSharedConfig SharedConfigReader::Get() {
    if (!m_focusRequested) {
        return DisabledFallback();
    }
    EnsureMaps();
    if (!m_pView || !m_pFocus) {
        // When the VietFlow background daemon is not running, the in-process TSF TIP
        // still works standalone using user settings from %APPDATA%\VietFlow\vietflow_config.json.
        if (m_isDefaultMapping) {
            return ReadStandaloneConfigFallback();
        }
        return DisabledFallback();
    }

    const volatile LONG* seq =
        reinterpret_cast<const volatile LONG*>(&m_pView->sequence);
    for (int attempt = 0; attempt < 8; ++attempt) {
        LONG first = *seq;
        if (first & 1) continue;
        MemoryBarrier();
        TsfSharedConfig snapshot;
        std::memcpy(&snapshot, m_pView, sizeof(snapshot));
        MemoryBarrier();
        LONG last = *seq;
        if (first == last && !(last & 1) &&
            snapshot.sequence == static_cast<uint32_t>(first) &&
            IsValidTsfConfig(snapshot)) {
            m_cached = snapshot;
            return snapshot;
        }
    }
    return m_cached;
}

void SharedConfigReader::UpdateActiveFocus(bool focused) {
    m_focusRequested = focused;
    EnsureMaps();
    if (!m_pFocus) return;
    const LONG pid = static_cast<LONG>(GetCurrentProcessId());
    volatile LONG* active =
        reinterpret_cast<volatile LONG*>(&m_pFocus->last_active_pid);
    if (focused) {
        InterlockedExchange(active, pid);
        InterlockedExchange64(
            reinterpret_cast<volatile LONG64*>(&m_pFocus->last_active_tick),
            static_cast<LONG64>(GetTickCount64()));
    } else if (InterlockedCompareExchange(active, 0, pid) == pid) {
        InterlockedExchange(
            reinterpret_cast<volatile LONG*>(&m_pFocus->is_composing), 0);
    }
}

void SharedConfigReader::UpdateActiveKeystroke(bool isComposing) {
    EnsureMaps();
    if (!m_pFocus || !m_focusRequested) return;
    const LONG pid = static_cast<LONG>(GetCurrentProcessId());
    volatile LONG* active =
        reinterpret_cast<volatile LONG*>(&m_pFocus->last_active_pid);
    if (InterlockedCompareExchange(active, pid, pid) != pid) return;
    InterlockedExchange(
        reinterpret_cast<volatile LONG*>(&m_pFocus->is_composing),
        isComposing ? 1 : 0);
    InterlockedExchange64(
        reinterpret_cast<volatile LONG64*>(&m_pFocus->last_active_tick),
        static_cast<LONG64>(GetTickCount64()));
}
