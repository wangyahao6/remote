namespace {

void App::onViewer(DISPID id, const DISPPARAMS& values) {
    if (id == DISPID_RDPSRAPI_EVENT_ON_VIEWER_CONNECTED) {
        connected = true;
        viewerStatus = L"桌面已连接。键鼠控制须由被控端批准。";
        if (!viewer.diagnostics().available()) viewerStatus += L"  " + viewer.diagnostics().error();
    } else if (id == DISPID_RDPSRAPI_EVENT_ON_CTRLLEVEL_CHANGE_RESPONSE) {
        viewer.diagnostics().receiveControlResponse(values);
    } else if (id == DISPID_RDPSRAPI_EVENT_ON_VIEWER_DISCONNECTED ||
               id == DISPID_RDPSRAPI_EVENT_ON_VIEWER_CONNECTFAILED) {
        connected = false;
        viewerEnded = true;
        viewerStatus = id == DISPID_RDPSRAPI_EVENT_ON_VIEWER_CONNECTFAILED ?
                       L"Windows Viewer 无法加入桌面会话。" : L"Windows 桌面会话已断开。";
    }
}

void App::requestTask(Diagnostics::Task task) {
    auto result = viewer.diagnostics().request(task);
    viewerStatus = SUCCEEDED(result) ? L"已提交请求，请等待被控端确认。"
                                    : errorText(L"无法发送请求", result);
    refreshButtons();
}

void App::diagnose() {
    if (sharing) {
        auto pending = sharer.diagnostics().pending();
        if (sharer.hasGranted() || sharer.unsafe() || pending.attendee < 0) return;
        auto message = L"主控 #" + std::to_wstring(pending.attendee) +
            (pending.task == Diagnostics::Task::batch
                ? L" 请求运行白名单脚本 course-status.bat。将回传运行状态和退出码。是否批准？"
                : L" 请求回传运行时长、内存负载、进程位数和显示器数量。是否批准？");
        opening = true;
        bool approved = MessageBoxW(window, message.c_str(), title,
            MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) == IDYES;
        opening = false;
        if (!tunnel.running() || sharer.hasGranted() || sharer.unsafe()) return;
        auto result = sharer.diagnostics().answer(pending, approved);
        if (FAILED(result)) MessageBoxW(window, errorText(L"无法完成请求", result).c_str(),
                                        title, MB_ICONWARNING);
    } else if (!diagnosticReport.empty()) {
        if (copyText(diagnosticReport)) {
            diagnosticReport.clear();
            viewerStatus = L"诊断报告已复制，可粘贴到主控端使用的 AI 工具。";
        }
    } else {
        requestTask(Diagnostics::Task::report);
    }
    refreshButtons();
}

void App::update() {
    if (!active || opening) return;
    if (!sharing) {
        auto invitation = tunnel.takeInvitation();
        if (invitation.localPort && tunnel.running()) {
            std::wstring xml;
            HRESULT result = rewriteInvitation(fromUtf8(invitation.xml), invitation.localPort, xml);
            if (SUCCEEDED(result)) {
                opening = true;
                result = viewer.open(panel, xml, viewKey,
                                     [this](DISPID id, const DISPPARAMS& values) { onViewer(id, values); });
                opening = false;
            }
            if (FAILED(result)) {
                viewerStatus = errorText(L"无法连接 Windows Viewer", result);
                viewerEnded = true;
            }
        }
    }
    if (sharing && sharer.unsafe()) {
        auto message = sharer.status();
        close();
        show(std::wstring(L"安全限制失败，已停止分享。 ") + message);
        refreshButtons();
        return;
    }
    auto& channel = sharing ? sharer.diagnostics() : viewer.diagnostics();
    channel.tick();
    if (!sharing) {
        auto notice = channel.takeControlNotice();
        if (!notice.empty()) {
            controlStatus = std::move(notice);
            controlFeedbackDeadline = channel.controlPending() ? GetTickCount64() + 45000 : 0;
        } else if (controlFeedbackDeadline && GetTickCount64() >= controlFeedbackDeadline) {
            controlStatus = L"尚未收到控制结果，请向被控端确认当前权限。";
            controlFeedbackDeadline = 0;
        }
        notice = channel.takeNotice();
        if (!notice.empty() && !viewerEnded) viewerStatus = std::move(notice);
        auto report = viewer.diagnostics().takeReport();
        if (!report.empty()) {
            diagnosticReport = std::move(report);

        }
    }
    auto message = viewerStatus.empty() ? tunnel.status() : viewerStatus;
    if (sharing && tunnel.running()) message += L"  " + sharer.status();
    if (!sharing && connected && !controlStatus.empty()) message += L"  " + controlStatus;
    if (!tunnel.running() || viewerEnded) {
        if (connected && !viewerEnded) message = tunnel.status();
        if (!sharing && channel.waiting()) message += L" 连接已断开，未收到请求结果。";
        close();
    }
    show(message);
    refreshButtons();
}

void App::resize() {
    RECT client{};
    GetClientRect(window, &client);
    int width = std::max(1L, client.right - 24);
    if (status) MoveWindow(status, 12, 116, width, 37, TRUE);
    if (panel) {
        MoveWindow(panel, 12, 155, width, std::max(1L, client.bottom - 167), TRUE);
        viewer.resize();
    }
}

LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* app = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        app = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        app->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    if (!app) return DefWindowProcW(window, message, wParam, lParam);
    switch (message) {
    case WM_CREATE: return app->create() ? 0 : -1;
    case WM_SIZE: app->resize(); return 0;
    case WM_COMMAND: if (HIWORD(wParam) == BN_CLICKED) app->command(LOWORD(wParam)); return 0;
    case WM_TIMER: app->update(); return 0;
    case WM_CLOSE:
        if (!app->opening) {
            KillTimer(window, 1);
            app->close();
            DestroyWindow(window);
        }
        return 0;
    case WM_GETMINMAXINFO: {
        auto* sizes = reinterpret_cast<MINMAXINFO*>(lParam);
        sizes->ptMinTrackSize = {530, sharing ? 215 : 300};
        return 0;
    }
    case WM_DESTROY: PostQuitMessage(0); return 0;
    default: return DefWindowProcW(window, message, wParam, lParam);
    }
}

}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR arguments, int show) {
    WSADATA data{};
    HRESULT oleResult = OleInitialize(nullptr);
    if (FAILED(oleResult)) {
        MessageBoxW(nullptr, errorText(L"无法初始化 OLE", oleResult).c_str(), title, MB_ICONERROR);
        return 1;
    }
    if (WSAStartup(MAKEWORD(2, 2), &data)) {
        MessageBoxW(nullptr, L"无法初始化 Winsock。", title, MB_ICONERROR);
        OleUninitialize();
        return 1;
    }
    int result = 1;
    {
        App app;
        app.startupArguments = arguments;
        WNDCLASSW cls{};
        cls.lpfnWndProc = windowProc;
        cls.hInstance = instance;
        cls.lpszClassName = windowClass;
        cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        cls.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        HWND window = RegisterClassW(&cls) ?
            CreateWindowW(windowClass, title, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                          CW_USEDEFAULT, CW_USEDEFAULT, sharing ? 560 : 900, sharing ? 235 : 670,
                          nullptr, nullptr, instance, &app) : nullptr;
        if (window) {
            ShowWindow(window, show);
            MSG msg{};
            while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
                if (app.viewer.translate(msg)) continue;
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            result = 0;
        }
    }
    WSACleanup();
    OleUninitialize();
    return result;
}
