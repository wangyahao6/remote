#include "tunnel.h"

#include <array>
#include <mstcpip.h>

namespace {

std::string command(const char* verb, const RelayConfig& config) {
    return std::string("RDS1 ") + verb + " " + std::string(config.key.begin(), config.key.end());
}

std::wstring reason(const std::string& answer) {
    if (answer == "ERR offline") return L"未找到此密钥对应的在线被控端。";
    if (answer == "ERR busy") return L"当前会话的观看人数已达上限。";
    if (answer == "ERR key-in-use") return L"已有被控端正在使用此密钥。";
    if (answer == "ERR timeout") return L"被控端回环连接超时。";
    return L"没有收到有效的中转应答。";
}

}

void Tunnel::share(RelayConfig config, net::Endpoint endpoint, std::string invitation) {
    close();
    stop_ = false;
    running_ = true;
    report(L"正在登记中转……");
    worker_ = std::thread([this, config, endpoint, invitation] {
        while (!stop_ && registerShare(config, endpoint, invitation)) {
            report(L"中转已断开，正在等待重连。");
            for (int i = 0; i < 20 && !stop_; ++i) Sleep(100);
        }
        running_ = false;
    });
}

void Tunnel::view(RelayConfig config) {
    close();
    stop_ = false;
    running_ = true;
    report(L"正在连接中转……");
    worker_ = std::thread([this, config] {
        connectViewer(config);
        running_ = false;
    });
}

void Tunnel::close() {
    stop_ = true;
    if (worker_.joinable()) worker_.join();
    std::lock_guard<std::mutex> lock(mutex_);
    ready_ = {};
}

void Tunnel::report(const std::wstring& status) {
    std::lock_guard<std::mutex> lock(mutex_);
    status_ = status;
}

std::wstring Tunnel::status() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return status_;
}

ViewerInvitation Tunnel::takeInvitation() {
    std::lock_guard<std::mutex> lock(mutex_);
    return std::exchange(ready_, {});
}

bool Tunnel::registerShare(const RelayConfig& config, const net::Endpoint& endpoint,
                           const std::string& invitation) {
    auto relay = net::connectTo(config.address, config.port, stop_);
    std::string answer;
    if (!relay || !net::sendLine(relay, command("REGISTER", config), stop_)) {
        report(L"无法连接中转，请检查地址、端口和网络。");
        return true;
    }
    if (!net::readLine(relay, answer, stop_, net::deadline()) || answer != "OK") {
        report(reason(answer));
        return answer != "ERR key-in-use";
    }
    tcp_keepalive keepalive{1, 20000, 3000};
    DWORD bytes = 0;
    WSAIoctl(relay.get(), SIO_KEEPALIVE_VALS, &keepalive, sizeof(keepalive),
             nullptr, 0, &bytes, nullptr, nullptr);
    net::Stop attemptStop{false};
    report(L"分享已开启，等待主控连接。");
    struct Slot {
        std::thread worker;
        net::Stop active{false};
    };
    std::array<Slot, 4> slots;
    while (net::readLine(relay, answer, stop_, net::noDeadline)) {
        if (answer.size() != 37 || answer.compare(0, 5, "OPEN ") != 0) break;
        auto ticket = answer.substr(5);
        for (auto& slot : slots) {
            if (slot.active) continue;
            if (slot.worker.joinable()) slot.worker.join();
            slot.active = true;
            auto* active = &slot.active;
            slot.worker = std::thread([this, &config, &endpoint, &invitation, ticket, active, &attemptStop] {
                serveViewer(config, endpoint, invitation, ticket, attemptStop);
                *active = false;
            });
            break;
        }
    }
    attemptStop = true;
    for (auto& slot : slots) if (slot.worker.joinable()) slot.worker.join();
    return !stop_;
}

void Tunnel::serveViewer(const RelayConfig& config, const net::Endpoint& endpoint,
                         const std::string& invitation, const std::string& ticket,
                         const net::Stop& attemptStop) {
    auto local = net::connectTo(endpoint.address, endpoint.port, attemptStop);
    if (!local) return;
    auto relay = net::connectTo(config.address, config.port, attemptStop);
    std::string answer;
    if (!relay || !net::sendLine(relay, command("ATTACH", config) + " " + ticket, attemptStop) ||
        !net::readLine(relay, answer, attemptStop, net::deadline()) || answer != "OK") return;
    auto size = htonl(static_cast<u_long>(invitation.size()));
    auto until = net::deadline();
    if (net::sendAll(relay, reinterpret_cast<const char*>(&size), sizeof(size), attemptStop, until) &&
        net::sendAll(relay, invitation.data(), invitation.size(), attemptStop, until)) {
        net::bridge(relay, local, attemptStop);
    }
}

void Tunnel::connectViewer(const RelayConfig& config) {
    auto relay = net::connectTo(config.address, config.port, stop_);
    std::string answer;
    if (!relay || !net::sendLine(relay, command("CONNECT", config), stop_)) {
        report(L"无法连接中转，请检查地址、端口和网络。");
        return;
    }
    if (!net::readLine(relay, answer, stop_, net::deadline()) || answer != "OK") {
        report(reason(answer));
        return;
    }

    auto until = net::deadline();
    u_long size = 0;
    if (!net::readExact(relay, reinterpret_cast<char*>(&size), sizeof(size), stop_, until) ||
        (size = ntohl(size)) == 0 || size > net::maxInvitation) {
        report(L"未收到有效的桌面分享邀请。");
        return;
    }
    ViewerInvitation invitation;
    invitation.xml.resize(size);
    if (!net::readExact(relay, invitation.xml.data(), size, stop_, until)) {
        report(L"读取桌面分享邀请超时。");
        return;
    }
    auto listener = net::localListener(invitation.localPort);
    if (!listener) {
        report(L"无法启动主控回环监听。");
        return;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ready_ = std::move(invitation);
    }
    auto local = net::acceptOne(listener, stop_, net::deadline());
    if (!local) {
        report(L"Viewer 未连接回环端口。");
        return;
    }
    listener = net::Socket();
    report(L"隧道已建立，等待桌面会话。");
    net::bridge(relay, local, stop_);
    report(L"会话已断开。");
}
