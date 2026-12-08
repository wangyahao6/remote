namespace {

void App::onViewer(DISPID id) {
    if (id == DISPID_RDPSRAPI_EVENT_ON_VIEWER_CONNECTED) {
        connected = true;
        viewerStatus = L"桌面已连接。键鼠控制须由被控端批准。";
    } else if (id == DISPID_RDPSRAPI_EVENT_ON_VIEWER_DISCONNECTED ||
               id == DISPID_RDPSRAPI_EVENT_ON_VIEWER_CONNECTFAILED) {
        connected = false;
        viewerEnded = true;
        viewerStatus = id == DISPID_RDPSRAPI_EVENT_ON_VIEWER_CONNECTFAILED ?
                       L"Windows Viewer 无法加入桌面会话。" : L"Windows 桌面会话已断开。";
    }
}

void App::diagnose() {
    if (sharing) {
        auto attendee = sharer.diagnostics().pending();
        if (sharer.hasGranted() || attendee < 0) return;
        auto message = L"主控 #" + std::to_wstring(attendee) +
                       L" 请求诊断报告。将回传运行时长、内存负载、进程位数和显示器数量。继续？";
        bool approved = MessageBoxW(window, message.c_str(), title,
            MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) == IDYES;
        if (sharer.diagnostics().pending() != attendee || sharer.hasGranted()) return;
        auto result = sharer.diagnostics().answer(approved);
        if (FAILED(result)) MessageBoxW(window, errorText(L"诊断回传失败", result).c_str(),
                                        title, MB_ICONWARNING);
    } else if (!diagnosticReport.empty()) {
        if (copyText(diagnosticReport)) {
            diagnosticReport.clear();
            viewerStatus = L"诊断报告已复制，可粘贴到主控端使用的 AI 工具。";
        }
    } else {
        auto result = viewer.diagnostics().request();
        viewerStatus = SUCCEEDED(result) ? L"已请求诊断，请等待被控端确认。"
                                        : errorText(L"无法请求诊断", result);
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
                                     [this](DISPID id, const DISPPARAMS&) { onViewer(id); });
                opening = false;
            }
            if (FAILED(result)) {
                viewerStatus = errorText(L"无法连接 Windows Viewer", result);
                viewerEnded = true;
            }
        }
    }
    if (!sharing) {
        auto report = viewer.diagnostics().takeReport();
        if (!report.empty()) {
            diagnosticReport = std::move(report);
            viewerStatus = L"已收到诊断回复。";
        }
    }
    auto message = viewerStatus.empty() ? tunnel.status() : viewerStatus;
    if (sharing && tunnel.running()) message += L"  " + sharer.status();
    if (!tunnel.running() || viewerEnded) {
        if (connected && !viewerEnded) message = tunnel.status();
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
    case WM_CREATE: app->create(); return 0;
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
