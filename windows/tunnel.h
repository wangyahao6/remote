#pragma once

#include "net.h"

#include <mutex>
#include <thread>

struct RelayConfig {
    std::wstring address;
    unsigned short port;
    std::wstring key;
};

struct ViewerInvitation {
    unsigned short localPort = 0;
    std::string xml;
};

class Tunnel {
public:
    ~Tunnel() { close(); }
    void share(RelayConfig config, net::Endpoint endpoint, std::string invitation);
    void view(RelayConfig config);
    void close();
    bool running() const { return running_; }
    std::wstring status() const;
    ViewerInvitation takeInvitation();

private:
    void report(const std::wstring& status);
    bool registerShare(const RelayConfig& config, const net::Endpoint& endpoint, const std::string& invitation);
    void connectViewer(const RelayConfig& config);
    void serveViewer(const RelayConfig& config, const net::Endpoint& endpoint, const std::string& invitation,
                     const std::string& ticket, const net::Stop& attemptStop);
    net::Stop stop_{false};
    net::Stop running_{false};
    std::thread worker_;
    mutable std::mutex mutex_;
    std::wstring status_;
    ViewerInvitation ready_;
};
