#include "diagnostics.h"

#include <string_view>

namespace {

constexpr auto requestMessage = L"GET1";
constexpr auto reportPrefix = std::wstring_view(L"REPORT1\n");
constexpr auto deniedMessage = L"DENIED1";
constexpr UINT limit = 400;

std::wstring snapshot() {
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    auto report = L"Remote Desktop diagnostics\r\n"
                  L"Process bitness: " + std::to_wstring(sizeof(void*) * 8) +
                  L"\r\nMonitors: " + std::to_wstring(GetSystemMetrics(SM_CMONITORS)) +
                  L"\r\nSystem uptime (seconds): " + std::to_wstring(GetTickCount64() / 1000);
    if (GlobalMemoryStatusEx(&memory)) {
        report += L"\r\nMemory load (percent): " + std::to_wstring(memory.dwMemoryLoad);
    }
    return report;
}

}

void Diagnostics::allow(long attendee) {
    if (channel_) channel_->SetAccess(attendee, CHANNEL_ACCESS_ENUM_SENDRECEIVE);
}

void Diagnostics::remove(long attendee) {
    if (requester_ == attendee) requester_ = -1;
}

void Diagnostics::receive(const DISPPARAMS& args, bool sharing) {
    if (!channel_ || args.cArgs != 3) return;
    const auto* values = args.rgvarg;
    if (values[0].vt != VT_BSTR || !values[0].bstrVal || values[1].vt != VT_I4) return;
    IUnknown* source = values[2].vt == VT_UNKNOWN ? values[2].punkVal :
                       values[2].vt == VT_DISPATCH ? values[2].pdispVal : nullptr;
    Com<IRDPSRAPIVirtualChannel> received;
    Bstr name;
    if (!source || FAILED(received.query(source)) || FAILED(received->get_Name(name.out())) ||
        !name.get() || std::wstring_view(name.get(), SysStringLen(name.get())) != channelName) return;

    UINT size = SysStringLen(values[0].bstrVal);
    if (size > limit) return;
    std::wstring_view body(values[0].bstrVal, size);
    if (sharing && body == requestMessage && values[1].lVal > 0 && pending() < 0) {
        requester_ = values[1].lVal;
        requestDeadline_ = GetTickCount64() + 45000;
    } else if (!sharing && GetTickCount64() < replyDeadline_) {
        if (body.substr(0, reportPrefix.size()) == reportPrefix) report_ = body.substr(reportPrefix.size());
        else if (body == deniedMessage) report_ = L"被控端未批准诊断请求。";
        else return;
        replyDeadline_ = 0;
    }
}

HRESULT Diagnostics::send(const wchar_t* text, long attendee) {
    if (!channel_) return CO_E_NOTINITIALIZED;
    Bstr payload(text);
    if (!payload.get()) return E_OUTOFMEMORY;
    return channel_->SendData(payload.get(), attendee, 0);
}

HRESULT Diagnostics::request() {
    if (GetTickCount64() < replyDeadline_) return HRESULT_FROM_WIN32(ERROR_BUSY);
    HRESULT result = send(requestMessage, CONST_ATTENDEE_ID_HOST);
    if (SUCCEEDED(result)) replyDeadline_ = GetTickCount64() + 50000;
    return result;
}

long Diagnostics::pending() const {
    return GetTickCount64() < requestDeadline_ ? requester_ : -1;
}

HRESULT Diagnostics::answer(bool approved) {
    long attendee = pending();
    if (attendee < 0) return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
    requester_ = -1;
    if (!approved) return send(deniedMessage, attendee);
    auto body = std::wstring(reportPrefix) + snapshot();
    return send(body.c_str(), attendee);
}

void Diagnostics::close() {
    channel_.reset();
    requester_ = -1;
    requestDeadline_ = replyDeadline_ = 0;
    report_.clear();
}
