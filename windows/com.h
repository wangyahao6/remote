#pragma once

#include "net.h"

#include <ocidl.h>
#include <oleauto.h>

template <class Interface>
class Com {
public:
    Com() = default;
    ~Com() { reset(); }
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    Com(Com&& other) noexcept : value_(std::exchange(other.value_, nullptr)) {}
    Com& operator=(Com&& other) noexcept {
        std::swap(value_, other.value_);
        return *this;
    }
    Interface* operator->() const { return value_; }
    Interface* get() const { return value_; }
    explicit operator bool() const { return value_ != nullptr; }
    Interface** out() { reset(); return &value_; }
    void reset() {
        if (auto* value = std::exchange(value_, nullptr)) value->Release();
    }
    template <class Source>
    HRESULT query(Source* source) {
        return source->QueryInterface(__uuidof(Interface), reinterpret_cast<void**>(out()));
    }
    HRESULT create(REFCLSID classId) {
        return CoCreateInstance(classId, nullptr, CLSCTX_INPROC_SERVER, __uuidof(Interface),
                                reinterpret_cast<void**>(out()));
    }

private:
    Interface* value_ = nullptr;
};

class Bstr {
public:
    Bstr() = default;
    explicit Bstr(const wchar_t* text) : value_(SysAllocString(text)) {}
    ~Bstr() { SysFreeString(value_); }
    Bstr(const Bstr&) = delete;
    Bstr& operator=(const Bstr&) = delete;
    BSTR get() const { return value_; }
    BSTR* out() { return &value_; }

private:
    BSTR value_ = nullptr;
};

std::wstring fromUtf8(const std::string& value);
std::string toUtf8(const std::wstring& value);
std::wstring errorText(const wchar_t* action, HRESULT error);
HRESULT invitationEndpoint(const std::wstring& xml, net::Endpoint& endpoint);
HRESULT rewriteInvitation(const std::wstring& xml, unsigned short port, std::wstring& output);
