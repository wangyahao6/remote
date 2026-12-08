#include "events.h"

#include <new>

HRESULT Events::QueryInterface(REFIID id, void** output) {
    *output = nullptr;
    if (id != IID_IUnknown && id != IID_IDispatch && id != __uuidof(_IRDPSessionEvents)) {
        return E_NOINTERFACE;
    }
    *output = static_cast<IDispatch*>(this);
    AddRef();
    return S_OK;
}

ULONG Events::Release() {
    ULONG left = --references_;
    if (!left) delete this;
    return left;
}

HRESULT Events::Invoke(DISPID id, REFIID, LCID, WORD, DISPPARAMS* parameters,
                       VARIANT*, EXCEPINFO*, UINT*) {
    if (!parameters) return E_POINTER;
    handler_(id, *parameters);
    return S_OK;
}

HRESULT Subscription::open(IUnknown* source, Events::Handler handler) {
    Com<IConnectionPointContainer> container;
    HRESULT result = container.query(source);
    if (FAILED(result)) return result;
    result = container->FindConnectionPoint(__uuidof(_IRDPSessionEvents), point_.out());
    if (FAILED(result)) return result;
    auto* sink = new (std::nothrow) Events(std::move(handler));
    if (!sink) return E_OUTOFMEMORY;
    result = point_->Advise(sink, &cookie_);
    sink->Release();
    return result;
}

void Subscription::close() {
    if (cookie_) point_->Unadvise(std::exchange(cookie_, 0));
    point_.reset();
}
