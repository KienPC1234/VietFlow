// VietFlow Windows TSF - Main Text Input Processor (TIP)
// Licensed under GNU General Public License v3.0 (GPLv3)

#include "tip.h"
#include "edit_session.h"
#include "debug_log.h"
#include "keyboard_layout.h"

extern "C" const GUID CLSID_VietFlowTip;
extern "C" const GUID GUID_VietFlowProfile;
extern "C" const GUID GUID_VietFlowDisplayAttr;

// Convert an owned Rust allocation exactly once, including macro expansions
// that exceed the old 256/512-byte fixed buffers.
static std::string TakeOwnedUtf8(VfOwnedUtf8& result) {
    std::string text;
    if (result.data && result.len) {
        text.assign(reinterpret_cast<const char*>(result.data), result.len);
    }
    vf_owned_utf8_free(result);
    result = {};
    return text;
}

static void ExpandClipboardPlaceholder(std::wstring& text) {
    constexpr wchar_t kPlaceholder = 0xE000;
    if (text.find(kPlaceholder) == std::wstring::npos) {
        return;
    }

    std::wstring clipText;
    bool ok = false;
    if (OpenClipboard(nullptr)) {
        HANDLE hData = GetClipboardData(CF_UNICODETEXT);
        if (hData) {
            const SIZE_T bytes = GlobalSize(hData);
            constexpr SIZE_T kMaxUnits = 65536;
            if (bytes >= sizeof(wchar_t) && (bytes % sizeof(wchar_t)) == 0) {
                const SIZE_T scanLimit =
                    (bytes / sizeof(wchar_t)) < (kMaxUnits + 1) ? (bytes / sizeof(wchar_t)) : (kMaxUnits + 1);
                const wchar_t* ptr = static_cast<const wchar_t*>(GlobalLock(hData));
                if (ptr) {
                    SIZE_T len = 0;
                    while (len < scanLimit && ptr[len] != L'\0') {
                        ++len;
                    }
                    if (len < scanLimit && len <= kMaxUnits) {
                        clipText.assign(ptr, len);
                        ok = true;
                    }
                    GlobalUnlock(hData);
                }
            }
        }
        CloseClipboard();
    }

    if (!ok) {
        size_t pos = 0;
        while ((pos = text.find(kPlaceholder, pos)) != std::wstring::npos) {
            text.erase(pos, 1);
        }
        return;
    }

    std::wstring expanded;
    expanded.reserve(text.size() + clipText.size());
    for (wchar_t wc : text) {
        if (wc == kPlaceholder) {
            expanded.append(clipText);
        } else {
            expanded.push_back(wc);
        }
    }
    text.swap(expanded);
}

static bool IsSelectionInsideRange(TfEditCookie ecReadOnly, ITfRange* pSel, ITfRange* pCompRange) {
    if (!pSel || !pCompRange) return false;
    LONG cmpStart = 0;
    LONG cmpEnd = 0;
    if (FAILED(pSel->CompareStart(ecReadOnly, pCompRange, TF_ANCHOR_START, &cmpStart))) {
        return true; // Fail open so transient lock constraints never kill live preedit
    }
    if (FAILED(pSel->CompareEnd(ecReadOnly, pCompRange, TF_ANCHOR_END, &cmpEnd))) {
        return true;
    }
    return cmpStart >= 0 && cmpEnd <= 0;
}

CVietFlowTip::CVietFlowTip()
    : m_cRef(1)
    , m_clientId(TF_CLIENTID_NULL)
    , m_gaDisplayAttribute(TF_INVALID_GUIDATOM)
    , m_pThreadMgr(nullptr)
    , m_pComposition(nullptr)
    , m_pTextEditContext(nullptr)
    , m_pLangBarButton(nullptr)
    , m_pEngine(vf_engine_create())
    , m_currentConfig({})
    , m_configInitialized(false)
    , m_isProfileActive(false)
    , m_inEditSession(false)
    , m_lastKeyDownTick(0)
    , m_dwThreadMgrEventSinkCookie(TF_INVALID_COOKIE)
    , m_dwThreadFocusSinkCookie(TF_INVALID_COOKIE)
    , m_dwActiveLanguageProfileNotifySinkCookie(TF_INVALID_COOKIE)
    , m_dwTextEditSinkCookie(TF_INVALID_COOKIE)
{
    if (m_pEngine) {
        vf_engine_set_can_rewrite_previous_word(m_pEngine, false);
    }
    InterlockedIncrement(&g_cDllRef);
    VF_LOG(L"CVietFlowTip::CVietFlowTip created (engine=%p)", m_pEngine);
}

CVietFlowTip::~CVietFlowTip() {
    VF_LOG(L"CVietFlowTip::~CVietFlowTip destroyed");
    DetachTextEditSink();
    if (m_pLangBarButton) {
        m_pLangBarButton->Release();
        m_pLangBarButton = nullptr;
    }
    if (m_pEngine) {
        vf_engine_destroy(m_pEngine);
        m_pEngine = nullptr;
    }
    if (m_pComposition) {
        m_pComposition->Release();
        m_pComposition = nullptr;
    }
    if (m_pThreadMgr) {
        m_pThreadMgr->Release();
        m_pThreadMgr = nullptr;
    }
    InterlockedDecrement(&g_cDllRef);
}

STDMETHODIMP CVietFlowTip::QueryInterface(REFIID riid, void** ppvObj) {
    if (!ppvObj) return E_POINTER;
    if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfTextInputProcessor)) {
        *ppvObj = static_cast<ITfTextInputProcessor*>(this);
    } else if (IsEqualIID(riid, IID_ITfTextInputProcessorEx)) {
        *ppvObj = static_cast<ITfTextInputProcessorEx*>(this);
    } else if (IsEqualIID(riid, IID_ITfThreadMgrEventSink)) {
        *ppvObj = static_cast<ITfThreadMgrEventSink*>(this);
    } else if (IsEqualIID(riid, IID_ITfThreadFocusSink)) {
        *ppvObj = static_cast<ITfThreadFocusSink*>(this);
    } else if (IsEqualIID(riid, IID_ITfActiveLanguageProfileNotifySink)) {
        *ppvObj = static_cast<ITfActiveLanguageProfileNotifySink*>(this);
    } else if (IsEqualIID(riid, IID_ITfKeyEventSink)) {
        *ppvObj = static_cast<ITfKeyEventSink*>(this);
    } else if (IsEqualIID(riid, IID_ITfCompositionSink)) {
        *ppvObj = static_cast<ITfCompositionSink*>(this);
    } else if (IsEqualIID(riid, IID_ITfTextEditSink)) {
        *ppvObj = static_cast<ITfTextEditSink*>(this);
    } else if (IsEqualIID(riid, IID_ITfDisplayAttributeProvider)) {
        *ppvObj = static_cast<ITfDisplayAttributeProvider*>(this);
    } else {
        *ppvObj = nullptr;
        return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
}

STDMETHODIMP CVietFlowTip::EnumDisplayAttributeInfo(IEnumTfDisplayAttributeInfo** ppEnum) {
    if (!ppEnum) return E_INVALIDARG;
    *ppEnum = new CEnumDisplayAttributeInfo();
    return (*ppEnum) ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP CVietFlowTip::GetDisplayAttributeInfo(REFGUID guid, ITfDisplayAttributeInfo** ppInfo) {
    if (!ppInfo) return E_INVALIDARG;
    if (IsEqualGUID(guid, GUID_VietFlowDisplayAttr)) {
        *ppInfo = new CDisplayAttributeInfo();
        return (*ppInfo) ? S_OK : E_OUTOFMEMORY;
    }
    *ppInfo = nullptr;
    return E_INVALIDARG;
}

bool CVietFlowTip::QueryIsOurProfileActive() const {
    ITfInputProcessorProfileMgr* pProfMgr = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_ITfInputProcessorProfileMgr, reinterpret_cast<void**>(&pProfMgr))) &&
        pProfMgr) {
        TF_INPUTPROCESSORPROFILE prof = {};
        HRESULT hr = pProfMgr->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD, &prof);
        pProfMgr->Release();
        if (SUCCEEDED(hr)) {
            return prof.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR &&
                   IsEqualCLSID(prof.clsid, CLSID_VietFlowTip) &&
                   IsEqualGUID(prof.guidProfile, GUID_VietFlowProfile);
        }
    }
    return true;
}

void CVietFlowTip::AttachTextEditSink(ITfContext* pic) {
    if (pic == m_pTextEditContext) return;
    DetachTextEditSink();
    if (!pic) return;

    ITfSource* pSource = nullptr;
    if (SUCCEEDED(pic->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&pSource))) && pSource) {
        if (SUCCEEDED(pSource->AdviseSink(IID_ITfTextEditSink, static_cast<ITfTextEditSink*>(this), &m_dwTextEditSinkCookie))) {
            m_pTextEditContext = pic;
            m_pTextEditContext->AddRef();
        } else {
            m_dwTextEditSinkCookie = TF_INVALID_COOKIE;
        }
        pSource->Release();
    }
}

void CVietFlowTip::DetachTextEditSink() {
    if (m_pTextEditContext) {
        if (m_dwTextEditSinkCookie != TF_INVALID_COOKIE) {
            ITfSource* pSource = nullptr;
            if (SUCCEEDED(m_pTextEditContext->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&pSource))) && pSource) {
                pSource->UnadviseSink(m_dwTextEditSinkCookie);
                pSource->Release();
            }
            m_dwTextEditSinkCookie = TF_INVALID_COOKIE;
        }
        m_pTextEditContext->Release();
        m_pTextEditContext = nullptr;
    }
}

STDMETHODIMP_(ULONG) CVietFlowTip::AddRef() {
    return InterlockedIncrement(&m_cRef);
}

STDMETHODIMP_(ULONG) CVietFlowTip::Release() {
    ULONG c = InterlockedDecrement(&m_cRef);
    if (c == 0) {
        delete this;
    }
    return c;
}

STDMETHODIMP CVietFlowTip::Activate(ITfThreadMgr* ptim, TfClientId tid) {
    VF_LOG(L"CVietFlowTip::Activate: ptim=%p, tid=%u", ptim, tid);
    m_clientId = tid;
    m_isProfileActive = QueryIsOurProfileActive();
    m_configReader.UpdateActiveFocus(m_isProfileActive);

    ITfCategoryMgr* pCatMgr = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_ITfCategoryMgr, reinterpret_cast<void**>(&pCatMgr))) &&
        pCatMgr) {
        pCatMgr->RegisterGUID(GUID_VietFlowDisplayAttr, &m_gaDisplayAttribute);
        pCatMgr->Release();
    }

    if (ptim) {
        m_pThreadMgr = ptim;
        m_pThreadMgr->AddRef();

        ITfSource* pSource = nullptr;
        if (SUCCEEDED(ptim->QueryInterface(IID_ITfSource, (void**)&pSource)) && pSource) {
            pSource->AdviseSink(IID_ITfThreadMgrEventSink, static_cast<ITfThreadMgrEventSink*>(this), &m_dwThreadMgrEventSinkCookie);
            pSource->AdviseSink(IID_ITfThreadFocusSink, static_cast<ITfThreadFocusSink*>(this), &m_dwThreadFocusSinkCookie);
            pSource->AdviseSink(IID_ITfActiveLanguageProfileNotifySink, static_cast<ITfActiveLanguageProfileNotifySink*>(this), &m_dwActiveLanguageProfileNotifySinkCookie);
            pSource->Release();
        }

        ITfKeystrokeMgr* pKeystrokeMgr = nullptr;
        if (SUCCEEDED(ptim->QueryInterface(IID_ITfKeystrokeMgr, (void**)&pKeystrokeMgr)) && pKeystrokeMgr) {
            pKeystrokeMgr->AdviseKeyEventSink(tid, static_cast<ITfKeyEventSink*>(this), TRUE);
            pKeystrokeMgr->Release();
        }

        ITfDocumentMgr* pDocMgrFocus = nullptr;
        if (SUCCEEDED(ptim->GetFocus(&pDocMgrFocus)) && pDocMgrFocus) {
            ITfContext* pTopCtx = nullptr;
            if (SUCCEEDED(pDocMgrFocus->GetTop(&pTopCtx)) && pTopCtx) {
                AttachTextEditSink(pTopCtx);
                pTopCtx->Release();
            }
            pDocMgrFocus->Release();
        }

        ITfLangBarItemMgr* pLangBarMgr = nullptr;
        if (SUCCEEDED(ptim->QueryInterface(IID_ITfLangBarItemMgr, reinterpret_cast<void**>(&pLangBarMgr))) && pLangBarMgr) {
            if (!m_pLangBarButton) {
                m_pLangBarButton = new CLangBarItemButton();
            }
            if (m_pLangBarButton) {
                pLangBarMgr->AddItem(m_pLangBarButton);
            }
            pLangBarMgr->Release();
        }
    }
    SyncConfig();
    return S_OK;
}

STDMETHODIMP CVietFlowTip::Deactivate() {
    VF_LOG(L"CVietFlowTip::Deactivate: tid=%u", m_clientId);
    m_isProfileActive = false;
    m_configReader.UpdateActiveFocus(false);
    DetachTextEditSink();

    if (m_pThreadMgr) {
        if (m_pLangBarButton) {
            ITfLangBarItemMgr* pLangBarMgr = nullptr;
            if (SUCCEEDED(m_pThreadMgr->QueryInterface(IID_ITfLangBarItemMgr, reinterpret_cast<void**>(&pLangBarMgr))) && pLangBarMgr) {
                pLangBarMgr->RemoveItem(m_pLangBarButton);
                pLangBarMgr->Release();
            }
            m_pLangBarButton->Release();
            m_pLangBarButton = nullptr;
        }

        ITfKeystrokeMgr* pKeystrokeMgr = nullptr;
        if (SUCCEEDED(m_pThreadMgr->QueryInterface(IID_ITfKeystrokeMgr, (void**)&pKeystrokeMgr)) && pKeystrokeMgr) {
            pKeystrokeMgr->UnadviseKeyEventSink(m_clientId);
            pKeystrokeMgr->Release();
        }

        ITfSource* pSource = nullptr;
        if (SUCCEEDED(m_pThreadMgr->QueryInterface(IID_ITfSource, (void**)&pSource)) && pSource) {
            if (m_dwThreadMgrEventSinkCookie != TF_INVALID_COOKIE) {
                pSource->UnadviseSink(m_dwThreadMgrEventSinkCookie);
                m_dwThreadMgrEventSinkCookie = TF_INVALID_COOKIE;
            }
            if (m_dwThreadFocusSinkCookie != TF_INVALID_COOKIE) {
                pSource->UnadviseSink(m_dwThreadFocusSinkCookie);
                m_dwThreadFocusSinkCookie = TF_INVALID_COOKIE;
            }
            if (m_dwActiveLanguageProfileNotifySinkCookie != TF_INVALID_COOKIE) {
                pSource->UnadviseSink(m_dwActiveLanguageProfileNotifySinkCookie);
                m_dwActiveLanguageProfileNotifySinkCookie = TF_INVALID_COOKIE;
            }
            pSource->Release();
        }

        m_pThreadMgr->Release();
        m_pThreadMgr = nullptr;
    }

    if (m_pComposition) {
        m_pComposition->Release();
        m_pComposition = nullptr;
    }

    if (m_pEngine) {
        vf_engine_reset(m_pEngine);
    }

    m_clientId = TF_CLIENTID_NULL;
    return S_OK;
}

STDMETHODIMP CVietFlowTip::ActivateEx(ITfThreadMgr* ptim, TfClientId tid, DWORD dwFlags) {
    (void)dwFlags;
    VF_LOG(L"CVietFlowTip::ActivateEx: dwFlags=0x%08X", dwFlags);
    return Activate(ptim, tid);
}

STDMETHODIMP CVietFlowTip::OnInitDocumentMgr(ITfDocumentMgr* pdim) {
    if (pdim) {
        ITfContext* pTopCtx = nullptr;
        if (SUCCEEDED(pdim->GetTop(&pTopCtx)) && pTopCtx) {
            AttachTextEditSink(pTopCtx);
            pTopCtx->Release();
        }
    }
    return S_OK;
}

STDMETHODIMP CVietFlowTip::OnUninitDocumentMgr(ITfDocumentMgr* pdim) {
    (void)pdim;
    return S_OK;
}

STDMETHODIMP CVietFlowTip::OnSetFocus(ITfDocumentMgr* pdimFocus, ITfDocumentMgr* pdimPrevFocus) {
    (void)pdimPrevFocus;
    if (pdimFocus) {
        ITfContext* pTopCtx = nullptr;
        if (SUCCEEDED(pdimFocus->GetTop(&pTopCtx)) && pTopCtx) {
            AttachTextEditSink(pTopCtx);
            pTopCtx->Release();
        }
    } else {
        DetachTextEditSink();
    }
    if (m_pEngine) {
        vf_engine_reset(m_pEngine);
    }
    if (m_pComposition) {
        m_pComposition->Release();
        m_pComposition = nullptr;
    }
    return S_OK;
}

STDMETHODIMP CVietFlowTip::OnPushContext(ITfContext* pic) {
    if (pic) {
        AttachTextEditSink(pic);
    }
    return S_OK;
}

STDMETHODIMP CVietFlowTip::OnPopContext(ITfContext* pic) {
    if (pic && pic == m_pTextEditContext) {
        DetachTextEditSink();
    }
    return S_OK;
}

STDMETHODIMP CVietFlowTip::OnSetThreadFocus() {
    m_isProfileActive = QueryIsOurProfileActive();
    m_configReader.UpdateActiveFocus(m_isProfileActive);
    return S_OK;
}

STDMETHODIMP CVietFlowTip::OnKillThreadFocus() {
    if (m_pEngine) {
        vf_engine_reset(m_pEngine);
    }
    if (m_pComposition) {
        m_pComposition->Release();
        m_pComposition = nullptr;
    }
    m_configReader.UpdateActiveFocus(false);
    return S_OK;
}

STDMETHODIMP CVietFlowTip::OnActivated(REFCLSID clsid, REFGUID guidProfile, BOOL fActivated) {
    VF_LOG(L"CVietFlowTip::OnActivated: fActivated=%d", fActivated);
    if (IsEqualCLSID(clsid, CLSID_VietFlowTip) && IsEqualGUID(guidProfile, GUID_VietFlowProfile)) {
        m_isProfileActive = (fActivated != FALSE);
    } else if (fActivated != FALSE) {
        // Another keyboard layout (e.g. ENG US Keyboard) or TIP became active
        m_isProfileActive = false;
    }

    if (!m_isProfileActive) {
        if (m_pComposition && m_pTextEditContext) {
            EndComposition(m_pTextEditContext);
        } else if (m_pComposition) {
            m_pComposition->Release();
            m_pComposition = nullptr;
        }
        if (m_pEngine) {
            vf_engine_reset(m_pEngine);
        }
        m_configReader.UpdateActiveFocus(false);
    } else {
        m_configReader.UpdateActiveFocus(true);
        SyncConfig();
    }
    return S_OK;
}

STDMETHODIMP CVietFlowTip::OnSetFocus(BOOL fForeground) {
    if (m_pEngine) {
        vf_engine_reset(m_pEngine);
    }
    if (m_pComposition) {
        m_pComposition->Release();
        m_pComposition = nullptr;
    }
    if (fForeground) {
        m_isProfileActive = QueryIsOurProfileActive();
    }
    m_configReader.UpdateActiveFocus(fForeground != FALSE && m_isProfileActive);
    return S_OK;
}

STDMETHODIMP CVietFlowTip::OnCompositionTerminated(TfEditCookie ecWrite, ITfComposition* pComposition) {
    VF_LOG(L"CVietFlowTip::OnCompositionTerminated");
    ITfComposition* target = pComposition ? pComposition : m_pComposition;
    if (target && m_pTextEditContext) {
        ITfRange* pRange = nullptr;
        if (SUCCEEDED(target->GetRange(&pRange)) && pRange) {
            ITfProperty* pProp = nullptr;
            if (SUCCEEDED(m_pTextEditContext->GetProperty(GUID_PROP_ATTRIBUTE, &pProp)) && pProp) {
                pProp->Clear(ecWrite, pRange);
                pProp->Release();
            }
            pRange->Release();
        }
    }
    if (m_pComposition) {
        m_pComposition->Release();
        m_pComposition = nullptr;
    }
    if (m_pEngine) {
        vf_engine_reset(m_pEngine);
    }
    m_configReader.UpdateActiveKeystroke(false);
    return S_OK;
}

STDMETHODIMP CVietFlowTip::OnEndEdit(ITfContext* pic, TfEditCookie ecReadOnly, ITfEditRecord* pEditRecord) {
    if (m_inEditSession || !m_isProfileActive || !pic || !pEditRecord) {
        return S_OK;
    }

    BOOL fSelChanged = FALSE;
    if (FAILED(pEditRecord->GetSelectionStatus(&fSelChanged)) || !fSelChanged) {
        return S_OK;
    }

    if (m_pComposition) {
        // Verify whether the caret actually left our composition range.
        // Async TSF hosts (Chromium/Edge/WinUI) echo a selection update right after
        // StartComposition/SetText; as long as selection stays within pCompRange, keep composing.
        TF_SELECTION sel = {};
        ULONG fetched = 0;
        bool stillInside = true;
        if (SUCCEEDED(pic->GetSelection(ecReadOnly, TF_DEFAULT_SELECTION, 1, &sel, &fetched)) &&
            fetched > 0 && sel.range) {
            ITfRange* pCompRange = nullptr;
            if (SUCCEEDED(m_pComposition->GetRange(&pCompRange)) && pCompRange) {
                stillInside = IsSelectionInsideRange(ecReadOnly, sel.range, pCompRange);
                pCompRange->Release();
            }
            sel.range->Release();
        }
        if (stillInside) {
            return S_OK;
        }

        // Caret jumped outside composition (e.g. mouse click or VOZ forum smiley insertion):
        // finalize composition cleanly (clearing underline) and reset engine.
        HRESULT hrSession = S_OK;
        CEditSession* pSession = new CEditSession(
            pic, this, &m_pComposition, L"", EditAction::EndComposition,
            m_gaDisplayAttribute, &m_inEditSession);
        pic->RequestEditSession(m_clientId, pSession, TF_ES_READWRITE | TF_ES_ASYNCDONTCARE, &hrSession);
        pSession->Release();
        if (m_pEngine) {
            vf_engine_reset(m_pEngine);
        }
        m_configReader.UpdateActiveKeystroke(false);
        return S_OK;
    }

    // No active composition: reset line word-history only when selection moved without
    // a recent keystroke (e.g. clicking a VOZ smiley icon or repositioning caret by mouse).
    const ULONGLONG elapsed = GetTickCount64() - m_lastKeyDownTick;
    if (elapsed > 140 && m_pEngine) {
        vf_engine_reset(m_pEngine);
    }
    return S_OK;
}

void CVietFlowTip::RequestEditSession(ITfContext* pContext, ITfEditSession* pSession) {
    if (!pContext || !pSession) return;
    HRESULT hrSession = S_OK;
    HRESULT hr = pContext->RequestEditSession(m_clientId, pSession, TF_ES_READWRITE | TF_ES_SYNC, &hrSession);
    if (hr == TF_E_SYNCHRONOUS || FAILED(hr)) {
        HRESULT hrAsync = pContext->RequestEditSession(m_clientId, pSession, TF_ES_READWRITE | TF_ES_ASYNCDONTCARE, &hrSession);
        (void)hrAsync;
        VF_LOG(L"RequestEditSession async fallback: 0x%08X (session hr: 0x%08X)", hrAsync, hrSession);
    }
}

bool CVietFlowTip::RequestEditSessionSync(ITfContext* pContext, ITfEditSession* pSession) {
    if (!pContext || !pSession) return false;
    HRESULT hrSession = E_FAIL;
    HRESULT hr = pContext->RequestEditSession(m_clientId, pSession, TF_ES_READWRITE | TF_ES_SYNC, &hrSession);
    return SUCCEEDED(hr) && hr != TF_S_ASYNC && SUCCEEDED(hrSession);
}

void CVietFlowTip::SyncConfig() {
    TsfSharedConfig cfg = m_configReader.Get();
    if (m_pEngine && cfg.version > 0) {
        if (!m_configInitialized || cfg.method != m_currentConfig.method) {
            vf_engine_set_method(m_pEngine, static_cast<uint8_t>(cfg.method));
        }
        if (!m_configInitialized || cfg.charset != m_currentConfig.charset) {
            vf_engine_set_charset(m_pEngine, static_cast<uint8_t>(cfg.charset));
        }
        if (!m_configInitialized || cfg.modern_style != m_currentConfig.modern_style) {
            vf_engine_set_modern_style(m_pEngine, cfg.modern_style != 0);
        }
        if (!m_configInitialized || cfg.spell_check != m_currentConfig.spell_check) {
            vf_engine_set_spell_check(m_pEngine, cfg.spell_check != 0);
        }
        if (!m_configInitialized || cfg.free_marking != m_currentConfig.free_marking) {
            vf_engine_set_free_marking(m_pEngine, cfg.free_marking != 0);
        }
        if (!m_configInitialized || cfg.auto_restore != m_currentConfig.auto_restore) {
            vf_engine_set_auto_restore(m_pEngine, cfg.auto_restore != 0);
        }
        if (!m_configInitialized || cfg.auto_switch_by_typing != m_currentConfig.auto_switch_by_typing) {
            vf_engine_set_auto_switch_by_typing(m_pEngine, cfg.auto_switch_by_typing != 0);
        }
        if (!m_configInitialized || cfg.enable_macro != m_currentConfig.enable_macro) {
            vf_engine_set_enable_macro(m_pEngine, cfg.enable_macro != 0);
        }
        m_currentConfig = cfg;
        m_configInitialized = true;
    }
}

void CVietFlowTip::ClearAndEndComposition(ITfContext* pContext) {
    VF_LOG(L"ClearAndEndComposition");
    CEditSession* pSession = new CEditSession(
        pContext, this, &m_pComposition, L"", EditAction::ClearAndEndComposition,
        m_gaDisplayAttribute, &m_inEditSession);
    RequestEditSession(pContext, pSession);
    pSession->Release();
    if (m_pEngine) {
        vf_engine_reset_word(m_pEngine);
    }
}

void CVietFlowTip::EndComposition(ITfContext* pContext) {
    VF_LOG(L"EndComposition");
    CEditSession* pSession = new CEditSession(
        pContext, this, &m_pComposition, L"", EditAction::EndComposition,
        m_gaDisplayAttribute, &m_inEditSession);
    RequestEditSession(pContext, pSession);
    pSession->Release();
    if (m_pEngine) {
        vf_engine_reset(m_pEngine);
    }
}

void CVietFlowTip::ReplaceAndEndComposition(ITfContext* pContext, const std::wstring& text, bool resetLineHistory) {
    VF_LOG(L"ReplaceAndEndComposition text='%s'", text.c_str());
    CEditSession* pSession = new CEditSession(
        pContext, this, &m_pComposition, text, EditAction::ReplaceAndEndComposition,
        m_gaDisplayAttribute, &m_inEditSession);
    RequestEditSession(pContext, pSession);
    pSession->Release();
    if (m_pEngine) {
        if (resetLineHistory) {
            vf_engine_reset(m_pEngine);
        } else {
            vf_engine_reset_word(m_pEngine);
        }
    }
}

void CVietFlowTip::FinishCompositionWithBreak(ITfContext* pContext, wchar_t breakChar) {
    VfOwnedUtf8 output = {};
    if (!vf_engine_finish_on_break_owned(
            m_pEngine, breakChar ? static_cast<uint32_t>(breakChar) : '\n', &output)) {
        VF_LOG(L"FinishCompositionWithBreak: engine failed to return owned UTF-8");
        return;
    }
    std::string utf8Word = TakeOwnedUtf8(output);
    std::wstring text = Utf8ToWide(utf8Word);
    ExpandClipboardPlaceholder(text);

    if (breakChar != 0) {
        text.push_back(breakChar);
    }

    VF_LOG(L"FinishCompositionWithBreak break='%c', finalized text='%s'", breakChar ? breakChar : L' ', text.c_str());
    if (!text.empty()) {
        ReplaceAndEndComposition(pContext, text, breakChar == 0);
    } else {
        EndComposition(pContext);
    }
}

bool CVietFlowTip::FinishCompositionWithForwardedSpace(ITfContext* pContext) {
    VfOwnedUtf8 output = {};
    if (!vf_engine_finish_on_break_owned(m_pEngine, ' ', &output)) {
        return false;
    }
    std::string utf8Word = TakeOwnedUtf8(output);
    std::wstring text = Utf8ToWide(utf8Word);
    ExpandClipboardPlaceholder(text);

    // Commit only the finalized word synchronously (clearing composition underline),
    // then let Windows forward native VK_SPACE so web rich-text editors (VOZ/Froala)
    // preserve &nbsp; spacing around inline icons.
    const EditAction action = text.empty()
        ? EditAction::ClearAndEndComposition
        : EditAction::ReplaceAndEndComposition;
    CEditSession* pSyncSession = new CEditSession(
        pContext, this, &m_pComposition, text, action, m_gaDisplayAttribute, &m_inEditSession);
    const bool synced = RequestEditSessionSync(pContext, pSyncSession);
    pSyncSession->Release();

    if (synced) {
        return true; // Caller leaves *pfEaten = FALSE so native VK_SPACE runs
    }

    text.push_back(L' ');
    HRESULT hrSession = S_OK;
    CEditSession* pAsyncSession = new CEditSession(
        pContext, this, &m_pComposition, text, EditAction::ReplaceAndEndComposition,
        m_gaDisplayAttribute, &m_inEditSession);
    pContext->RequestEditSession(m_clientId, pAsyncSession, TF_ES_READWRITE | TF_ES_ASYNCDONTCARE, &hrSession);
    pAsyncSession->Release();
    return false;
}

bool CVietFlowTip::IsModifierPressed() {
    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
    bool win = (GetKeyState(VK_LWIN) & 0x8000) != 0 || (GetKeyState(VK_RWIN) & 0x8000) != 0;
    return ctrl || alt || win;
}

std::wstring CVietFlowTip::Utf8ToWide(const std::string& str) {
    if (str.empty()) return std::wstring();
    int needed = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), static_cast<int>(str.length()), nullptr, 0);
    if (needed <= 0) return std::wstring();
    std::wstring result(needed, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), static_cast<int>(str.length()), &result[0], needed);
    return result;
}

STDMETHODIMP CVietFlowTip::OnTestKeyDown(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) {
    (void)pic;
    if (!pfEaten) return E_INVALIDARG;
    *pfEaten = FALSE;

    if (!m_isProfileActive) return S_OK;

    TsfSharedConfig cfg = m_configReader.Get();
    if (cfg.enabled == 0) return S_OK;

    if (IsModifierPressed()) return S_OK;

    UINT vk = static_cast<UINT>(wParam);
    wchar_t character = VfTsfKeyToAscii(vk, lParam);
    const bool isNav = ((vk >= VK_PRIOR && vk <= VK_DOWN) || vk == VK_DELETE);

    bool isComp = VfTsfIsCompositionChar(character, cfg.method);
    if (isComp && character >= L'0' && character <= L'9' &&
        m_pComposition == nullptr &&
        (!m_pEngine || (vf_engine_is_empty(m_pEngine) && !vf_engine_has_word_history(m_pEngine)))) {
        // Standalone digits cannot begin a Vietnamese word; pass through natively with zero overhead.
        isComp = false;
    }

    if (m_pComposition != nullptr) {
        if (isNav || vk == VK_TAB || vk == VK_RETURN || vk == VK_BACK ||
            vk == VK_ESCAPE || vk == VK_SPACE || isComp || character != 0) {
            m_lastKeyDownTick = GetTickCount64();
            *pfEaten = TRUE;
            return S_OK;
        }
        return S_OK;
    }

    if (isNav || vk == VK_RETURN || vk == VK_TAB || vk == VK_ESCAPE) {
        if (m_pEngine) {
            vf_engine_reset(m_pEngine);
        }
        return S_OK;
    }

    if (vk == VK_BACK) {
        m_lastKeyDownTick = GetTickCount64();
        if (m_pEngine && (!vf_engine_is_empty(m_pEngine) || vf_engine_has_word_history(m_pEngine))) {
            *pfEaten = TRUE;
        }
        return S_OK;
    }

    if (vk == VK_SPACE) {
        m_lastKeyDownTick = GetTickCount64();
        if (m_pEngine && vf_engine_has_word_history(m_pEngine)) {
            vf_engine_notify_external_break(m_pEngine, ' ');
        }
        return S_OK;
    }

    if (isComp) {
        m_lastKeyDownTick = GetTickCount64();
        *pfEaten = TRUE;
    } else if (character != 0 && m_pEngine && vf_engine_has_word_history(m_pEngine)) {
        m_lastKeyDownTick = GetTickCount64();
        vf_engine_notify_external_break(m_pEngine, static_cast<uint32_t>(character));
    }
    return S_OK;
}

STDMETHODIMP CVietFlowTip::OnKeyDown(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) {
    if (!pfEaten) return E_INVALIDARG;
    *pfEaten = FALSE;

    if (!m_isProfileActive) {
        if (m_pComposition && pic) {
            EndComposition(pic);
        }
        return S_OK;
    }

    m_lastKeyDownTick = GetTickCount64();

    TsfSharedConfig cfg = m_configReader.Get();
    if (cfg.enabled == 0) {
        if (m_pComposition && pic) {
            EndComposition(pic);
        }
        return S_OK;
    }

    if (!pic) return S_OK;
    AttachTextEditSink(pic);

    if (IsModifierPressed()) {
        if (m_pComposition) {
            EndComposition(pic);
        } else if (m_pEngine) {
            vf_engine_reset(m_pEngine);
        }
        return S_OK;
    }

    SyncConfig();

    UINT vk = static_cast<UINT>(wParam);
    wchar_t character = VfTsfKeyToAscii(vk, lParam);

    // Navigation keys commit active composition cleanly and pass through
    if ((vk >= VK_PRIOR && vk <= VK_DOWN) || vk == VK_DELETE) {
        if (m_pComposition) {
            FinishCompositionWithBreak(pic, 0);
            m_configReader.UpdateActiveKeystroke(false);
        } else if (m_pEngine) {
            vf_engine_reset(m_pEngine);
        }
        *pfEaten = FALSE;
        return S_OK;
    }

    // 1. Backspace in active composition or across recent committed space
    if (vk == VK_BACK) {
        if (m_pComposition) {
            VfOwnedUtf8 output = {};
            if (!vf_engine_process_backspace_owned(m_pEngine, &output)) {
                return S_OK;
            }
            std::string utf8Str = TakeOwnedUtf8(output);
            std::wstring word = Utf8ToWide(utf8Str);

            if (word.empty()) {
                ClearAndEndComposition(pic);
                m_configReader.UpdateActiveKeystroke(false);
            } else {
                CEditSession* pSession = new CEditSession(
                    pic, this, &m_pComposition, word, EditAction::StartOrUpdate,
                    m_gaDisplayAttribute, &m_inEditSession);
                RequestEditSession(pic, pSession);
                pSession->Release();
                m_configReader.UpdateActiveKeystroke(true);
            }
            *pfEaten = TRUE;
            return S_OK;
        }

        if (m_pEngine) {
            VfOwnedUtf8 expectedRaw = {};
            VfOwnedUtf8 updatedRaw = {};
            const uint8_t rewrite = vf_engine_notify_external_backspace_owned(
                m_pEngine, &expectedRaw, &updatedRaw);
            const std::wstring expectedBefore = Utf8ToWide(TakeOwnedUtf8(expectedRaw));
            const std::wstring updatedAfter = Utf8ToWide(TakeOwnedUtf8(updatedRaw));
            if (rewrite != 0 && !expectedBefore.empty()) {
                CEditSession* pSession = new CEditSession(
                    pic, this, &m_pComposition, updatedAfter, EditAction::ReopenAndUpdate,
                    m_gaDisplayAttribute, &m_inEditSession, expectedBefore);
                RequestEditSession(pic, pSession);
                const bool mismatch = pSession->ReopenMismatched();
                pSession->Release();
                if (!mismatch) {
                    m_configReader.UpdateActiveKeystroke(!updatedAfter.empty());
                    *pfEaten = TRUE;
                    return S_OK;
                }
                vf_engine_reset(m_pEngine);
            }
        }
        *pfEaten = FALSE;
        return S_OK;
    }

    // 2. Escape cancels composition
    if (vk == VK_ESCAPE) {
        if (m_pComposition) {
            EndComposition(pic);
            m_configReader.UpdateActiveKeystroke(false);
            *pfEaten = TRUE;
            return S_OK;
        }
        return S_OK;
    }

    // 3. Space commits finalized word and forwards native VK_SPACE when synchronous
    if (vk == VK_SPACE) {
        if (m_pComposition) {
            const bool forwarded = FinishCompositionWithForwardedSpace(pic);
            m_configReader.UpdateActiveKeystroke(false);
            *pfEaten = forwarded ? FALSE : TRUE;
            return S_OK;
        }
        return S_OK;
    }

    // 4. Return commits cleanly without break char and passes through to host (*pfEaten = FALSE)
    if (vk == VK_RETURN) {
        if (m_pComposition) {
            FinishCompositionWithBreak(pic, 0);
            m_configReader.UpdateActiveKeystroke(false);
            *pfEaten = FALSE;
            return S_OK;
        }
        return S_OK;
    }

    // 5. Tab commits and passes through (*pfEaten = FALSE) for control navigation
    if (vk == VK_TAB) {
        if (m_pComposition) {
            FinishCompositionWithBreak(pic, 0);
            m_configReader.UpdateActiveKeystroke(false);
            *pfEaten = FALSE;
            return S_OK;
        }
        return S_OK;
    }

    bool isComp = VfTsfIsCompositionChar(character, cfg.method);

    // 6. Composition key (letter, VNI number, bracket, VIQR mark)
    if (isComp) {
        wchar_t ch = character;
        if (ch == 0) return S_OK;

        std::wstring reopenedPrefix;
        if (m_pComposition == nullptr && m_pEngine) {
            VfOwnedUtf8 reopenedRaw = {};
            if (vf_engine_take_reopened_preedit_owned(m_pEngine, &reopenedRaw)) {
                reopenedPrefix = Utf8ToWide(TakeOwnedUtf8(reopenedRaw));
            }
        }

        VfOwnedUtf8 imeOutput = {};
        uint8_t action = vf_engine_process_ime_key_owned(
            m_pEngine, static_cast<uint32_t>(ch), GetTickCount64(), &imeOutput);
        std::string utf8Word = TakeOwnedUtf8(imeOutput);
        std::wstring word = Utf8ToWide(utf8Word);

        if (!reopenedPrefix.empty() && m_pComposition == nullptr && action != VF_IME_PASSTHROUGH) {
            if (action == VF_IME_COMMIT_CONSUME || action == VF_IME_COMMIT_FORWARD) {
                ExpandClipboardPlaceholder(word);
                CEditSession* pSession = new CEditSession(
                    pic, this, &m_pComposition, word, EditAction::ReopenAndCommit,
                    m_gaDisplayAttribute, &m_inEditSession, reopenedPrefix);
                RequestEditSession(pic, pSession);
                const bool mismatch = pSession->ReopenMismatched();
                pSession->Release();
                if (!mismatch) {
                    m_configReader.UpdateActiveKeystroke(false);
                    *pfEaten = (action == VF_IME_COMMIT_CONSUME) ? TRUE : FALSE;
                    return S_OK;
                }
            } else {
                CEditSession* pSession = new CEditSession(
                    pic, this, &m_pComposition, word, EditAction::ReopenAndUpdate,
                    m_gaDisplayAttribute, &m_inEditSession, reopenedPrefix);
                RequestEditSession(pic, pSession);
                const bool mismatch = pSession->ReopenMismatched();
                pSession->Release();
                if (!mismatch) {
                    m_configReader.UpdateActiveKeystroke(!word.empty());
                    *pfEaten = TRUE;
                    return S_OK;
                }
            }

            vf_engine_reset(m_pEngine);
            imeOutput = {};
            action = vf_engine_process_ime_key_owned(
                m_pEngine, static_cast<uint32_t>(ch), GetTickCount64(), &imeOutput);
            utf8Word = TakeOwnedUtf8(imeOutput);
            word = Utf8ToWide(utf8Word);
        }

        if (action == VF_IME_PASSTHROUGH) {
            return S_OK;
        }
        if (action == VF_IME_COMMIT_CONSUME || action == VF_IME_COMMIT_FORWARD) {
            ExpandClipboardPlaceholder(word);
            if (!word.empty()) {
                ReplaceAndEndComposition(pic, word, false);
            } else {
                EndComposition(pic);
            }
            m_configReader.UpdateActiveKeystroke(false);
            *pfEaten = (action == VF_IME_COMMIT_CONSUME) ? TRUE : FALSE;
            return S_OK;
        }

        if (word.empty()) {
            ClearAndEndComposition(pic);
            m_configReader.UpdateActiveKeystroke(false);
        } else {
            CEditSession* pSession = new CEditSession(
                pic, this, &m_pComposition, word, EditAction::StartOrUpdate,
                m_gaDisplayAttribute, &m_inEditSession);
            RequestEditSession(pic, pSession);
            pSession->Release();
            m_configReader.UpdateActiveKeystroke(true);
        }
        *pfEaten = TRUE;
        return S_OK;
    }

    // 7. Punctuation commits with the actual layout character.
    if (m_pComposition) {
        if (character != 0) {
            FinishCompositionWithBreak(pic, character);
            m_configReader.UpdateActiveKeystroke(false);
            *pfEaten = TRUE;
            return S_OK;
        }
        if (vk != VK_SHIFT && vk != VK_LSHIFT && vk != VK_RSHIFT &&
            vk != VK_CAPITAL && vk != VK_NUMLOCK && vk != VK_SCROLL) {
            FinishCompositionWithBreak(pic, 0);
            m_configReader.UpdateActiveKeystroke(false);
        }
    }

    return S_OK;
}

STDMETHODIMP CVietFlowTip::OnTestKeyUp(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) {
    (void)pic;
    (void)wParam;
    (void)lParam;
    if (pfEaten) *pfEaten = FALSE;
    return S_OK;
}

STDMETHODIMP CVietFlowTip::OnKeyUp(ITfContext* pic, WPARAM wParam, LPARAM lParam, BOOL* pfEaten) {
    (void)pic;
    (void)wParam;
    (void)lParam;
    if (pfEaten) *pfEaten = FALSE;
    return S_OK;
}

STDMETHODIMP CVietFlowTip::OnPreservedKey(ITfContext* pic, REFGUID rguid, BOOL* pfEaten) {
    (void)pic;
    (void)rguid;
    if (pfEaten) *pfEaten = FALSE;
    return S_OK;
}
