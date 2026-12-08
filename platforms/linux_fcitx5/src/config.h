#ifndef VIETFLOW_FCITX5_CONFIG_H
#define VIETFLOW_FCITX5_CONFIG_H

#include <cstdint>
#include <fcitx-config/configuration.h>
#include <fcitx-config/enum.h>
#include <fcitx-utils/i18n.h>
#include <fcitx-utils/key.h>
#include <map>
#include <string>
#include <vector>

namespace vietflow {

enum class VfMethodOption {
    Telex = 0,
    Vni = 1,
    Viqr = 2,
    SimpleTelex = 3,
    SimpleTelex2 = 4,
    TelexVni = 5,
};

FCITX_CONFIG_ENUM_NAME_WITH_I18N(VfMethodOption,
                                N_("Telex"),
                                N_("VNI"),
                                N_("VIQR"),
                                N_("Simple Telex"),
                                N_("Simple Telex 2"),
                                N_("Telex + VNI"));

enum class VfCharsetOption {
    Unicode = 0,
    UnicodeComposite = 1,
    Tcvn3 = 2,
    VniWindows = 3,
    Viqr = 4,
};

FCITX_CONFIG_ENUM_NAME_WITH_I18N(VfCharsetOption,
                                N_("Unicode (NFC)"),
                                N_("Unicode Composite (NFD)"),
                                N_("TCVN3 (ABC)"),
                                N_("VNI Windows"),
                                N_("VIQR"));

FCITX_CONFIGURATION(
    MacroEntryConfig,
    fcitx::Option<std::string> trigger{this, "Trigger", _("Trigger"), ""};
    fcitx::Option<std::string> replacement{this, "Replacement",
                                           _("Replacement"), ""};
);

FCITX_CONFIGURATION(
    VietFlowConfig,
    fcitx::ExternalOption openSettingsUi{
        this, "OpenSettingsUI", _("Open VietFlow Settings (ImGui)"),
        "vietflow-settings"};
    fcitx::OptionWithAnnotation<VfMethodOption, VfMethodOptionI18NAnnotation>
        inputMethod{this, "InputMethod", _("Input Method"),
                    VfMethodOption::Telex};
    fcitx::OptionWithAnnotation<VfCharsetOption, VfCharsetOptionI18NAnnotation>
        charset{this, "Charset", _("Output Charset"),
                VfCharsetOption::Unicode};
    fcitx::Option<bool> spellCheck{this, "SpellCheck", _("Spell Check"), true};
    fcitx::Option<bool> modernStyle{this, "ModernStyle",
                                    _("Modern Tone Placement (oà, uý)"), true};
    fcitx::Option<bool> autoRestore{
        this, "AutoRestore", _("Auto-Restore English Words"), true};
    fcitx::Option<bool> freeMarking{
        this, "FreeMarking", _("Free Tone Marking"), true};
    fcitx::Option<bool> enableMacro{this, "EnableMacro", _("Enable Macros"),
                                    true};
    fcitx::Option<bool> autoSwitchByTyping{
        this, "AutoSwitchByTyping", _("Auto-Switch by Typing"), true};
    fcitx::Option<bool> fixShiftLag{this, "FixShiftLag", _("Fix Shift Lag"),
                                    true};
    fcitx::Option<fcitx::KeyList> toggleModeKey{
        this, "ToggleModeKey", _("Toggle Vietnamese / English"), {}};
    fcitx::Option<std::vector<std::string>> excludedApps{
        this,
        "ExcludedApps",
        _("Disabled Apps (e.g. code, kitty, alacritty)"),
        {}};
    fcitx::Option<std::string> foreignInitials{
        this, "ForeignInitials", _("Foreign Initials (e.g. zwjf)"), "fjwz"};
    fcitx::Option<std::vector<std::string>> customEnglishWords{
        this, "CustomEnglishWords", _("Custom English Words"), {}};
    fcitx::Option<std::vector<std::string>> removedEnglishWords{
        this, "RemovedEnglishWords", _("Removed English Words"), {}};
    fcitx::Option<std::vector<MacroEntryConfig>> macros{
        this, "Macros", _("Macros"), {}};
);

struct AppProfileOverride {
    int method = -1;      // -1 = inherit, 0..5
    int charset = -1;     // -1 = inherit, 0..4
    int allowMacro = -1;  // -1 = inherit, 0 = off, 1 = on
};

// Unified runtime configuration loaded from ~/.config/vietflow/vietflow_config.json
// (shared with the Dear ImGui vietflow-settings app) with automatic fallback to
// Fcitx5's INI config when the JSON file does not yet exist.
struct RuntimeConfig {
    bool enabled = true;
    int inputMethod = 0;
    int charset = 0;
    bool spellCheck = true;
    bool modernStyle = true;
    bool autoRestore = true;
    bool freeMarking = true;
    bool enableMacro = false;
    bool allowMacroWhenDisabled = false;
    bool autoSwitchByTyping = true;
    bool pauseAutoAfterManual = true;
    bool fixShiftLag = true;
    uint64_t typingTimeoutMs = 0;
    int uiLanguage = 0; // 0: Vietnamese, 1: English
    std::string hotkeyMode = "CtrlShift";
    fcitx::KeyList toggleModeKeys;

    bool smartPrefixMatching = false;
    bool lockHotkeysInExcludedApps = true;
    bool rememberPerAppMode = false;
    bool autoExcludeApps = false;
    std::vector<std::string> excludedApps;
    std::map<std::string, AppProfileOverride> appProfiles;

    std::string foreignInitials = "fjwz";
    std::vector<std::string> customEnglishWords;
    std::vector<std::string> removedEnglishWords;
    std::map<std::string, std::string> macros;

    static std::string defaultJsonPath();
    bool loadFromJsonFile(const std::string &path);
    void loadFromFcitxConfig(const VietFlowConfig &cfg);
};

} // namespace vietflow

#endif // VIETFLOW_FCITX5_CONFIG_H
