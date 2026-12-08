#pragma once

#include "diagnostics.h"

#include <vector>

class Sharer {
public:
    ~Sharer() { close(); }
    HRESULT open(const std::wstring& key, net::Endpoint& endpoint, std::string& invitation);
    HRESULT toggleControl();
    HRESULT nextMonitor();
    std::wstring status() const;
    bool controlAvailable() const { return granted_ || requested_; }
    bool unsafe() const { return unsafe_; }
    bool hasGranted() const { return static_cast<bool>(granted_); }
    Diagnostics& diagnostics() { return diagnostics_; }
    void close();

private:
    void controlFeedback(IRDPSRAPIAttendee* attendee, long id, const wchar_t* state, HRESULT reason);
    bool restrictToView(IRDPSRAPIAttendee* attendee);
    void disconnectAttendee(IDispatch* dispatch);
    void onEvent(DISPID event, const DISPPARAMS& parameters);
    Com<IRDPSRAPISharingSession> session_;
    Subscription events_;
    Diagnostics diagnostics_;
    Com<IRDPSRAPIAttendee> granted_, requested_;
    long controlId_ = -1;
    long requestId_ = -1;
    long viewers_ = 0;
    bool changingControl_ = false, unsafe_ = false;
    std::wstring controlError_, controlFeedbackIssue_;
    bool open_ = false;
    size_t monitor_ = 0;
    std::vector<RECT> monitors_;
};
