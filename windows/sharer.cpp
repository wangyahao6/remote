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

HRESULT Sharer::open(const std::wstring& key, net::Endpoint& endpoint, std::string& invitation) {
    HRESULT result = session_.create(__uuidof(RDPSession));
    if (FAILED(result)) return result;
    Com<IRDPSRAPISessionProperties> properties;
    if (FAILED(result = session_->get_Properties(properties.out())) ||
        FAILED(result = setNumber(properties.get(), L"PortProtocol", AF_INET)) ||
        FAILED(result = events_.open(session_.get(), [this](DISPID id, const DISPPARAMS& values) {
            onEvent(id, values);
        }))) return result;
    const HRESULT channelResult = diagnostics_.open(session_.get());
    if (FAILED(channelResult)) OutputDebugStringW(L"Share continues with the diagnostic channel disabled.\n");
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
    if (FAILED(result = invitationEndpoint(xml, endpoint))) return result;
    invitation = toUtf8(xml);
    if (invitation.empty() || invitation.size() > net::maxInvitation) return E_INVALIDARG;
    EnumDisplayMonitors(nullptr, nullptr, collectMonitor, reinterpret_cast<LPARAM>(&monitors_));
    monitor_ = monitors_.size();
    return S_OK;
}

void Sharer::controlFeedback(IRDPSRAPIAttendee* attendee, long id, const wchar_t* state, HRESULT reason) {
    if (SUCCEEDED(diagnostics_.control(id, state))) return;
    Com<IRDPSRAPISharingSession2> newer;
    HRESULT result = newer.query(session_.get());
    if (SUCCEEDED(result)) {
        const std::wstring_view feedback(state);
        const auto level = feedback == L"VIEW" ? CTRL_LEVEL_VIEW : CTRL_LEVEL_INTERACTIVE;
        result = newer->SendControlLevelChangeResponse(attendee, level,
                                                      feedback == L"PENDING" ? E_PENDING : reason);
    }
    if (SUCCEEDED(result)) return;
    controlFeedbackIssue_ = L"主控 #" + std::to_wstring(id) + L" " +
        errorText(L"控制反馈不可用，请以被控端显示的权限为准", result);
    OutputDebugStringW((controlFeedbackIssue_ + L"\n").c_str());
}

bool Sharer::restrictToView(IRDPSRAPIAttendee* attendee) {
    HRESULT result = attendee->put_ControlLevel(CTRL_LEVEL_VIEW);
    if (SUCCEEDED(result)) return true;
    controlError_ = errorText(L"无法限制主控为仅观看", result);
    if (FAILED(attendee->TerminateConnection())) {
        controlError_ += L"，无法断开该主控。";
        // Let the UI stop sharing outside the COM callback.
        unsafe_ = true;
    }
    OutputDebugStringW((controlError_ + L"\n").c_str());
    return false;
}

void Sharer::disconnectAttendee(IDispatch* dispatch) {
    Com<IRDPSRAPIAttendeeDisconnectInfo> info;
    Com<IRDPSRAPIAttendee> attendee;
    if (SUCCEEDED(info.query(dispatch))) {
        if (FAILED(info->get_Attendee(attendee.out()))) return;
    } else if (FAILED(attendee.query(dispatch))) {
        return;
    }
    long id = -1;
    if (!attendee || FAILED(attendee->get_Id(&id))) return;
    diagnostics_.remove(id);
    if (viewers_ > 0) --viewers_;
    if (id == controlId_) {
        controlId_ = -1;
        granted_.reset();
    }
    if (id == requestId_) {
        requestId_ = -1;
        requested_.reset();
    }
}

void Sharer::onEvent(DISPID event, const DISPPARAMS& parameters) {
    if (event == DISPID_RDPSRAPI_EVENT_ON_VIRTUAL_CHANNEL_DATARECEIVED) {
        diagnostics_.receive(parameters, true);
        return;
    }
    if (event != DISPID_RDPSRAPI_EVENT_ON_ATTENDEE_CONNECTED &&
        event != DISPID_RDPSRAPI_EVENT_ON_ATTENDEE_DISCONNECTED &&
        event != DISPID_RDPSRAPI_EVENT_ON_ATTENDEE_UPDATE &&
        event != DISPID_RDPSRAPI_EVENT_ON_CTRLLEVEL_CHANGE_REQUEST) return;
    const UINT expected = event == DISPID_RDPSRAPI_EVENT_ON_CTRLLEVEL_CHANGE_REQUEST ? 2 : 1;
    if (parameters.cArgs != expected || !parameters.rgvarg ||
        parameters.rgvarg[expected - 1].vt != VT_DISPATCH) return;
    auto* dispatch = parameters.rgvarg[expected - 1].pdispVal;
    if (!dispatch) return;
    if (event == DISPID_RDPSRAPI_EVENT_ON_ATTENDEE_DISCONNECTED) {
        disconnectAttendee(dispatch);
        return;
    }

    Com<IRDPSRAPIAttendee> attendee;
    long id = -1;
    if (FAILED(attendee.query(dispatch)) || FAILED(attendee->get_Id(&id)) || id <= 0) return;
    if (event == DISPID_RDPSRAPI_EVENT_ON_ATTENDEE_CONNECTED) {
        ++viewers_;
        if (!restrictToView(attendee.get())) return;
        if (diagnostics_.available() && FAILED(diagnostics_.allow(id))) return;
    } else if (event == DISPID_RDPSRAPI_EVENT_ON_ATTENDEE_UPDATE) {
        CTRL_LEVEL actual = CTRL_LEVEL_NONE;
        if (changingControl_ || FAILED(attendee->get_ControlLevel(&actual))) return;
        if (id != controlId_ && actual == CTRL_LEVEL_INTERACTIVE) {
            restrictToView(attendee.get());
        } else if (id == controlId_ && actual != CTRL_LEVEL_INTERACTIVE) {
            controlId_ = -1;
            granted_.reset();
            controlFeedback(attendee.get(), id, L"VIEW", S_OK);
        }
    } else if (parameters.rgvarg[0].vt == VT_I4) {
        const auto level = parameters.rgvarg[0].lVal;
        if ((level == CTRL_LEVEL_VIEW || level == CTRL_LEVEL_NONE) && !changingControl_) {
            if (id == controlId_) toggleControl();
            if (id == requestId_) {
                requestId_ = -1;
                requested_.reset();
                controlFeedback(attendee.get(), id, L"VIEW", S_OK);
            }
        } else if (level == CTRL_LEVEL_INTERACTIVE) {
            if (id == controlId_ && !changingControl_) {
                controlFeedback(attendee.get(), id, L"GRANTED", S_OK);
            } else if (changingControl_ || granted_ || (requested_ && id != requestId_)) {
                controlFeedback(attendee.get(), id, L"BUSY", HRESULT_FROM_WIN32(ERROR_BUSY));
            } else {
                if (!requested_) {
                    requestId_ = id;
                    requested_ = std::move(attendee);
                }
                controlFeedback(requested_.get(), id, L"PENDING", S_OK);
            }
        }
    }
}

HRESULT Sharer::toggleControl() {
    if (changingControl_) return HRESULT_FROM_WIN32(ERROR_BUSY);
    auto* current = granted_ ? granted_.get() : requested_.get();
    if (!current) return E_UNEXPECTED;
    Com<IRDPSRAPIAttendee> attendee;
    HRESULT result = attendee.query(current);
    if (FAILED(result)) return result;

    const bool revoke = static_cast<bool>(granted_);
    const long id = revoke ? controlId_ : requestId_;
    changingControl_ = true;
    const auto target = revoke ? CTRL_LEVEL_VIEW : CTRL_LEVEL_INTERACTIVE;
    result = attendee->put_ControlLevel(target);
    if (SUCCEEDED(result)) {
        CTRL_LEVEL actual = CTRL_LEVEL_NONE;
        result = attendee->get_ControlLevel(&actual);
        if (SUCCEEDED(result) && actual != target) result = E_FAIL;
    }
    if (!revoke && FAILED(result) && id == requestId_) restrictToView(attendee.get());
    changingControl_ = false;

    if (revoke && id == controlId_) {
        if (SUCCEEDED(result)) {
            controlId_ = -1;
            granted_.reset();
            controlFeedback(attendee.get(), id, L"VIEW", S_OK);
        } else {
            controlFeedback(attendee.get(), id, L"ERROR", result);
        }
    } else if (!revoke && id == requestId_) {
        requestId_ = -1;
        requested_.reset();
        if (SUCCEEDED(result)) {
            controlId_ = id;
            granted_ = std::move(attendee);
            controlFeedback(granted_.get(), id, L"GRANTED", S_OK);
        } else {
            controlFeedback(attendee.get(), id, L"ERROR", result);
        }
    }
    if (FAILED(result)) {
        controlError_ = errorText(L"无法更改控制权", result);
        OutputDebugStringW((controlError_ + L"\n").c_str());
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
    if (!controlError_.empty()) text += L"  " + controlError_;
    if (!controlFeedbackIssue_.empty()) text += L"  " + controlFeedbackIssue_;
    if (!diagnostics_.error().empty()) text += L"  " + diagnostics_.error();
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
    unsafe_ = changingControl_ = false;
    controlError_.clear();
    controlFeedbackIssue_.clear();
    controlId_ = requestId_ = -1;
    monitors_.clear();
}
