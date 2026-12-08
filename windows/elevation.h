#pragma once

#include "handle.h"
#include "tunnel.h"

class ElevationTransfer {
public:
    static Handle create(const std::wstring& token);
    static bool deliver(HANDLE pipe, HANDLE child, const RelayConfig& config, bool remember);
    static bool requested(PCWSTR arguments);
    bool receive(PCWSTR arguments, RelayConfig& config, bool& remember);
    bool acknowledge();

private:
    Handle pipe_;
};
