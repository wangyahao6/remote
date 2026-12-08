#pragma once

#include "events.h"
#include "batch_task.h"

#include <map>
#include <string_view>

class Diagnostics {
public:
    enum class Task { report, batch };
    struct Pending {
        long attendee = -1;
        unsigned long long id = 0;
        Task task = Task::report;
    };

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
    HRESULT request(Task task);
    Pending pendingRequest() const;
    long pending() const { return pendingRequest().attendee; }
    HRESULT request() { return request(Task::report); }
    HRESULT answer(bool approved) { return answer(pendingRequest(), approved); }
    HRESULT answer(Pending expected, bool approved);
    void tick();
    HRESULT control(long attendee, const wchar_t* status);
    std::wstring takeReport() { return std::exchange(report_, {}); }
    std::wstring takeNotice() { return std::exchange(notice_, {}); }
    std::wstring takeControlNotice() { return std::exchange(controlNotice_, {}); }
    void close();

private:
    HRESULT send(const std::wstring& text, long attendee);
    HRESULT complete(const wchar_t* type, const std::wstring& payload = {});
    void receiveRequest(std::wstring_view type, unsigned long long id, long from);
    void receiveReply(std::wstring_view type, unsigned long long id, std::wstring_view payload);
    void logFailure(const wchar_t* action, HRESULT result);

    Com<IRDPSRAPIVirtualChannel> channel_;
    std::map<long, unsigned long long> attendees_;
    Pending incoming_;
    BatchTask batch_;
    ULONGLONG requestDeadline_ = 0;
    ULONGLONG replyDeadline_ = 0;
    unsigned long long requestId_ = 0;
    Task outgoing_ = Task::report;
    std::wstring report_, notice_, controlNotice_, error_;
};
