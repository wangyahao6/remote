#pragma once

#include "com.h"

#include <rdpencomapi.h>

#include <functional>

class Events final : public IDispatch {
public:
    using Handler = std::function<void(DISPID, const DISPPARAMS&)>;
    explicit Events(Handler handler) : handler_(std::move(handler)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** output) override;
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
    ULONG STDMETHODCALLTYPE Release() override;
    HRESULT STDMETHODCALLTYPE GetTypeInfoCount(UINT* count) override {
        *count = 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetTypeInfo(UINT, LCID, ITypeInfo**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetIDsOfNames(REFIID, LPOLESTR*, UINT, LCID, DISPID*) override {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE Invoke(DISPID id, REFIID, LCID, WORD, DISPPARAMS* parameters,
                                     VARIANT*, EXCEPINFO*, UINT*) override;

private:
    ULONG references_ = 1;
    Handler handler_;
};

class Subscription {
public:
    ~Subscription() { close(); }
    HRESULT open(IUnknown* source, Events::Handler handler);
    void close();

private:
    Com<IConnectionPoint> point_;
    DWORD cookie_ = 0;
};
