#pragma once

#include "events.h"

#include <map>
#include <string_view>

class Diagnostics {
public:
    template<class Session>
    HRESULT open(Session* session) {
        Com<IRDPSRAPIVirtualChannelManager> manager;
        HRESULT result = session->get_VirtualChannelManager(manager.out());
        if (SUCCEEDED(result) && !manager) result = E_NOINTERFACE;
        if (SUCCEEDED(result)) {
            Bstr name(L"CRDIAG");
            result = name.get() ? manager->CreateVirtualChannel(name.get(), CHANNEL_PRIORITY_LO, 0,
                       channel_.out()) : E_OUTOFMEMORY;
        }
        if (SUCCEEDED(result) && !channel_) result = E_NOINTERFACE;
        if (FAILED(result)) {
            channel_.reset();
            logFailure(L"诊断通道初始化失败", result);
        }
        return result;
    }

    bool available() const { return static_cast<bool>(channel_); }
    const std::wstring& error() const { return error_; }
    bool waiting() const { return replyDeadline_ != 0; }
    HRESULT allow(long attendee);
    void remove(long attendee);
    void receive(const DISPPARAMS& args, bool sharing);
    HRESULT request();
    long pending() const;
    HRESULT answer(bool approved);
    std::wstring takeReport() { return std::exchange(report_, {}); }
    HRESULT control(long attendee, const wchar_t* status);
    std::wstring takeControlNotice() { return std::exchange(controlNotice_, {}); }
    void close();

private:
    HRESULT send(const std::wstring& text, long attendee);
    void logFailure(const wchar_t* action, HRESULT result);

    Com<IRDPSRAPIVirtualChannel> channel_;
    std::map<long, unsigned long long> attendees_;
    long requester_ = -1;
    ULONGLONG requestDeadline_ = 0;
    ULONGLONG replyDeadline_ = 0;
    std::wstring report_, controlNotice_, error_;
};
