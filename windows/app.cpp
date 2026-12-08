#include "sharer.h"
#include "profile.h"
#include "desktop_tools.h"
#include "elevation.h"
#include "tunnel.h"
#include "viewer.h"

#include <algorithm>
#include <array>

namespace {

#ifdef APP_SHARER
constexpr bool sharing = true;
#else
constexpr bool sharing = false;
#endif

enum { startId = 100, controlId, newKeyId, monitorId, rememberId, diagnosticId, mapId, elevateId, batchId };
constexpr auto windowClass = L"CourseRemoteDesktop";
constexpr auto title = sharing ? L"远程桌面 · 被控端" : L"远程桌面 · 主控端";

std::wstring text(HWND field) {
    std::array<wchar_t, 256> content{};
    GetWindowTextW(field, content.data(), static_cast<int>(content.size()));
    return content.data();
}

struct App {
    HWND remember{}, diagnostic{}, batch{};
    HMENU tools{};
    PCWSTR startupArguments = L"";
    HWND window{}, address{}, port{}, key{}, start{}, control{}, newKey{}, monitor{}, status{}, panel{};
    Tunnel tunnel;
    Sharer sharer;
    Viewer viewer;
    std::wstring viewKey, viewerStatus, controlStatus, diagnosticReport;
    ULONGLONG controlFeedbackDeadline = 0;
    bool active = false, connected = false, viewerEnded = false, opening = false;

    HWND child(const wchar_t* type, const wchar_t* label, DWORD style, int x, int y,
               int width, int height, int id = 0) {
        HWND result = CreateWindowExW(0, type, label, WS_VISIBLE | WS_CHILD | style, x, y,
            width, height, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
            GetModuleHandleW(nullptr), nullptr);
        SendMessageW(result, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),
                     TRUE);
        return result;
    }

    bool create() {
        HMENU menu = CreateMenu();
        tools = CreatePopupMenu();
        AppendMenuW(tools, MF_STRING, mapId, L"映射网络驱动器");
        if (sharing) AppendMenuW(tools, MF_STRING, elevateId, L"以管理员身份重新打开");
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(tools), L"工具");
        SetMenu(window, menu);
        child(L"STATIC", L"中转 IPv4", 0, 12, 16, 75, 22);
        address = child(L"EDIT", L"127.0.0.1", WS_BORDER | WS_TABSTOP, 88, 12, 140, 25);
        child(L"STATIC", L"端口", 0, 242, 16, 45, 22);
        port = child(L"EDIT", L"47470", WS_BORDER | WS_TABSTOP | ES_NUMBER, 289, 12, 68, 25);
        child(L"STATIC", L"会话密钥", 0, 12, 49, 75, 22);
        key = child(L"EDIT", L"", WS_BORDER | WS_TABSTOP | ES_PASSWORD | ES_AUTOHSCROLL,
                    88, 45, 270, 25);
        SendMessageW(address, EM_SETLIMITTEXT, 15, 0);
        SendMessageW(port, EM_SETLIMITTEXT, 5, 0);
        SendMessageW(key, EM_SETLIMITTEXT, 32, 0);
        remember = child(L"BUTTON", L"记住连接", WS_TABSTOP | BS_AUTOCHECKBOX,
                         370, 12, 125, 25, rememberId);
        RelayConfig saved{};
        bool remembered = true;
        ElevationTransfer transfer;
        const bool handoff = sharing && ElevationTransfer::requested(startupArguments);
        const bool loaded = handoff ? transfer.receive(startupArguments, saved, remembered)
                                    : loadProfile(sharing, saved);
        if (handoff && !loaded) return false;
        if (loaded) {
            const bool applied = SetWindowTextW(address, saved.address.c_str()) &&
                SetWindowTextW(port, std::to_wstring(saved.port).c_str()) &&
                SetWindowTextW(key, saved.key.c_str());
            if (handoff && (!applied || !remember)) return false;
            SendMessageW(remember, BM_SETCHECK, remembered ? BST_CHECKED : BST_UNCHECKED, 0);
        }
        if (sharing) {
            newKey = child(L"BUTTON", L"生成并复制密钥", WS_TABSTOP, 368, 44, 134, 27, newKeyId);
            monitor = child(L"BUTTON", L"切换显示器", WS_TABSTOP, 290, 79, 112, 27, monitorId);
        }
        start = child(L"BUTTON", sharing ? L"开始分享当前桌面" : L"连接", WS_TABSTOP,
                      12, 79, 148, 27, startId);
        control = child(L"BUTTON", sharing ? L"批准控制" : L"申请键鼠控制", WS_TABSTOP,
                        169, 79, 112, 27, controlId);
        diagnostic = child(L"BUTTON", sharing ? L"处理请求" : L"请求诊断", WS_TABSTOP,
                           sharing ? 412 : 290, 79, 100, 27, diagnosticId);
        if (!sharing) batch = child(L"BUTTON", L"运行状态批处理", WS_TABSTOP, 394, 79, 118, 27, batchId);
        status = child(L"STATIC", sharing ? L"已停止分享。" : L"尚未连接。", 0, 12, 116, 600, 37);
        if (!sharing) panel = child(L"STATIC", L"", SS_BLACKRECT | WS_CLIPCHILDREN, 12, 155, 1, 1);
        if (!SetTimer(window, 1, 150, nullptr)) return false;
        if (handoff && (!start || !status || !transfer.acknowledge())) {
            KillTimer(window, 1);
            return false;
        }
        refreshButtons();
        return true;
    }

    void show(const std::wstring& message) { SetWindowTextW(status, message.c_str()); }
    void refreshButtons() {
        EnableWindow(address, !active);
        EnableWindow(port, !active);
        EnableWindow(key, !active);
        if (newKey) EnableWindow(newKey, !active);
        if (monitor) EnableWindow(monitor, active);
        const bool canRequest = connected && viewer.diagnostics().available() && !viewer.diagnostics().waiting();
        EnableWindow(diagnostic, active && (sharing
            ? sharer.diagnostics().pending().attendee >= 0 && !sharer.hasGranted() && !sharer.unsafe()
            : canRequest || !diagnosticReport.empty()));
        if (batch) EnableWindow(batch, active && canRequest);
        if (!sharing) SetWindowTextW(diagnostic, diagnosticReport.empty() ? L"请求诊断" : L"复制诊断报告");
        EnableWindow(control, active && (sharing ? sharer.controlAvailable() : connected));
        if (sharing) {
            EnableMenuItem(tools, elevateId, MF_BYCOMMAND | (active ? MF_GRAYED : MF_ENABLED));
            SetWindowTextW(control, sharer.hasGranted() ? L"收回控制" : L"批准控制");
        }
        SetWindowTextW(start, active ? (sharing ? L"停止分享" : L"断开连接") :
                                      (sharing ? L"开始分享当前桌面" : L"连接"));
    }

    bool copyText(const std::wstring& value) {
        if (!OpenClipboard(window)) return false;
        auto size = (value.size() + 1) * sizeof(wchar_t);
        HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, size);
        bool copied = false;
        if (memory) {
            if (auto* data = GlobalLock(memory)) {
                CopyMemory(data, value.c_str(), size);
                GlobalUnlock(memory);
                copied = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory);
            }
            if (!copied) GlobalFree(memory);
        }
        CloseClipboard();
        return copied;
    }

    void makeKey() {
        auto value = net::makeKey();
        if (value.empty()) { show(L"无法生成随机密钥。"); return; }
        SetWindowTextW(key, value.c_str());
        show(copyText(value) ? L"已生成并复制密钥。请只发给本次获邀的主控。" : L"已生成密钥，复制失败。");
    }

    void diagnose();
    void requestTask(Diagnostics::Task task);

    void begin() {
        RelayConfig config{text(address), net::port(text(port)), text(key)};
        if (!net::validAddress(config.address) || !config.port || !net::validKey(config.key)) {
            show(L"请检查 IPv4、端口和密钥。密钥须为 32 位小写十六进制字符。");
            return;
        }
        if (SendMessageW(remember, BM_GETCHECK, 0, 0) == BST_CHECKED &&
            !saveProfile(sharing, config)) {
            MessageBoxW(window, L"无法保存连接，本次仍可使用。", title, MB_ICONWARNING);
        }
        if (sharing) {
            net::Endpoint endpoint;
            std::string invitation;
            HRESULT result = sharer.open(config.key, endpoint, invitation);
            if (FAILED(result)) {
                sharer.close();
                show(errorText(L"无法启动 Windows 桌面分享，请在已登录的 Windows 桌面重试", result));
                return;
            }
            tunnel.share(std::move(config), std::move(endpoint), std::move(invitation));
        } else {
            viewKey = config.key;
            tunnel.view(std::move(config));
        }
        active = true;
        refreshButtons();
    }

    void close() {
        viewer.close();
        tunnel.close();
        sharer.close();
        active = connected = viewerEnded = false;
        viewerStatus.clear();
        controlStatus.clear();
        controlFeedbackDeadline = 0;
        viewKey.clear();
        diagnosticReport.clear();
    }

    void command(int id) {
        if (opening) return;
        switch (id) {
        case startId:
            if (!active) { begin(); break; }
            close();
            show(sharing ? L"已停止分享。" : L"已断开连接。");
            refreshButtons();
            break;
        case controlId: {
            HRESULT result = sharing ? sharer.toggleControl() : viewer.requestControl();
            if (sharing) {
                if (FAILED(result)) show(errorText(L"控制操作失败", result));
            } else if (SUCCEEDED(result)) {
                controlStatus = L"已提交控制申请，请等待被控端批准。";
                controlFeedbackDeadline = GetTickCount64() + 8000;
            } else {
                controlStatus = errorText(L"无法发送控制申请", result);
                controlFeedbackDeadline = 0;
            }
            refreshButtons();
            break;
        }
        case mapId: mapSharedFolder(window); break;
        case elevateId: {
            if (!sharing || active) break;
            RelayConfig config{text(address), net::port(text(port)), text(key)};
            if (!net::validAddress(config.address) || !config.port || !net::validKey(config.key)) {
                show(L"请先填写有效的中转地址、端口和密钥，再以管理员身份打开。");
                break;
            }
            opening = true;
            bool launched = relaunchElevated(window, config, SendMessageW(remember, BM_GETCHECK, 0, 0) == BST_CHECKED);
            opening = false;
            if (launched) PostMessageW(window, WM_CLOSE, 0, 0);
            break;
        }
        case diagnosticId: diagnose(); break;
        case batchId: requestTask(Diagnostics::Task::batch); break;
        case newKeyId: makeKey(); break;
        case rememberId:
            if (SendMessageW(remember, BM_GETCHECK, 0, 0) == BST_UNCHECKED &&
                !forgetProfile(sharing)) {
                SendMessageW(remember, BM_SETCHECK, BST_CHECKED, 0);
                MessageBoxW(window, L"无法删除已保存的连接。", title, MB_ICONWARNING);
            }
            break;
        case monitorId:
            if (FAILED(sharer.nextMonitor())) {
                MessageBoxW(window, L"当前会话没有可切换的第二块显示器。", title, MB_ICONINFORMATION);
            }
            break;
        }
    }

    void onViewer(DISPID id, const DISPPARAMS& values);
    void update();
    void resize();
};

}

#include "app_window.inl"
