#pragma once

#include "events.h"

class Diagnostics {
public:
    template<class Session>
    HRESULT open(Session* session) {
        Com<IRDPSRAPIVirtualChannelManager> manager;
        HRESULT result = session->get_VirtualChannelManager(manager.out());
        if (FAILED(result)) return result;
        Bstr name(channelName);
        return manager->CreateVirtualChannel(name.get(), CHANNEL_PRIORITY_LO, 0, channel_.out());
    }
    void allow(long attendee);
    void remove(long attendee);
    void receive(const DISPPARAMS& args, bool sharing);
    HRESULT request();
    long pending() const;
    HRESULT answer(bool approved);
    std::wstring takeReport() { return std::exchange(report_, {}); }
    void close();

private:
    HRESULT send(const wchar_t* text, long attendee);
    static constexpr auto channelName = L"CRDIAG";
    Com<IRDPSRAPIVirtualChannel> channel_;
    long requester_ = -1;
    ULONGLONG requestDeadline_ = 0;
    ULONGLONG replyDeadline_ = 0;
    std::wstring report_;
};
