#pragma once

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <atomic>
#include <string>
#include <utility>
#include <vector>

namespace net {

class Socket {
public:
    explicit Socket(SOCKET value = INVALID_SOCKET) : value_(value) {}
    ~Socket() { if (*this) closesocket(value_); }
    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;
    Socket(Socket&& other) noexcept : value_(std::exchange(other.value_, INVALID_SOCKET)) {}
    Socket& operator=(Socket&& other) noexcept {
        std::swap(value_, other.value_);
        return *this;
    }
    explicit operator bool() const { return value_ != INVALID_SOCKET; }
    SOCKET get() const { return value_; }

private:
    SOCKET value_;
};

struct Endpoint {
    std::wstring address;
    unsigned short port = 0;
};

HRESULT findLocalListener(const std::vector<unsigned short>& ports, Endpoint& endpoint);

using Stop = std::atomic_bool;
constexpr size_t maxInvitation = 64 * 1024;
constexpr ULONGLONG noDeadline = 0;

ULONGLONG deadline();
unsigned short port(const std::wstring& value);
bool validAddress(const std::wstring& address);
bool validKey(const std::wstring& key);
std::wstring makeKey();
Socket connectTo(const std::wstring& host, unsigned short port, const Stop& stop);
Socket localListener(unsigned short& port);
Socket acceptOne(const Socket& listener, const Stop& stop, ULONGLONG until);
int readSome(const Socket& socket, char* data, int size, const Stop& stop, ULONGLONG until);
bool readExact(const Socket& socket, char* data, size_t size, const Stop& stop, ULONGLONG until);
bool sendAll(const Socket& socket, const char* data, size_t size, const Stop& stop, ULONGLONG until);
bool sendLine(const Socket& socket, const std::string& text, const Stop& stop);
bool readLine(const Socket& socket, std::string& text, const Stop& stop, ULONGLONG until);
void bridge(const Socket& left, const Socket& right, const Stop& stop);

}
