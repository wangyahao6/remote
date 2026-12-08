#include "viewer.h"

HRESULT ViewerSite::QueryInterface(REFIID id, void** output) {
    *output = nullptr;
    if (id == IID_IUnknown || id == IID_IOleClientSite) {
        *output = static_cast<IOleClientSite*>(this);
    } else if (id == IID_IOleWindow || id == IID_IOleInPlaceSite) {
        *output = static_cast<IOleInPlaceSite*>(this);
    } else if (id == IID_IOleInPlaceFrame || id == IID_IOleInPlaceUIWindow) {
        *output = static_cast<IOleInPlaceFrame*>(this);
    }
    if (!*output) return E_NOINTERFACE;
    AddRef();
    return S_OK;
}

HRESULT ViewerSite::GetWindowContext(IOleInPlaceFrame** frame, IOleInPlaceUIWindow** document,
                                     LPRECT position, LPRECT clip, LPOLEINPLACEFRAMEINFO info) {
    *frame = this;
    AddRef();
    *document = nullptr;
    GetClientRect(window, position);
    *clip = *position;
    *info = {sizeof(*info), FALSE, GetAncestor(window, GA_ROOT), nullptr, 0};
    return S_OK;
}

HRESULT Viewer::open(HWND window, const std::wstring& xml, const std::wstring& key,
                      Events::Handler handler) {
    site_.window = window;
    HRESULT result = object_.create(__uuidof(RDPViewer));
    if (FAILED(result)) return result;
    if (FAILED(result = object_->SetClientSite(&site_)) ||
        FAILED(result = OleSetContainedObject(object_.get(), TRUE)) ||
        FAILED(result = viewer_.query(object_.get())) ||
        FAILED(result = events_.open(viewer_.get(), [this, handler = std::move(handler)](
            DISPID event, const DISPPARAMS& args) {
            if (event == DISPID_RDPSRAPI_EVENT_ON_VIRTUAL_CHANNEL_DATARECEIVED) {
                diagnostics_.receive(args, false);
            } else {
                handler(event, args);
            }
        }))) return result;
    const HRESULT channelResult = diagnostics_.open(viewer_.get());
    if (FAILED(channelResult)) OutputDebugStringW(L"Viewer continues with the diagnostic channel disabled.\n");
    RECT area{};
    GetClientRect(window, &area);
    if (FAILED(result = object_->DoVerb(OLEIVERB_INPLACEACTIVATE, nullptr, &site_, 0, window,
                                       &area))) return result;
    viewer_->put_SmartSizing(VARIANT_TRUE);
    Bstr ticket(xml.c_str()), name(L"课程主控"), password(key.c_str());
    return viewer_->Connect(ticket.get(), name.get(), password.get());
}

HRESULT Viewer::requestControl() {
    return viewer_ ? viewer_->RequestControl(CTRL_LEVEL_INTERACTIVE) : E_UNEXPECTED;
}

bool Viewer::translate(MSG& msg) {
    if (!object_ || msg.message < WM_KEYFIRST || msg.message > WM_KEYLAST ||
        (msg.hwnd != site_.window && !IsChild(site_.window, msg.hwnd))) return false;
    Com<IOleInPlaceActiveObject> active;
    return SUCCEEDED(active.query(object_.get())) && active->TranslateAccelerator(&msg) == S_OK;
}

void Viewer::resize() {
    Com<IOleInPlaceObject> inplace;
    if (object_ && SUCCEEDED(inplace.query(object_.get()))) {
        RECT area{};
        GetClientRect(site_.window, &area);
        inplace->SetObjectRects(&area, &area);
    }
}

void Viewer::close() {
    events_.close();
    diagnostics_.close();
    if (viewer_) {
        viewer_->Disconnect();
        viewer_.reset();
    }
    if (object_) {
        object_->Close(OLECLOSE_NOSAVE);
        object_->SetClientSite(nullptr);
        object_.reset();
    }
}
