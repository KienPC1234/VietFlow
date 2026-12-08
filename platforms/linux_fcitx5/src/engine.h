#ifndef VIETFLOW_FCITX5_ENGINE_H
#define VIETFLOW_FCITX5_ENGINE_H

#include "config.h"
#include "vietflow_core.h"

#include <cstdint>
#include <fcitx-config/iniparser.h>
#include <fcitx/action.h>
#include <fcitx/addonfactory.h>
#include <fcitx/addonmanager.h>
#include <fcitx/inputcontextproperty.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx/instance.h>
#include <map>
#include <memory>
#include <string>

namespace vietflow {

class VietFlowState final : public fcitx::InputContextProperty {
public:
    VietFlowState();
    ~VietFlowState() override;

    VietFlowState(const VietFlowState &) = delete;
    VietFlowState &operator=(const VietFlowState &) = delete;

    VfEngine *engine() const { return engine_; }
    void syncConfig(const RuntimeConfig &config, uint64_t version,
                    const std::string &programBase, bool canSurrounding);
    void resetEngine();
    void resetWord();

    uint64_t syncedVersion() const { return syncedVersion_; }
    const std::string &syncedProgram() const { return syncedProgram_; }
    bool syncedSurrounding() const { return syncedSurrounding_; }
    int effectiveMethod() const { return effectiveMethod_; }

    bool vietnameseMode() const { return vietnameseMode_; }
    void setVietnameseMode(bool enabled) { vietnameseMode_ = enabled; }
    bool hasPreedit() const { return hasPreedit_; }
    void setHasPreedit(bool active) { hasPreedit_ = active; }
    uint64_t manualTogglePauseUntilMs() const { return manualTogglePauseUntilMs_; }
    void setManualTogglePauseUntilMs(uint64_t ts) {
        manualTogglePauseUntilMs_ = ts;
    }

    std::string &enBuffer() { return enBuffer_; }
    const std::string &enBuffer() const { return enBuffer_; }
    void clearEnBuffer() { enBuffer_.clear(); }

private:
    VfEngine *engine_ = nullptr;
    uint64_t syncedVersion_ = 0;
    std::string syncedProgram_;
    bool syncedSurrounding_ = false;
    int effectiveMethod_ = 0;
    bool vietnameseMode_ = true;
    bool hasPreedit_ = false;
    uint64_t manualTogglePauseUntilMs_ = 0;
    std::string enBuffer_;
};

class VietFlowEngine final : public fcitx::InputMethodEngineV2 {
public:
    explicit VietFlowEngine(fcitx::Instance *instance);
    ~VietFlowEngine() override = default;

    void keyEvent(const fcitx::InputMethodEntry &entry,
                  fcitx::KeyEvent &event) override;
    void activate(const fcitx::InputMethodEntry &entry,
                  fcitx::InputContextEvent &event) override;
    void deactivate(const fcitx::InputMethodEntry &entry,
                    fcitx::InputContextEvent &event) override;
    void reset(const fcitx::InputMethodEntry &entry,
               fcitx::InputContextEvent &event) override;

    const fcitx::Configuration *getConfig() const override { return &config_; }
    void setConfig(const fcitx::RawConfig &rawConfig) override;
    void reloadConfig() override;

    std::string subModeLabelImpl(const fcitx::InputMethodEntry &entry,
                                 fcitx::InputContext &ic) override;

    const RuntimeConfig &runtimeConfig() const { return runtimeConfig_; }
    bool isProgramExcluded(const std::string &program) const;
    static fcitx::KeyList parseHotkeyMode(const std::string &hotkeyMode);

private:
    void clearPreeditVisual(fcitx::InputContext *ic, VietFlowState *state);
    void clearPreeditAndResetWord(fcitx::InputContext *ic,
                                  VietFlowState *state);
    void clearPreeditAndResetFull(fcitx::InputContext *ic,
                                  VietFlowState *state);
    void updatePreeditText(fcitx::InputContext *ic, VietFlowState *state,
                           const std::string &utf8);
    bool tryConsumeReopenedPreedit(fcitx::InputContext *ic,
                                   VietFlowState *state);
    void commitCurrentPreedit(fcitx::InputContext *ic, VietFlowState *state,
                              bool resetFull);
    void commitWithBreak(fcitx::InputContext *ic, VietFlowState *state,
                         uint32_t breakChar, bool resetFull);
    void handleBackspace(fcitx::InputContext *ic, VietFlowState *state,
                         fcitx::KeyEvent &event);
    void applyAutoSwitchRequest(fcitx::InputContext *ic, VietFlowState *state);
    bool isAppExcluded(const fcitx::InputContext *ic) const;
    bool matchesToggleHotkey(const fcitx::Key &key) const;
    void ensureStateSynced(fcitx::InputContext *ic, VietFlowState *state);
    void handleEnglishModeKey(fcitx::InputContext *ic, VietFlowState *state,
                              fcitx::KeyEvent &event);
    void handleEnglishModeBreak(fcitx::InputContext *ic, VietFlowState *state,
                                uint32_t breakChar, fcitx::KeyEvent &event,
                                bool consumeOnCommit);
    void updateTrayActionLabels();

    fcitx::Instance *instance_;
    VietFlowConfig config_;
    RuntimeConfig runtimeConfig_;
    uint64_t configVersion_ = 1;
    std::map<std::string, bool> perAppModes_;
    fcitx::SimpleAction settingsAction_;
    fcitx::ScopedConnection settingsActionConn_;
    fcitx::FactoryFor<VietFlowState> factory_;
};

class VietFlowFactory final : public fcitx::AddonFactory {
public:
    fcitx::AddonInstance *create(fcitx::AddonManager *manager) override {
        return new VietFlowEngine(manager->instance());
    }
};

} // namespace vietflow

#endif // VIETFLOW_FCITX5_ENGINE_H
