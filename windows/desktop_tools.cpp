#include "desktop_tools.h"
#include "com.h"

#include <shellapi.h>
#include <winnetwk.h>

void mapSharedFolder(HWND owner) {
    const DWORD result = WNetConnectionDialog(owner, RESOURCETYPE_DISK);
    if (result == NO_ERROR || result == static_cast<DWORD>(-1) || result == ERROR_CANCELLED) return;
    MessageBoxW(owner, errorText(L"无法打开 Windows 网络驱动器映射", HRESULT_FROM_WIN32(result)).c_str(),
                L"映射共享文件夹", MB_ICONWARNING);
}

bool relaunchElevated(HWND owner) {
    std::wstring image(32768, L'\0');
    DWORD length = GetModuleFileNameW(nullptr, image.data(), static_cast<DWORD>(image.size()));
    if (!length || length >= image.size()) {
        MessageBoxW(owner, L"无法获取被控端程序路径。", L"管理员启动", MB_ICONWARNING);
        return false;
    }
    SHELLEXECUTEINFOW launch{};
    launch.cbSize = sizeof(launch);
    launch.fMask = SEE_MASK_FLAG_NO_UI;
    launch.hwnd = owner;
    launch.lpVerb = L"runas";
    launch.lpFile = image.c_str();
    launch.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&launch)) return true;
    DWORD error = GetLastError();
    if (error != ERROR_CANCELLED) {
        MessageBoxW(owner, errorText(L"管理员启动失败", HRESULT_FROM_WIN32(error)).c_str(),
                    L"管理员启动", MB_ICONWARNING);
    }
    return false;
}
