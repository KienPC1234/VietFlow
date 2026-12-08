#include "config.h"
#include "engine.h"
#include "vietflow_core.h"

#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <fcitx-config/rawconfig.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <unistd.h>

#define REQUIRE(cond)                                                          \
    do {                                                                       \
        if (!(cond)) {                                                         \
            std::cerr << "Test assertion failed at " << __FILE__ << ":"        \
                      << __LINE__ << ": " #cond "\n";                          \
            std::abort();                                                      \
        }                                                                      \
    } while (0)

namespace {

std::string takeUtf8(VfOwnedUtf8 &owned) {
    std::string out;
    if (owned.data != nullptr && owned.len > 0) {
        out.assign(reinterpret_cast<const char *>(owned.data), owned.len);
    }
    vf_owned_utf8_free(owned);
    owned.data = nullptr;
    owned.len = 0;
    return out;
}

std::string typeWord(VfEngine *engine, const std::string &keys) {
    std::string preedit;
    for (char c : keys) {
        VfOwnedUtf8 out = {};
        const uint8_t action = vf_engine_process_ime_key_owned(
            engine, static_cast<uint32_t>(static_cast<unsigned char>(c)), 0,
            &out);
        preedit = takeUtf8(out);
        REQUIRE(action == VF_IME_UPDATE_PREEDIT);
    }
    return preedit;
}

void testConfigRoundtripAndSync() {
    vietflow::VietFlowConfig cfg;
    fcitx::RawConfig raw;
    raw.setValueByPath("InputMethod", "VNI");
    raw.setValueByPath("Charset", "Unicode (NFC)");
    raw.setValueByPath("SpellCheck", "True");
    raw.setValueByPath("ModernStyle", "True");
    raw.setValueByPath("AutoRestore", "True");
    raw.setValueByPath("EnableMacro", "True");
    raw.setValueByPath("ForeignInitials", "zw");
    raw.setValueByPath("CustomEnglishWords/0", "vietflow");
    raw.setValueByPath("RemovedEnglishWords/0", "test");
    raw.setValueByPath("Macros/0/Trigger", "vf");
    raw.setValueByPath("Macros/0/Replacement", "VietFlow");
    raw.setValueByPath("ExcludedApps/0", "code");

    cfg.load(raw, true);
    vietflow::RuntimeConfig rt;
    rt.loadFromFcitxConfig(cfg);
    REQUIRE(rt.excludedApps.size() == 1);
    REQUIRE(rt.excludedApps.at(0) == "code");
    REQUIRE(rt.inputMethod == VF_METHOD_VNI);
    REQUIRE(rt.foreignInitials == "zw");
    REQUIRE(rt.customEnglishWords.size() == 1);
    REQUIRE(rt.customEnglishWords.at(0) == "vietflow");
    REQUIRE(rt.macros.at("vf") == "VietFlow");

    vietflow::VietFlowState state;
    state.syncConfig(rt, 1, "firefox", true);

    // VNI: v-i-e-6-t-5 -> "việt"
    const std::string vniPreedit = typeWord(state.engine(), "vie6t5");
    REQUIRE(vniPreedit == "việt");

    VfOwnedUtf8 fin = {};
    REQUIRE(vf_engine_finish_on_break_owned(state.engine(), ' ', &fin));
    REQUIRE(takeUtf8(fin) == "việt");
    state.resetWord();

    // Macro: "vf" + break -> "VietFlow"
    REQUIRE(typeWord(state.engine(), "vf") == "vf");
    VfOwnedUtf8 macroOut = {};
    REQUIRE(vf_engine_finish_on_break_owned(state.engine(), ' ', &macroOut));
    REQUIRE(takeUtf8(macroOut) == "VietFlow");
    state.resetWord();

    // Custom English word "vietflow" should restore to "vietflow" on break
    typeWord(state.engine(), "vietflow");
    VfOwnedUtf8 kwOut = {};
    REQUIRE(vf_engine_finish_on_break_owned(state.engine(), ' ', &kwOut));
    REQUIRE(takeUtf8(kwOut) == "vietflow");
}

void testJsonConfigAndPerAppProfiles() {
    const std::filesystem::path tmpPath =
        std::filesystem::temp_directory_path() /
        ("vietflow_fcitx5_test_" + std::to_string(getpid()) + ".json");

    {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        out << R"({
            "enabled": true,
            "method": 0,
            "charset": 0,
            "spell_check": true,
            "modern_style": true,
            "auto_restore": true,
            "free_marking": true,
            "enable_macro": true,
            "allow_macro_when_disabled": true,
            "auto_switch_by_typing": true,
            "pause_auto_after_manual": true,
            "fix_shift_lag": true,
            "typing_timeout_ms": 1500,
            "ui_language": 1,
            "hotkey_mode": "AltZ",
            "smart_prefix_matching": false,
            "lock_hotkeys_in_excluded_apps": true,
            "remember_per_app_mode": true,
            "auto_exclude_apps": true,
            "excluded_apps": ["cs2"],
            "app_profiles": {
                "libreoffice": { "method": 1, "charset": 0, "allow_macro": false }
            },
            "macros": { "vn": "Việt Nam" }
        })";
    }

    vietflow::RuntimeConfig rt;
    REQUIRE(rt.loadFromJsonFile(tmpPath.string()));
    std::filesystem::remove(tmpPath);

    REQUIRE(rt.inputMethod == VF_METHOD_TELEX);
    REQUIRE(rt.typingTimeoutMs == 1500);
    REQUIRE(rt.uiLanguage == 1);
    REQUIRE(rt.allowMacroWhenDisabled == true);
    REQUIRE(rt.autoExcludeApps == true);
    REQUIRE(!rt.toggleModeKeys.empty());

    // Per-app profile override: libreoffice uses VNI (1) and macros disabled.
    vietflow::VietFlowState state;
    state.syncConfig(rt, 1, "libreoffice", true);
    REQUIRE(state.effectiveMethod() == VF_METHOD_VNI);
    REQUIRE(typeWord(state.engine(), "vie6t5") == "việt");

    // Hotkey parser checks
    REQUIRE(vietflow::VietFlowEngine::parseHotkeyMode("CtrlShift").size() == 4);
    REQUIRE(vietflow::VietFlowEngine::parseHotkeyMode("AltZ").size() == 2);
    REQUIRE(vietflow::VietFlowEngine::parseHotkeyMode("Ctrl + Alt + V").size() == 1);
}

void testTelexBackspaceAndAutoRestore() {
    vietflow::RuntimeConfig rt;
    vietflow::VietFlowState state;
    state.syncConfig(rt, 1, "gedit", true);

    REQUIRE(typeWord(state.engine(), "vieetj") == "việt");

    VfOwnedUtf8 bs = {};
    REQUIRE(vf_engine_process_backspace_owned(state.engine(), &bs));
    REQUIRE(takeUtf8(bs) == "việ");

    VfOwnedUtf8 fin = {};
    REQUIRE(vf_engine_finish_on_break_owned(state.engine(), ' ', &fin));
    REQUIRE(takeUtf8(fin) == "việ");
    state.resetWord();

    // English word auto-restore
    typeWord(state.engine(), "text");
    VfOwnedUtf8 enOut = {};
    REQUIRE(vf_engine_finish_on_break_owned(state.engine(), ' ', &enOut));
    REQUIRE(takeUtf8(enOut) == "text");
}

void testBidirectionalAutoSwitchAndWordReopen() {
    vietflow::RuntimeConfig rt;
    vietflow::VietFlowState state;
    state.syncConfig(rt, 1, "firefox", true);

    // 1. AutoSwitch [V] -> [E] must NOT be wiped by resetWord()
    typeWord(state.engine(), "world");
    VfOwnedUtf8 enFin = {};
    REQUIRE(vf_engine_finish_on_break_owned(state.engine(), ' ', &enFin));
    REQUIRE(takeUtf8(enFin) == "world");
    // Taking request before resetWord succeeds, and resetWord preserves lookback.
    REQUIRE(vf_engine_take_auto_switch_request(state.engine()) == 0);
    state.resetWord();

    const std::string enWord = "hello";
    vf_engine_push_english_word_lookback(
        state.engine(), reinterpret_cast<const uint8_t *>(enWord.data()),
        enWord.size());

    const std::string vnRaw = "vieetj";
    VfOwnedUtf8 vnOut = {};
    size_t backspaces = 0;
    REQUIRE(vf_engine_check_english_word_at_break_owned(
        state.engine(), reinterpret_cast<const uint8_t *>(vnRaw.data()),
        vnRaw.size(), ' ', &vnOut, &backspaces));
    REQUIRE(backspaces == 6);
    REQUIRE(takeUtf8(vnOut) == "việt ");
    REQUIRE(vf_engine_take_auto_switch_request(state.engine()) == 1);

    // 2. VNI Space + Backspace reopen ("Màu " -> Backspace -> '1' -> "Máu")
    rt.inputMethod = VF_METHOD_VNI;
    state.resetEngine();
    state.syncConfig(rt, 2, "firefox", true);

    REQUIRE(typeWord(state.engine(), "Mau2") == "Màu");
    VfOwnedUtf8 mauFin = {};
    REQUIRE(vf_engine_finish_on_break_owned(state.engine(), ' ', &mauFin));
    REQUIRE(takeUtf8(mauFin) == "Màu");
    state.resetWord();
    REQUIRE(vf_engine_has_word_history(state.engine()));

    VfOwnedUtf8 expBefore = {};
    VfOwnedUtf8 updAfter = {};
    REQUIRE(vf_engine_notify_external_backspace_owned(state.engine(), &expBefore,
                                                     &updAfter) == 0);
    takeUtf8(expBefore);
    takeUtf8(updAfter);

    VfOwnedUtf8 reopened = {};
    REQUIRE(vf_engine_take_reopened_preedit_owned(state.engine(), &reopened));
    REQUIRE(takeUtf8(reopened) == "Màu");

    VfOwnedUtf8 fixed = {};
    REQUIRE(vf_engine_process_ime_key_owned(state.engine(), '1', 0, &fixed) ==
           VF_IME_UPDATE_PREEDIT);
    REQUIRE(takeUtf8(fixed) == "Máu");
}

void testSharedModuleDlopen() {
    const std::string soPath = VIETFLOW_ADDON_SO_PATH;
    void *handle = dlopen(soPath.c_str(), RTLD_NOW);
    if (handle == nullptr) {
        std::cerr << "dlopen failed: " << dlerror() << "\n";
        REQUIRE(false);
    }
    void *sym = dlsym(handle, "fcitx_addon_factory_instance_vietflow");
    if (sym == nullptr) {
        sym = dlsym(handle, "fcitx_addon_factory_instance");
    }
    REQUIRE(sym != nullptr);
    dlclose(handle);
}

} // namespace

int main() {
    testConfigRoundtripAndSync();
    testJsonConfigAndPerAppProfiles();
    testTelexBackspaceAndAutoRestore();
    testBidirectionalAutoSwitchAndWordReopen();
    testSharedModuleDlopen();
    std::cout << "All Fcitx5 addon tests passed.\n";
    return 0;
}
