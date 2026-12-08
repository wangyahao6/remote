#include "com.h"

#include <ole2.h>
#include "tunnel.h"

#include <array>
#include <iostream>

#include <rdpencomapi.h>

namespace {

const char sample[] =
    "<E><A KH=\"abc\" KH2=\"def\" ID=\"test\"/><C><T ID=\"1\" SID=\"0\">"
    "<L P=\"7788\" N=\"192.0.2.10\"/><L N=\"example.invalid\" P=\"7788\"/>"
    "</T></C></E>";

bool primitives() {
    std::wstring xml = fromUtf8(sample), rewritten;
    unsigned short port = 0;
    auto listener = net::localListener(port);
    net::Endpoint endpoint;
    auto advertised = xml;
    advertised.insert(advertised.find(L"</T>"), L"<L N=\"example.invalid\" P=\"" +
                      std::to_wstring(port) + L"\"/>");
    if (!listener || FAILED(invitationEndpoint(advertised, endpoint)) ||
        endpoint.address != L"127.0.0.1" || endpoint.port != port ||
        FAILED(rewriteInvitation(xml, 49152, rewritten)) ||
        rewritten.find(L"N=\"127.0.0.1\"") == std::wstring::npos ||
        rewritten.find(L"P=\"49152\"") == std::wstring::npos ||
        rewritten.find(L"192.0.2.10") != std::wstring::npos ||
        rewritten.find(L"example.invalid") != std::wstring::npos ||
        rewritten.find(L"KH=\"abc\"") == std::wstring::npos ||
        SUCCEEDED(invitationEndpoint(L"<!DOCTYPE E><E/>", endpoint))) return false;
    Com<IRDPSRAPIViewer> viewer;
    HRESULT result = viewer.create(__uuidof(RDPViewer));
    if (FAILED(result)) std::wcout << errorText(L"Viewer COM activation failed", result) << L'\n';
    return SUCCEEDED(result);
}

bool checkData(const net::Socket& sender, const net::Socket& receiver,
               const std::string& sent, const net::Stop& stop) {
    std::string received(sent.size(), '\0');
    auto until = net::deadline();
    bool written = false;
    std::thread write([&] { written = net::sendAll(sender, sent.data(), sent.size(), stop, until); });
    bool read = net::readExact(receiver, received.data(), received.size(), stop, until);
    write.join();
    return written && read && received == sent;
}

bool transport(const std::wstring& address, unsigned short port) {
    RelayConfig config{address, port, net::makeKey()};
    net::Stop stop{false};
    unsigned short mockPort = 0;
    auto mock = net::localListener(mockPort);
    if (!mock || !net::validKey(config.key)) return false;
    Tunnel sharer;
    sharer.share(config, {L"127.0.0.1", mockPort}, sample);
    auto until = GetTickCount64() + 5000;
    while (sharer.running() && sharer.status() != L"分享已开启，等待主控连接。" &&
           GetTickCount64() < until) Sleep(25);
    if (!sharer.running() || GetTickCount64() >= until) return false;

    std::array<Tunnel, 2> viewers;
    std::array<net::Socket, 2> viewerEnds, sharerEnds;
    for (size_t i = 0; i < viewers.size(); ++i) {
        viewers[i].view(config);
        sharerEnds[i] = net::acceptOne(mock, stop, net::deadline());
        until = net::deadline();
        ViewerInvitation invitation;
        while (viewers[i].running() && GetTickCount64() < until) {
            invitation = viewers[i].takeInvitation();
            if (invitation.localPort) break;
            Sleep(25);
        }
        if (!sharerEnds[i] || !invitation.localPort || invitation.xml != sample) return false;
        viewerEnds[i] = net::connectTo(L"127.0.0.1", invitation.localPort, stop);
        if (!viewerEnds[i]) return false;
    }
    return checkData(viewerEnds[0], sharerEnds[0], std::string(196608, 'A'), stop) &&
           checkData(sharerEnds[1], viewerEnds[1], std::string(196608, 'B'), stop) &&
           checkData(viewerEnds[1], sharerEnds[1], "viewer 2", stop) &&
           checkData(sharerEnds[0], viewerEnds[0], " sharer 1", stop);
}

}

int wmain(int argc, wchar_t** argv) {
    if (FAILED(OleInitialize(nullptr))) return 1;
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data)) {
        OleUninitialize();
        return 1;
    }
    bool ok = primitives();
    std::cout << "MSXML invitation parsing / Viewer COM activation: " << (ok ? "PASS" : "FAIL")
              << " (" << sizeof(void*) * 8 << "-bit)\n";
    if (argc == 3 && ok) {
        ok = transport(argv[1], net::port(argv[2]));
        std::cout << "Two Windows viewers through relay and loopback: " << (ok ? "PASS" : "FAIL")
                  << " (socket test; no desktop capture)\n";
    }
    WSACleanup();
    OleUninitialize();
    return ok ? 0 : 1;
}
