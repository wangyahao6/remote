#include "diagnostics.h"

#include <limits>

namespace {

constexpr UINT maxChars = 400;
constexpr auto version = std::wstring_view(L"D2 ");

std::wstring message(std::wstring_view type, unsigned long long id, const std::wstring& payload = {}) {
    auto text = std::wstring(version) + std::wstring(type) + L" " + std::to_wstring(id);
    if (!payload.empty()) text += L" " + payload;
    return text;
}

bool parseNumber(std::wstring_view text, unsigned long long& number) {
    number = 0;
    if (text.empty() || text.size() > 20) return false;
    for (wchar_t digit : text) {
        if (digit < L'0' || digit > L'9' ||
            number > (std::numeric_limits<unsigned long long>::max() - (digit - L'0')) / 10) return false;
        number = number * 10 + digit - L'0';
    }
    return true;
}

std::wstring_view takeWord(std::wstring_view& text) {
    auto end = text.find(L' ');
    auto word = text.substr(0, end);
    text.remove_prefix(end == std::wstring_view::npos ? text.size() : end + 1);
    return word;
}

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
    if (type == L"GRANTED") return L"最近一次反馈：被控端已授权键鼠控制。";
    if (type == L"VIEW") return L"最近一次反馈：当前仅可观看。";
    if (type == L"ERROR") return L"被控端未能更改控制权，请向被控端确认当前权限。";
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

void Diagnostics::remove(long attendee) {
    attendees_.erase(attendee);
    if (incoming_.attendee != attendee) return;
    incoming_ = {};
    batch_.close();
    requestDeadline_ = 0;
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
    const auto protocol = takeWord(body);
    if (!sharing && protocol == L"C2") {
        setControlNotice(body);
        return;
    }
    if (protocol != L"D2") return;

    auto type = takeWord(body);
    unsigned long long id = 0;
    if (!parseNumber(takeWord(body), id) || !id) return;
    if (sharing) {
        if (body.empty()) receiveRequest(type, id, from);
    } else {
        receiveReply(type, id, body);
    }
}

void Diagnostics::setControlNotice(std::wstring_view state) {
    if (const auto* notice = controlText(state); *notice) {
        controlNotice_ = notice;
        controlPending_ = state == L"PENDING";
    }
}

void Diagnostics::receiveControlResponse(const DISPPARAMS& args) {
    if (args.cArgs != 3 || args.cNamedArgs || !args.rgvarg ||
        args.rgvarg[0].vt != VT_I4 || args.rgvarg[1].vt != VT_I4) return;
    const HRESULT reason = args.rgvarg[0].lVal;
    const long level = args.rgvarg[1].lVal;
    if (reason == E_PENDING) setControlNotice(L"PENDING");
    else if (reason == HRESULT_FROM_WIN32(ERROR_BUSY)) setControlNotice(L"BUSY");
    else if (FAILED(reason)) setControlNotice(L"ERROR");
    else if (level == CTRL_LEVEL_INTERACTIVE) setControlNotice(L"GRANTED");
    else if (level == CTRL_LEVEL_VIEW) setControlNotice(L"VIEW");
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

void Diagnostics::receiveRequest(std::wstring_view type, unsigned long long id, long from) {
    tick();
    auto entry = attendees_.find(from);
    if (entry == attendees_.end()) return;
    if (incoming_.attendee == from && incoming_.id == id) return; // Original request still owns this ID.
    if (id <= entry->second) {
        send(message(L"STALE", id), from);
        return;
    }
    entry->second = id;
    if (type != L"GET" && type != L"COURSE_STATUS") {
        send(message(L"INVALID", id), from);
    } else if (incoming_.attendee >= 0) {
        send(message(L"BUSY", id), from);
    } else {
        incoming_ = {from, id, type == L"GET" ? Task::report : Task::batch};
        requestDeadline_ = GetTickCount64() + 45000;
    }
}

HRESULT Diagnostics::request(Task task) {
    if (waiting()) return HRESULT_FROM_WIN32(ERROR_BUSY);
    outgoing_ = task;
    const auto id = ++requestId_;
    replyDeadline_ = GetTickCount64() + 80000;
    HRESULT result = send(message(task == Task::report ? L"GET" : L"COURSE_STATUS", id),
                          CONST_ATTENDEE_ID_HOST);
    if (FAILED(result)) replyDeadline_ = 0;
    return result;
}

void Diagnostics::receiveReply(std::wstring_view type, unsigned long long id, std::wstring_view payload) {
    if (!waiting() || id != requestId_ || GetTickCount64() >= replyDeadline_) return;
    unsigned long long code = 0;
    if (type == L"REPORT" && outgoing_ == Task::report && !payload.empty()) {
        report_ = payload;
        notice_ = L"已收到诊断报告。";
    } else if ((type == L"DONE" || type == L"FAILED") && outgoing_ == Task::batch &&
               parseNumber(payload, code) && code <= MAXDWORD) {
        notice_ = (type == L"DONE" ? L"批处理已结束，退出码 " : L"批处理执行失败，错误码 ") +
                  std::to_wstring(code) + L"。";
    } else if (!payload.empty()) {
        return;
    } else if (type == L"BUSY") notice_ = L"被控端正在处理另一项请求。";
    else if (type == L"DENIED") notice_ = L"被控端未批准请求。";
    else if (type == L"TIMEOUT") notice_ = L"被控端等待批准或执行批处理超时。";
    else if (type == L"STALE" || type == L"INVALID") notice_ = L"被控端拒绝了失效或未知的请求。";
    else return;
    replyDeadline_ = 0;
}

Diagnostics::Pending Diagnostics::pending() const {
    return !batch_.running() && GetTickCount64() < requestDeadline_ ? incoming_ : Pending{};
}

HRESULT Diagnostics::complete(const wchar_t* type, const std::wstring& payload) {
    Pending finished = std::exchange(incoming_, {});
    requestDeadline_ = 0;
    batch_.close();
    return send(message(type, finished.id, payload), finished.attendee);
}

HRESULT Diagnostics::answer(Pending expected, bool approved) {
    auto current = pending();
    if (current.attendee < 0 || current.attendee != expected.attendee || current.id != expected.id) {
        return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
    }
    if (!approved) return complete(L"DENIED");
    if (current.task == Task::report) return complete(L"REPORT", snapshot());
    HRESULT result = batch_.start();
    if (FAILED(result)) {
        logFailure(L"白名单批处理启动失败", result);
        complete(L"FAILED", std::to_wstring(static_cast<DWORD>(result)));
    }
    return result;
}

void Diagnostics::tick() {
    const auto now = GetTickCount64();
    if (replyDeadline_ && now >= replyDeadline_) {
        replyDeadline_ = 0;
        notice_ = L"等待被控端响应超时。";
    }
    if (incoming_.attendee < 0) return;
    if (batch_.running()) {
        DWORD code = 0;
        if (auto* result = batch_.poll(code)) {
            complete(result, std::wstring_view(result) == L"TIMEOUT" ? std::wstring() : std::to_wstring(code));
        }
    } else if (now >= requestDeadline_) complete(L"TIMEOUT");
}

void Diagnostics::close() {
    batch_.close();
    channel_.reset();
    attendees_.clear();
    incoming_ = {};
    requestDeadline_ = replyDeadline_ = 0;
    requestId_ = 0;
    report_.clear();
    notice_.clear();
    controlNotice_.clear();
    controlPending_ = false;
    error_.clear();
}
