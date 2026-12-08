#include "desktop_tools.h"
#include "com.h"
#include "elevation.h"

#include <shellapi.h>
#include <winnetwk.h>

void mapSharedFolder(HWND owner) {
    const DWORD result = WNetConnectionDialog(owner, RESOURCETYPE_DISK);
    if (result == NO_ERROR || result == static_cast<DWORD>(-1) || result == ERROR_CANCELLED) return;
    MessageBoxW(owner, errorText(L"无法打开 Windows 网络驱动器映射", HRESULT_FROM_WIN32(result)).c_str(),
                L"映射共享文件夹", MB_ICONWARNING);
}

bool relaunchElevated(HWND owner, const RelayConfig& config, bool remember) {
    std::wstring image(32768, L'\0');
    DWORD length = GetModuleFileNameW(nullptr, image.data(), static_cast<DWORD>(image.size()));
    if (!length || length >= image.size()) {
        MessageBoxW(owner, L"无法获取被控端程序路径。", L"管理员启动", MB_ICONWARNING);
        return false;
    }
    auto token = net::makeKey();
    Handle pipe = token.empty() ? Handle() : ElevationTransfer::create(token);
    if (!pipe) {
        MessageBoxW(owner, L"无法建立提权配置通道。", L"管理员启动", MB_ICONWARNING);
        return false;
    }
    auto parameters = L"--elevated-config " + token + L" " + std::to_wstring(GetCurrentProcessId());
    SHELLEXECUTEINFOW launch{};
    launch.cbSize = sizeof(launch);
    launch.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    launch.hwnd = owner;
    launch.lpVerb = L"runas";
    launch.lpFile = image.c_str();
    launch.lpParameters = parameters.c_str();
    launch.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&launch)) {
        Handle child(launch.hProcess);
        if (child && ElevationTransfer::deliver(pipe.get(), child.get(), config, remember)) return true;
        MessageBoxW(owner, L"管理员进程未确认收到配置，原窗口仍可使用。", L"管理员启动", MB_ICONWARNING);
        return false;
    }
    DWORD error = GetLastError();
    if (error != ERROR_CANCELLED) {
        MessageBoxW(owner, errorText(L"管理员启动失败", HRESULT_FROM_WIN32(error)).c_str(),
                    L"管理员启动", MB_ICONWARNING);
    }
    return false;
}
