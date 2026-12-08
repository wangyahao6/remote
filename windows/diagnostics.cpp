#include "diagnostics.h"

#include <string_view>

namespace {

constexpr auto requestMessage = L"GET1";
constexpr auto reportPrefix = std::wstring_view(L"REPORT1\n");
constexpr auto deniedMessage = L"DENIED1";
constexpr UINT maxChars = 400;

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

const wchar_t* controlText(std::wstring_view type) {
    if (type == L"BUSY") return L"被控端已有控制者或待处理申请，本次控制申请被拒绝。";
    if (type == L"PENDING") return L"控制申请正在等待被控端批准。";
    if (type == L"GRANTED") return L"被控端已授权键鼠控制。";
    if (type == L"VIEW") return L"当前仅可观看，被控端已收回控制权。";
    if (type == L"ERROR") return L"被控端无法授予控制权。";
    return L"";
}

}

void Diagnostics::logFailure(const wchar_t* action, HRESULT result) {
    error_ = errorText(action, result);
    OutputDebugStringW((error_ + L"\n").c_str());
}

HRESULT Diagnostics::allow(long attendee) {
    if (!channel_) return CO_E_NOTINITIALIZED;
    HRESULT result = channel_->SetAccess(attendee, CHANNEL_ACCESS_ENUM_SENDRECEIVE);
    if (SUCCEEDED(result)) attendees_.emplace(attendee, 0);
    else logFailure(L"无法授权虚拟通道", result);
    return result;
}

(long attendee) {
    if (channel_) channel_->SetAccess(attendee, CHANNEL_ACCESS_ENUM_SENDRECEIVE);
}

void Diagnostics::remove(long attendee) {
    attendees_.erase(attendee);
    if (requester_ == attendee) requester_ = -1;
}

void Diagnostics::receive(const DISPPARAMS& args, bool sharing) {
    if (!channel_ || args.cArgs != 3 || args.cNamedArgs || !args.rgvarg) return;
    const auto* values = args.rgvarg;
    if (values[0].vt != VT_BSTR || !values[0].bstrVal || values[1].vt != VT_I4) return;
    long from = values[1].lVal;
    if (sharing ? !attendees_.count(from) : from != CONST_ATTENDEE_ID_HOST) return;
    IUnknown* source = values[2].vt == VT_UNKNOWN ? values[2].punkVal :
                       values[2].vt == VT_DISPATCH ? values[2].pdispVal : nullptr;
    Com<IUnknown> actual, expected;
    if (!source || FAILED(actual.query(source)) || FAILED(expected.query(channel_.get())) ||
        actual.get() != expected.get()) return;

    BSTR data = values[0].bstrVal;
    UINT size = SysStringLen(data);
    if (!size || size > maxChars || SysStringByteLen(data) != size * sizeof(wchar_t)) return;
    std::wstring_view body(data, size);
    if (body.find(L'\0') != std::wstring_view::npos) return;
    if (!sharing && body.substr(0, 3) == L"C2 ") {
        if (const auto* notice = controlText(body.substr(3)); *notice) controlNotice_ = notice;
        return;
    }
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

HRESULT Diagnostics::send(const std::wstring& text, long attendee) {
    if (!channel_) return CO_E_NOTINITIALIZED;
    if (text.empty() || text.size() > maxChars) return E_INVALIDARG;
    Bstr payload(text.c_str());
    HRESULT result = payload.get() ? channel_->SendData(payload.get(), attendee, 0) : E_OUTOFMEMORY;
    if (FAILED(result)) logFailure(L"虚拟通道发送失败", result);
    return result;
}

HRESULT Diagnostics::control(long attendee, const wchar_t* status) {
    if (!attendees_.count(attendee)) return CO_E_NOTINITIALIZED;
    return send(std::wstring(L"C2 ") + status, attendee);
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
    attendees_.clear();
    requester_ = -1;
    requestDeadline_ = replyDeadline_ = 0;
    report_.clear();
    controlNotice_.clear();
    error_.clear();
}
