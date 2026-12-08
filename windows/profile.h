#pragma once

#include "tunnel.h"

bool loadProfile(bool sharing, RelayConfig& config);
bool saveProfile(bool sharing, const RelayConfig& config);
bool forgetProfile(bool sharing);
