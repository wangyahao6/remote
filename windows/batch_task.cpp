#include "batch_task.h"

#include <array>
#include <string_view>

namespace {

HRESULT lastError() { return HRESULT_FROM_WIN32(GetLastError()); }

bool ordinaryFile(HANDLE file, bool directory) {
    BY_HANDLE_FILE_INFORMATION info{};
    return GetFileInformationByHandle(file, &info) &&
           !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
           ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) == directory;
}

bool approvedScript(HANDLE script) {
    std::array<char, 128> bytes{};
    DWORD length = 0;
    if (!ReadFile(script, bytes.data(), static_cast<DWORD>(bytes.size()), &length, nullptr)) return false;
    std::string_view contents(bytes.data(), length);
    return contents == "@echo off\nver >nul\nexit /b %errorlevel%\n" ||
           contents == "@echo off\r\nver >nul\r\nexit /b %errorlevel%\r\n";
}

}

HRESULT BatchTask::start() {
    close();
    std::wstring path(32768, L'\0');
    auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= path.size()) return E_FAIL;
    path.resize(length);
    // cmd.exe requires a local working directory. Only a fixed relative script name is used.
    if (path.size() < 4 || path[1] != L':' || path[2] != L'\\' ||
        GetDriveTypeW(path.substr(0, 3).c_str()) != DRIVE_FIXED) return E_ACCESSDENIED;
    auto folder = path.substr(0, path.find_last_of(L'\\') + 1) + L"Scripts";
    // Pin each ancestor while cmd.exe opens the verified script by relative name.
    std::vector<Handle> directories;
    for (size_t end = 3; end <= folder.size();) {
        auto component = folder.substr(0, end);
        Handle directory(CreateFileW(component.c_str(), FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        if (!directory) return lastError();
        if (!ordinaryFile(directory.get(), true)) return E_ACCESSDENIED;
        directories.push_back(std::move(directory));
        if (end == folder.size()) break;
        end = folder.find(L'\\', end + 1);
        if (end == std::wstring::npos) end = folder.size();
    }

    auto name = folder + L"\\course-status.bat";
    Handle script(CreateFileW(name.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                             FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!script) return lastError();
    if (!ordinaryFile(script.get(), false) || !approvedScript(script.get())) return E_ACCESSDENIED;

    wchar_t system[MAX_PATH]{};
    auto chars = GetSystemDirectoryW(system, MAX_PATH);
    if (!chars || chars >= MAX_PATH) return E_FAIL;
    auto shell = std::wstring(system, chars) + L"\\cmd.exe";

    Handle job(CreateJobObjectW(nullptr, nullptr));
    if (!job) return lastError();
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation,
                                  &limits, sizeof(limits))) return lastError();

    wchar_t command[] = L"cmd.exe /d /v:off /c .\\course-status.bat";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION launched{};
    if (!CreateProcessW(shell.c_str(), command, nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, folder.c_str(),
                        &startup, &launched)) return lastError();
    Handle process(launched.hProcess), thread(launched.hThread);
    if (!AssignProcessToJobObject(job.get(), process.get()) ||
        ResumeThread(thread.get()) == static_cast<DWORD>(-1)) {
        auto result = lastError();
        TerminateProcess(process.get(), ERROR_CANCELLED);
        return result;
    }
    directories_ = std::move(directories);
    script_ = std::move(script);
    job_ = std::move(job);
    process_ = std::move(process);
    deadline_ = GetTickCount64() + 30000;
    return S_OK;
}

const wchar_t* BatchTask::poll(DWORD& exitCode) {
    if (!process_) return nullptr;
    DWORD wait = WaitForSingleObject(process_.get(), 0);
    if (wait == WAIT_OBJECT_0 && GetExitCodeProcess(process_.get(), &exitCode)) return L"DONE";
    if (wait == WAIT_FAILED || wait == WAIT_OBJECT_0) {
        exitCode = static_cast<DWORD>(lastError());
        return L"FAILED";
    }
    return GetTickCount64() >= deadline_ ? L"TIMEOUT" : nullptr;
}

void BatchTask::close() {
    job_.reset();
    process_.reset();
    script_.reset();
    directories_.clear();
}
