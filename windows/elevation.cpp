#include "elevation.h"

#include <sddl.h>
#include <algorithm>
#include <cwchar>
#include <string_view>

namespace {

constexpr auto prefix = std::wstring_view(L"--elevated-config ");
constexpr DWORD windowMs = 5000;
constexpr char receivedConfig = 'K';
constexpr char confirmed = 'C';
constexpr char ready = 'R';

struct Payload {
    wchar_t address[16]{};
    wchar_t key[33]{};
    unsigned short port{};
    unsigned short remember{};
    ~Payload() { SecureZeroMemory(key, sizeof(key)); }
};

std::wstring pipeName(const std::wstring& token) {
    return LR"(\\.\pipe\CourseRemoteDesktop-)" + token;
}

bool readMessage(HANDLE pipe, void* data, DWORD size, ULONGLONG until) {
    do {
        DWORD read = 0;
        if (ReadFile(pipe, data, size, &read, nullptr)) return read == size;
        if (GetLastError() != ERROR_NO_DATA) return false;
        Sleep(20);
    } while (GetTickCount64() < until);
    return false;
}

bool writeMessage(HANDLE pipe, const void* data, DWORD size) {
    DWORD written = 0;
    return WriteFile(pipe, data, size, &written, nullptr) && written == size;
}

}

Handle ElevationTransfer::create(const std::wstring& token) {
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:P(A;;GA;;;OW)(A;;GA;;;BA)(A;;GA;;;SY)", SDDL_REVISION_1, &descriptor, nullptr)) return Handle();
    SECURITY_ATTRIBUTES security{sizeof(security), descriptor, FALSE};
    Handle pipe(CreateNamedPipeW(pipeName(token).c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_NOWAIT | PIPE_REJECT_REMOTE_CLIENTS,
        1, 256, 256, 0, &security));
    LocalFree(descriptor);
    return pipe;
}

bool ElevationTransfer::deliver(HANDLE pipe, HANDLE child, const RelayConfig& config, bool remember) {
    const DWORD expectedPid = GetProcessId(child);
    const auto until = GetTickCount64() + windowMs;
    if (!expectedPid) return false;
    while (GetTickCount64() < until && WaitForSingleObject(child, 0) == WAIT_TIMEOUT) {
        if (ConnectNamedPipe(pipe, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED) {
            ULONG clientPid = 0;
            if (!GetNamedPipeClientProcessId(pipe, &clientPid) || clientPid != expectedPid) {
                DisconnectNamedPipe(pipe);
                continue;
            }
            Payload payload;
            std::copy(config.address.begin(), config.address.end(), payload.address);
            std::copy(config.key.begin(), config.key.end(), payload.key);
            payload.port = config.port;
            payload.remember = remember;
            char ack = 0;
            return writeMessage(pipe, &payload, sizeof(payload)) &&
                   readMessage(pipe, &ack, sizeof(ack), until) && ack == receivedConfig &&
                   writeMessage(pipe, &confirmed, sizeof(confirmed)) &&
                   readMessage(pipe, &ack, sizeof(ack), until) && ack == ready;
        }
        DWORD error = GetLastError();
        if (error == ERROR_NO_DATA) DisconnectNamedPipe(pipe);
        else if (error != ERROR_PIPE_LISTENING) return false;
        Sleep(20);
    }
    return false;
}

bool ElevationTransfer::requested(PCWSTR arguments) {
    const std::wstring_view input(arguments);
    return input == prefix.substr(0, prefix.size() - 1) || input.substr(0, prefix.size()) == prefix;
}

bool ElevationTransfer::receive(PCWSTR arguments, RelayConfig& config, bool& remember) {
    std::wstring_view input(arguments);
    if (input.substr(0, prefix.size()) != prefix) return false;
    input.remove_prefix(prefix.size());
    if (input.size() < 34 || input[32] != L' ') return false;
    std::wstring token(input.substr(0, 32));
    if (!net::validKey(token)) return false;
    std::wstring pid(input.substr(33));
    if (pid.empty() || pid.size() > 10 || pid.find_first_not_of(L"0123456789") != std::wstring::npos) {
        return false;
    }
    auto expectedPid = wcstoull(pid.c_str(), nullptr, 10);
    if (!expectedPid || expectedPid > MAXDWORD) return false;

    Handle pipe(CreateFileW(pipeName(token).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                             OPEN_EXISTING, SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr));
    ULONG serverPid = 0;
    DWORD mode = PIPE_READMODE_MESSAGE | PIPE_NOWAIT;
    if (!pipe || !GetNamedPipeServerProcessId(pipe.get(), &serverPid) || serverPid != expectedPid ||
        !SetNamedPipeHandleState(pipe.get(), &mode, nullptr, nullptr)) return false;

    Payload payload;
    if (!readMessage(pipe.get(), &payload, sizeof(payload), GetTickCount64() + windowMs) ||
        payload.address[15] || payload.key[32] || payload.remember > 1 ||
        !net::validAddress(payload.address) || !net::validKey(payload.key) || !payload.port) return false;
    config = {payload.address, payload.port, payload.key};
    remember = payload.remember != 0;
    pipe_ = std::move(pipe);
    return true;
}

bool ElevationTransfer::acknowledge() {
    char confirmation = 0;
    return pipe_ && writeMessage(pipe_.get(), &receivedConfig, sizeof(receivedConfig)) &&
           readMessage(pipe_.get(), &confirmation, sizeof(confirmation), GetTickCount64() + windowMs) &&
           confirmation == confirmed && writeMessage(pipe_.get(), &ready, sizeof(ready));
}
