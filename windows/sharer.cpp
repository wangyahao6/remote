#include "sharer.h"

namespace {

HRESULT setNumber(IRDPSRAPISessionProperties* properties, const wchar_t* name, LONG number) {
    Bstr key(name);
    VARIANT value{};
    value.vt = VT_I4;
    value.lVal = number;
    return properties->put_Property(key.get(), value);
}

BOOL CALLBACK collectMonitor(HMONITOR, HDC, LPRECT rect, LPARAM argument) {
    reinterpret_cast<std::vector<RECT>*>(argument)->push_back(*rect);
    return TRUE;
}

}

HRESULT Sharer::open(const std::wstring& key, unsigned short& port, std::string& invitation) {
    HRESULT result = session_.create(__uuidof(RDPSession));
    if (FAILED(result)) return result;
    Com<IRDPSRAPISessionProperties> properties;
    if (FAILED(result = session_->get_Properties(properties.out())) ||
        FAILED(result = setNumber(properties.get(), L"PortProtocol", AF_INET)) ||
        FAILED(result = events_.open(session_.get(), [this](DISPID id, const DISPPARAMS& values) {
            onEvent(id, values);
        }))) return result;
    diagnostics_.open(session_.get());
    if (FAILED(result = session_->Open())) return result;
    open_ = true;

    Com<IRDPSRAPIInvitationManager> invitations;
    Com<IRDPSRAPIInvitation> ticket;
    Bstr group(L"Course"), password(key.c_str()), connection;
    if (FAILED(result = session_->get_Invitations(invitations.out())) ||
        FAILED(result = invitations->CreateInvitation(nullptr, group.get(), password.get(), 4,
                                                        ticket.out())) ||
        FAILED(result = ticket->get_ConnectionString(connection.out()))) return result;
    if (!connection.get()) return E_UNEXPECTED;
    std::wstring xml(connection.get(), SysStringLen(connection.get()));
    if (FAILED(result = invitationPort(xml, port))) return result;
    invitation = toUtf8(xml);
    if (invitation.empty() || invitation.size() > net::maxInvitation) return E_INVALIDARG;
    EnumDisplayMonitors(nullptr, nullptr, collectMonitor, reinterpret_cast<LPARAM>(&monitors_));
    monitor_ = monitors_.size();
    return S_OK;
}

void Sharer::onEvent(DISPID event, const DISPPARAMS& parameters) {
    if (event == DISPID_RDPSRAPI_EVENT_ON_VIRTUAL_CHANNEL_DATARECEIVED) {
        diagnostics_.receive(parameters, true);
        return;
    }
    if (event != DISPID_RDPSRAPI_EVENT_ON_ATTENDEE_CONNECTED &&
        event != DISPID_RDPSRAPI_EVENT_ON_ATTENDEE_DISCONNECTED &&
        event != DISPID_RDPSRAPI_EVENT_ON_CTRLLEVEL_CHANGE_REQUEST) return;
    if (!parameters.cArgs || parameters.rgvarg[parameters.cArgs - 1].vt != VT_DISPATCH) return;
    auto* dispatch = parameters.rgvarg[parameters.cArgs - 1].pdispVal;
    Com<IRDPSRAPIAttendee> attendee;
    long id = -1;
    if (!dispatch || FAILED(attendee.query(dispatch)) || FAILED(attendee->get_Id(&id))) return;
    if (event == DISPID_RDPSRAPI_EVENT_ON_ATTENDEE_CONNECTED) {
        ++viewers_;
        diagnostics_.allow(id);
        attendee->put_ControlLevel(CTRL_LEVEL_VIEW);
    } else if (event == DISPID_RDPSRAPI_EVENT_ON_ATTENDEE_DISCONNECTED) {
        diagnostics_.remove(id);
        if (viewers_ > 0) --viewers_;
        if (id == controlId_) {
            granted_.reset();
            controlId_ = -1;
        }
        if (id == requestId_) {
            requested_.reset();
            requestId_ = -1;
        }
    } else if (parameters.cArgs == 2 && parameters.rgvarg[0].vt == VT_I4 &&
               parameters.rgvarg[0].lVal == CTRL_LEVEL_INTERACTIVE && id != controlId_ &&
               !requested_) {
        requestId_ = id;
        requested_ = std::move(attendee);
    }
}

HRESULT Sharer::toggleControl() {
    if (granted_) {
        HRESULT result = granted_->put_ControlLevel(CTRL_LEVEL_VIEW);
        if (SUCCEEDED(result)) {
            granted_.reset();
            controlId_ = -1;
        }
        return result;
    }
    if (!requested_) return E_UNEXPECTED;
    HRESULT result = requested_->put_ControlLevel(CTRL_LEVEL_INTERACTIVE);
    if (SUCCEEDED(result)) {
        granted_ = std::move(requested_);
        controlId_ = std::exchange(requestId_, -1);
    } else {
        requested_.reset();
        requestId_ = -1;
    }
    return result;
}

HRESULT Sharer::nextMonitor() {
    if (!session_ || monitors_.size() < 2) return HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
    size_t next = monitor_ == monitors_.size() ? 0 : (monitor_ + 1) % monitors_.size();
    const RECT& rect = monitors_[next];
    HRESULT result = session_->SetDesktopSharedRect(rect.left, rect.top, rect.right, rect.bottom);
    if (SUCCEEDED(result)) monitor_ = next;
    return result;
}

std::wstring Sharer::status() const {
    if (!open_) return {};
    auto text = L"观看人数 " + std::to_wstring(viewers_);
    if (granted_) text += L"，控制者 #" + std::to_wstring(controlId_);
    if (requested_) text += L"，#" + std::to_wstring(requestId_) + L" 申请控制";
    return text;
}

void Sharer::close() {
    events_.close();
    diagnostics_.close();
    requested_.reset();
    granted_.reset();
    if (open_) session_->Close();
    session_.reset();
    open_ = false;
    viewers_ = 0;
    controlId_ = requestId_ = -1;
    monitors_.clear();
}
