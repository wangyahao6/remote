#include "profile.h"

#include <wincred.h>

namespace {

const wchar_t* target(bool sharing) {
    return sharing ? L"CourseRemoteDesktop/Sharer" : L"CourseRemoteDesktop/Viewer";
}

}

bool loadProfile(bool sharing, RelayConfig& config) {
    PCREDENTIALW entry = nullptr;
    if (!CredReadW(target(sharing), CRED_TYPE_GENERIC, 0, &entry)) return false;
    std::wstring endpoint = entry->UserName ? entry->UserName : L"";
    std::wstring key;
    if (entry->CredentialBlobSize == 32 * sizeof(wchar_t) && entry->CredentialBlob) {
        const auto* bytes = reinterpret_cast<const wchar_t*>(entry->CredentialBlob);
        key.assign(bytes, 32);
        SecureZeroMemory(entry->CredentialBlob, entry->CredentialBlobSize);
    }
    CredFree(entry);
    const auto separator = endpoint.find(L':');
    if (separator == std::wstring::npos || !net::validKey(key)) return false;
    auto address = endpoint.substr(0, separator);
    auto port = net::port(endpoint.substr(separator + 1));
    if (!net::validAddress(address) || !port) return false;
    config = {std::move(address), port, std::move(key)};
    return true;
}

bool saveProfile(bool sharing, const RelayConfig& config) {
    auto endpoint = config.address + L":" + std::to_wstring(config.port);
    auto key = config.key;
    CREDENTIALW entry{};
    entry.Type = CRED_TYPE_GENERIC;
    entry.TargetName = const_cast<wchar_t*>(target(sharing));
    entry.UserName = endpoint.data();
    entry.CredentialBlob = reinterpret_cast<LPBYTE>(key.data());
    entry.CredentialBlobSize = static_cast<DWORD>(key.size() * sizeof(wchar_t));
    entry.Persist = CRED_PERSIST_LOCAL_MACHINE;
    bool saved = CredWriteW(&entry, 0) != FALSE;
    SecureZeroMemory(key.data(), entry.CredentialBlobSize);
    return saved;
}

bool forgetProfile(bool sharing) {
    return CredDeleteW(target(sharing), CRED_TYPE_GENERIC, 0) || GetLastError() == ERROR_NOT_FOUND;
}
