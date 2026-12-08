#pragma once

#include "handle.h"

#include <vector>

class BatchTask {
public:
    HRESULT start();
    const wchar_t* poll(DWORD& exitCode);
    bool running() const { return static_cast<bool>(process_); }
    void close();

private:
    std::vector<Handle> directories_;
    Handle script_, job_, process_;
    ULONGLONG deadline_ = 0;
};
