#include "net.h"

#include <iphlpapi.h>

#include <bcrypt.h>

#include <array>
#include <thread>

namespace net {
namespace {

constexpr int readTimedOut = -2;

bool ready(SOCKET socket, bool writing, const Stop& stop, ULONGLONG until) {
    while (!stop && (!until || GetTickCount64() < until)) {
        fd_set set, errors;
        FD_ZERO(&set);
        FD_ZERO(&errors);
        FD_SET(socket, &set);
        FD_SET(socket, &errors);
        timeval wait{0, 150000};
        int count = select(0, writing ? nullptr : &set, writing ? &set : nullptr,
                           &errors, &wait);
        if (count != 0) return count > 0 && FD_ISSET(socket, &set);
    }
    return false;
}

bool nonblocking(SOCKET socket) {
    u_long enabled = 1;
    return ioctlsocket(socket, FIONBIO, &enabled) == 0;
}

}

HRESULT findLocalListener(const std::vector<unsigned short>& ports, Endpoint& endpoint) {
    DWORD size = 0;
    std::vector<DWORD> buffer;
    for (int attempt = 0; attempt < 3; ++attempt) {
        const DWORD result = GetExtendedTcpTable(buffer.empty() ? nullptr : buffer.data(), &size,
            FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0);
        if (result == ERROR_INSUFFICIENT_BUFFER) {
            buffer.resize((size + sizeof(DWORD) - 1) / sizeof(DWORD));
            size = static_cast<DWORD>(buffer.size() * sizeof(DWORD));
            continue;
        }
        if (result != NO_ERROR) return HRESULT_FROM_WIN32(result);
        const auto* table = reinterpret_cast<const MIB_TCPTABLE_OWNER_PID*>(buffer.data());
        const DWORD process = GetCurrentProcessId();
        Endpoint candidate;
        for (auto port : ports) {
            for (DWORD i = 0; i < table->dwNumEntries; ++i) {
                const auto& row = table->table[i];
                if (row.dwOwningPid != process || ntohs(static_cast<u_short>(row.dwLocalPort)) != port) {
                    continue;
                }
                if (row.dwLocalAddr == INADDR_ANY || row.dwLocalAddr == htonl(INADDR_LOOPBACK)) {
                    endpoint = {L"127.0.0.1", port};
                    return S_OK;
                }
                if (candidate.port) continue;
                IN_ADDR address{};
                address.s_addr = row.dwLocalAddr;
                wchar_t text[INET_ADDRSTRLEN]{};
                if (InetNtopW(AF_INET, &address, text, INET_ADDRSTRLEN)) candidate = {text, port};
            }
        }
        if (!candidate.port) return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
        endpoint = std::move(candidate);
        return S_OK;
    }
    return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
}

ULONGLONG deadline() { return GetTickCount64() + 15000; }

unsigned short port(const std::wstring& value) {
    unsigned long number = 0;
    for (wchar_t ch : value) {
        if (ch < L'0' || ch > L'9') return 0;
        number = number * 10 + ch - L'0';
        if (number > 65535) return 0;
    }
    return static_cast<unsigned short>(number);
}

bool validAddress(const std::wstring& address) {
    IN_ADDR parsed{};
    return InetPtonW(AF_INET, address.c_str(), &parsed) == 1;
}

bool validKey(const std::wstring& key) {
    if (key.size() != 32) return false;
    for (wchar_t ch : key) {
        if ((ch < L'0' || ch > L'9') && (ch < L'a' || ch > L'f')) return false;
    }
    return true;
}

std::wstring makeKey() {
    std::array<UCHAR, 16> random{};
    if (BCryptGenRandom(nullptr, random.data(), static_cast<ULONG>(random.size()),
                        BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) return {};
    std::wstring text;
    const wchar_t digits[] = L"0123456789abcdef";
    for (auto byte : random) {
        text += digits[byte >> 4];
        text += digits[byte & 15];
    }
    return text;
}

Socket connectTo(const std::wstring& host, unsigned short portNumber, const Stop& stop) {
    Socket result(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (!result || !nonblocking(result.get()) || stop) return Socket();
    sockaddr_in endpoint{};
    endpoint.sin_family = AF_INET;
    endpoint.sin_port = htons(portNumber);
    if (InetPtonW(AF_INET, host.c_str(), &endpoint.sin_addr) != 1) return Socket();
    if (connect(result.get(), reinterpret_cast<sockaddr*>(&endpoint), sizeof(endpoint)) != 0) {
        if (WSAGetLastError() != WSAEWOULDBLOCK || !ready(result.get(), true, stop, deadline())) {
            return Socket();
        }
        int error = 0;
        int length = sizeof(error);
        if (getsockopt(result.get(), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error),
                       &length) != 0 || error) return Socket();
    }
    BOOL keepalive = TRUE;
    setsockopt(result.get(), SOL_SOCKET, SO_KEEPALIVE, reinterpret_cast<char*>(&keepalive),
               sizeof(keepalive));
    return result;
}

Socket localListener(unsigned short& portNumber) {
    Socket listener(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
    if (!listener || !nonblocking(listener.get())) return Socket();
    sockaddr_in endpoint{};
    endpoint.sin_family = AF_INET;
    endpoint.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int length = sizeof(endpoint);
    if (bind(listener.get(), reinterpret_cast<sockaddr*>(&endpoint), length) != 0 ||
        listen(listener.get(), 1) != 0 ||
        getsockname(listener.get(), reinterpret_cast<sockaddr*>(&endpoint), &length) != 0) {
        return Socket();
    }
    portNumber = ntohs(endpoint.sin_port);
    return listener;
}

Socket acceptOne(const Socket& listener, const Stop& stop, ULONGLONG until) {
    if (!ready(listener.get(), false, stop, until)) return Socket();
    Socket accepted(accept(listener.get(), nullptr, nullptr));
    if (!accepted || !nonblocking(accepted.get())) return Socket();
    return accepted;
}

int readSome(const Socket& socket, char* data, int size, const Stop& stop, ULONGLONG until) {
    while (ready(socket.get(), false, stop, until)) {
        int count = recv(socket.get(), data, size, 0);
        if (count != SOCKET_ERROR || WSAGetLastError() != WSAEWOULDBLOCK) return count;
    }
    return !stop && until && GetTickCount64() >= until ? readTimedOut : SOCKET_ERROR;
}

bool readExact(const Socket& socket, char* data, size_t size, const Stop& stop, ULONGLONG until) {
    while (size) {
        int count = readSome(socket, data, static_cast<int>(size), stop, until);
        if (count <= 0) return false;
        data += count;
        size -= count;
    }
    return true;
}

bool sendAll(const Socket& socket, const char* data, size_t size, const Stop& stop, ULONGLONG until) {
    while (size && ready(socket.get(), true, stop, until)) {
        int count = send(socket.get(), data, static_cast<int>(size), 0);
        if (count == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK) continue;
        if (count <= 0) return false;
        data += count;
        size -= count;
    }
    return size == 0;
}

bool sendLine(const Socket& socket, const std::string& text, const Stop& stop) {
    auto line = text + '\n';
    return sendAll(socket, line.data(), line.size(), stop, deadline());
}

bool readLine(const Socket& socket, std::string& text, const Stop& stop, ULONGLONG until) {
    text.clear();
    char next;
    while (text.size() < 255 && readExact(socket, &next, 1, stop, until)) {
        if (next == '\n') return true;
        text += next;
    }
    return false;
}

void bridge(const Socket& left, const Socket& right, const Stop& stop) {
    Stop closed{false};
    auto copy = [&](const Socket& from, const Socket& to) {
        std::array<char, 32768> buffer{};
        while (!stop) {
            auto count = readSome(from, buffer.data(), static_cast<int>(buffer.size()), closed,
                                  GetTickCount64() + 200);
            if (count == readTimedOut) continue;
            if (count <= 0 || !sendAll(to, buffer.data(), count, closed, deadline())) break;
        }
        closed = true;
    };
    // Stop wakes a pending reader within one polling interval and any blocked writer
    // observes closed when the other direction exits.
    std::thread inbound([&] { copy(left, right); });
    copy(right, left);
    inbound.join();
}

}
