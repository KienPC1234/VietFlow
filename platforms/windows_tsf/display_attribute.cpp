// VietFlow Windows TSF - Composition Underline Display Attribute Provider
// Licensed under GNU General Public License v3.0 (GPLv3)

#include "display_attribute.h"
#include <oleauto.h>

extern LONG g_cDllRef;
extern "C" const GUID GUID_VietFlowDisplayAttr;

CDisplayAttributeInfo::CDisplayAttributeInfo()
    : m_cRef(1)
{
    InterlockedIncrement(&g_cDllRef);
}

CDisplayAttributeInfo::~CDisplayAttributeInfo() {
    InterlockedDecrement(&g_cDllRef);
}

STDMETHODIMP CDisplayAttributeInfo::QueryInterface(REFIID riid, void** ppvObj) {
    if (!ppvObj) return E_POINTER;
    if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITfDisplayAttributeInfo)) {
        *ppvObj = static_cast<ITfDisplayAttributeInfo*>(this);
        AddRef();
        return S_OK;
    }
    *ppvObj = nullptr;
    return E_NOINTERFACE;
}

STDMETHODIMP_(ULONG) CDisplayAttributeInfo::AddRef() {
    return InterlockedIncrement(&m_cRef);
}

STDMETHODIMP_(ULONG) CDisplayAttributeInfo::Release() {
    ULONG c = InterlockedDecrement(&m_cRef);
    if (c == 0) {
        delete this;
    }
    return c;
}

STDMETHODIMP CDisplayAttributeInfo::GetGUID(GUID* pguid) {
    if (!pguid) return E_INVALIDARG;
    *pguid = GUID_VietFlowDisplayAttr;
    return S_OK;
}

STDMETHODIMP CDisplayAttributeInfo::GetDescription(BSTR* pbstrDesc) {
    if (!pbstrDesc) return E_INVALIDARG;
    *pbstrDesc = SysAllocString(L"VietFlow TSF Composition Underline");
    return (*pbstrDesc) ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP CDisplayAttributeInfo::GetAttributeInfo(TF_DISPLAYATTRIBUTE* pda) {
    if (!pda) return E_INVALIDARG;
    pda->crText.type = TF_CT_NONE;
    pda->crBk.type = TF_CT_NONE;
    pda->lsStyle = TF_LS_SOLID;
    pda->fBoldLine = FALSE;
    pda->crLine.type = TF_CT_NONE;
    pda->bAttr = TF_ATTR_INPUT;
    return S_OK;
}

STDMETHODIMP CDisplayAttributeInfo::SetAttributeInfo(const TF_DISPLAYATTRIBUTE* pda) {
    (void)pda;
    return E_NOTIMPL;
}

STDMETHODIMP CDisplayAttributeInfo::Reset() {
    return S_OK;
}

CEnumDisplayAttributeInfo::CEnumDisplayAttributeInfo()
    : m_cRef(1)
    , m_index(0)
{
    InterlockedIncrement(&g_cDllRef);
}

CEnumDisplayAttributeInfo::~CEnumDisplayAttributeInfo() {
    InterlockedDecrement(&g_cDllRef);
}

STDMETHODIMP CEnumDisplayAttributeInfo::QueryInterface(REFIID riid, void** ppvObj) {
    if (!ppvObj) return E_POINTER;
    if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IEnumTfDisplayAttributeInfo)) {
        *ppvObj = static_cast<IEnumTfDisplayAttributeInfo*>(this);
        AddRef();
        return S_OK;
    }
    *ppvObj = nullptr;
    return E_NOINTERFACE;
}

STDMETHODIMP_(ULONG) CEnumDisplayAttributeInfo::AddRef() {
    return InterlockedIncrement(&m_cRef);
}

STDMETHODIMP_(ULONG) CEnumDisplayAttributeInfo::Release() {
    ULONG c = InterlockedDecrement(&m_cRef);
    if (c == 0) {
        delete this;
    }
    return c;
}

STDMETHODIMP CEnumDisplayAttributeInfo::Clone(IEnumTfDisplayAttributeInfo** ppEnum) {
    if (!ppEnum) return E_INVALIDARG;
    CEnumDisplayAttributeInfo* pClone = new CEnumDisplayAttributeInfo();
    pClone->m_index = m_index;
    *ppEnum = pClone;
    return S_OK;
}

STDMETHODIMP CEnumDisplayAttributeInfo::Next(ULONG ulCount, ITfDisplayAttributeInfo** rgInfo, ULONG* pcFetched) {
    if (!rgInfo) return E_POINTER;
    if (ulCount == 0) {
        if (pcFetched) *pcFetched = 0;
        return S_OK;
    }

    ULONG fetched = 0;
    if (m_index == 0) {
        rgInfo[0] = new CDisplayAttributeInfo();
        fetched = 1;
        m_index = 1;
    }

    if (pcFetched) {
        *pcFetched = fetched;
    }
    return (fetched == ulCount) ? S_OK : S_FALSE;
}

STDMETHODIMP CEnumDisplayAttributeInfo::Reset() {
    m_index = 0;
    return S_OK;
}

STDMETHODIMP CEnumDisplayAttributeInfo::Skip(ULONG ulCount) {
    if (ulCount > 0 && m_index == 0) {
        m_index = 1;
        return (ulCount == 1) ? S_OK : S_FALSE;
    }
    return (ulCount == 0) ? S_OK : S_FALSE;
}
