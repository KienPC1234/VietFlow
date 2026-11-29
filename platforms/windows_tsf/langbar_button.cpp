// VietFlow Windows TSF - System Tray Language Bar Input Mode Icon
// Licensed under GNU General Public License v3.0 (GPLv3)

#include "langbar_button.h"
#include <oleauto.h>
#include <olectl.h>
#include <cwchar>

extern HINSTANCE g_hInst;
extern LONG g_cDllRef;
extern "C" const GUID CLSID_VietFlowTip;

// {B9931692-A2B3-4FAB-BF33-9EC6F9FB96AC} = GUID_LBI_INPUTMODE
static const GUID kGuidLbiInputMode = {
    0xb9931692, 0xa2b3, 0x4fab, { 0xbf, 0x33, 0x9e, 0xc6, 0xf9, 0xfb, 0x96, 0xac }
};

CLangBarItemButton::CLangBarItemButton()
    : m_cRef(1)
    , m_pSink(nullptr)
    , m_dwSinkCookie(1)
{
    InterlockedIncrement(&g_cDllRef);
}

CLangBarItemButton::~CLangBarItemButton() {
    if (m_pSink) {
        m_pSink->Release();
        m_pSink = nullptr;
    }
    InterlockedDecrement(&g_cDllRef);
}

STDMETHODIMP CLangBarItemButton::QueryInterface(REFIID riid, void** ppvObj) {
    if (!ppvObj) return E_POINTER;
    if (IsEqualIID(riid, IID_IUnknown) ||
        IsEqualIID(riid, IID_ITfLangBarItem) ||
        IsEqualIID(riid, IID_ITfLangBarItemButton)) {
        *ppvObj = static_cast<ITfLangBarItemButton*>(this);
    } else if (IsEqualIID(riid, IID_ITfSource)) {
        *ppvObj = static_cast<ITfSource*>(this);
    } else {
        *ppvObj = nullptr;
        return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
}

STDMETHODIMP_(ULONG) CLangBarItemButton::AddRef() {
    return InterlockedIncrement(&m_cRef);
}

STDMETHODIMP_(ULONG) CLangBarItemButton::Release() {
    ULONG c = InterlockedDecrement(&m_cRef);
    if (c == 0) {
        delete this;
    }
    return c;
}

STDMETHODIMP CLangBarItemButton::GetInfo(TF_LANGBARITEMINFO* pInfo) {
    if (!pInfo) return E_INVALIDARG;
    pInfo->clsidService = CLSID_VietFlowTip;
    pInfo->guidItem = kGuidLbiInputMode;
    pInfo->dwStyle = TF_LBI_STYLE_BTN_BUTTON | TF_LBI_STYLE_SHOWNINTRAY;
    pInfo->ulSort = 0;
    wcsncpy_s(pInfo->szDescription, L"VietFlow TSF", _TRUNCATE);
    return S_OK;
}

STDMETHODIMP CLangBarItemButton::GetStatus(DWORD* pdwStatus) {
    if (!pdwStatus) return E_INVALIDARG;
    *pdwStatus = 0;
    return S_OK;
}

STDMETHODIMP CLangBarItemButton::Show(BOOL fShow) {
    (void)fShow;
    return E_NOTIMPL;
}

STDMETHODIMP CLangBarItemButton::GetTooltipString(BSTR* pbstrToolTip) {
    if (!pbstrToolTip) return E_INVALIDARG;
    *pbstrToolTip = SysAllocString(L"VietFlow - Bộ gõ tiếng Việt (TSF)");
    return (*pbstrToolTip) ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP CLangBarItemButton::OnClick(TfLBIClick click, POINT pt, const RECT* prcArea) {
    (void)click;
    (void)pt;
    (void)prcArea;
    HWND hwndDaemon = FindWindowW(L"VietFlowMessageWindowClass", L"VietFlowDaemon");
    if (hwndDaemon) {
        PostMessageW(hwndDaemon, WM_USER + 102 /* WM_SETTINGS */, 0, 0);
    }
    return S_OK;
}

STDMETHODIMP CLangBarItemButton::InitMenu(ITfMenu* pMenu) {
    (void)pMenu;
    return E_NOTIMPL;
}

STDMETHODIMP CLangBarItemButton::OnMenuSelect(UINT wID) {
    (void)wID;
    return E_NOTIMPL;
}

STDMETHODIMP CLangBarItemButton::GetIcon(HICON* phIcon) {
    if (!phIcon) return E_INVALIDARG;
    const int cx = GetSystemMetrics(SM_CXSMICON);
    const int cy = GetSystemMetrics(SM_CYSMICON);
    // Caller owns the returned HICON and calls DestroyIcon; do NOT pass LR_SHARED.
    HICON hIcon = static_cast<HICON>(
        LoadImageW(g_hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, cx, cy, LR_DEFAULTCOLOR));
    if (!hIcon) {
        hIcon = CopyIcon(LoadIconW(nullptr, reinterpret_cast<LPCWSTR>(IDI_APPLICATION)));
    }
    *phIcon = hIcon;
    return hIcon ? S_OK : E_FAIL;
}

STDMETHODIMP CLangBarItemButton::GetText(BSTR* pbstrText) {
    if (!pbstrText) return E_INVALIDARG;
    *pbstrText = SysAllocString(L"V");
    return (*pbstrText) ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP CLangBarItemButton::AdviseSink(REFIID riid, IUnknown* punk, DWORD* pdwCookie) {
    if (!punk || !pdwCookie) return E_INVALIDARG;
    if (!IsEqualIID(riid, IID_ITfLangBarItemSink)) return CONNECT_E_CANNOTCONNECT;
    if (m_pSink) return CONNECT_E_ADVISELIMIT;

    HRESULT hr = punk->QueryInterface(IID_ITfLangBarItemSink, reinterpret_cast<void**>(&m_pSink));
    if (FAILED(hr)) {
        m_pSink = nullptr;
        return E_NOINTERFACE;
    }
    *pdwCookie = m_dwSinkCookie;
    return S_OK;
}

STDMETHODIMP CLangBarItemButton::UnadviseSink(DWORD dwCookie) {
    if (!m_pSink || dwCookie != m_dwSinkCookie) return CONNECT_E_NOCONNECTION;
    m_pSink->Release();
    m_pSink = nullptr;
    return S_OK;
}
