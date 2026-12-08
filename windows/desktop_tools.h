#pragma once

#include "tunnel.h"

void mapSharedFolder(HWND owner);
bool relaunchElevated(HWND owner, const RelayConfig& config, bool remember);
