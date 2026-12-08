#include "com.h"

#include <initguid.h>
#include <msxml2.h>

std::wstring fromUtf8(const std::string& value) {
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                                    static_cast<int>(value.size()), nullptr, 0);
    std::wstring output(count, L'\0');
    if (count) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                                   static_cast<int>(value.size()), output.data(), count);
    return output;
}

std::string toUtf8(const std::wstring& value) {
    int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(),
                                    static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    std::string output(count, '\0');
    if (count) WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(),
                                   static_cast<int>(value.size()), output.data(), count, nullptr,
                                   nullptr);
    return output;
}

std::wstring errorText(const wchar_t* action, HRESULT error) {
    wchar_t code[12];
    swprintf(code, sizeof(code) / sizeof(*code), L"0x%08lX", static_cast<unsigned long>(error));
    return std::wstring(action) + L"（" + code + L"）";
}

namespace {

HRESULT readAddresses(const std::wstring& xml, Com<IXMLDOMDocument2>& document,
                      Com<IXMLDOMNodeList>& addresses) {
    if (xml.empty() || xml.size() > net::maxInvitation ||
        xml.find(L'\0') != std::wstring::npos) return E_INVALIDARG;
    HRESULT result = document.create(CLSID_DOMDocument60);
    if (FAILED(result)) return result;
    VARIANT forbidDtd{};
    forbidDtd.vt = VT_BOOL;
    forbidDtd.boolVal = VARIANT_TRUE;
    Bstr forbidProperty(L"ProhibitDTD");
    if (FAILED(result = document->put_async(VARIANT_FALSE)) ||
        FAILED(result = document->put_resolveExternals(VARIANT_FALSE)) ||
        FAILED(result = document->put_validateOnParse(VARIANT_FALSE)) ||
        FAILED(result = document->setProperty(forbidProperty.get(), forbidDtd))) return result;
    Bstr text(xml.c_str());
    VARIANT_BOOL loaded = VARIANT_FALSE;
    if (FAILED(result = document->loadXML(text.get(), &loaded))) return result;
    if (!loaded) return E_INVALIDARG;
    Bstr path(L"/E/C/T/L");
    return document->selectNodes(path.get(), addresses.out());
}

HRESULT replaceAttribute(IXMLDOMElement* element, const wchar_t* name, const wchar_t* value) {
    Bstr attribute(name), text(value);
    VARIANT argument{};
    argument.vt = VT_BSTR;
    argument.bstrVal = text.get();
    return element->setAttribute(attribute.get(), argument);
}

}

HRESULT invitationEndpoint(const std::wstring& xml, net::Endpoint& endpoint) {
    Com<IXMLDOMDocument2> document;
    Com<IXMLDOMNodeList> addresses;
    HRESULT result = readAddresses(xml, document, addresses);
    if (FAILED(result)) return result;

    std::vector<unsigned short> ports;
    Bstr attribute(L"P");
    Com<IXMLDOMNode> node;
    while ((result = addresses->nextNode(node.out())) == S_OK && node) {
        Com<IXMLDOMElement> element;
        if (FAILED(result = element.query(node.get()))) return result;
        VARIANT value{};
        result = element->getAttribute(attribute.get(), &value);
        const auto port = SUCCEEDED(result) && value.vt == VT_BSTR && value.bstrVal ?
                          net::port(value.bstrVal) : 0;
        VariantClear(&value);
        if (FAILED(result)) return result;
        if (port) ports.push_back(port);
    }
    if (FAILED(result)) return result;
    return ports.empty() ? E_INVALIDARG : net::findLocalListener(ports, endpoint);
}

HRESULT rewriteInvitation(const std::wstring& xml, unsigned short port, std::wstring& output) {
    if (!port) return E_INVALIDARG;
    Com<IXMLDOMDocument2> document;
    Com<IXMLDOMNodeList> addresses;
    HRESULT result = readAddresses(xml, document, addresses);
    if (FAILED(result)) return result;

    const auto portText = std::to_wstring(port);
    Com<IXMLDOMNode> node;
    unsigned count = 0;
    while ((result = addresses->nextNode(node.out())) == S_OK && node) {
        Com<IXMLDOMElement> element;
        if (FAILED(result = element.query(node.get())) ||
            FAILED(result = replaceAttribute(element.get(), L"N", L"127.0.0.1")) ||
            FAILED(result = replaceAttribute(element.get(), L"P", portText.c_str()))) return result;
        ++count;
    }
    if (FAILED(result)) return result;
    if (!count) return E_INVALIDARG;

    Bstr rewritten;
    result = document->get_xml(rewritten.out());
    if (SUCCEEDED(result) && rewritten.get()) output.assign(rewritten.get(), SysStringLen(rewritten.get()));
    return output.empty() ? E_INVALIDARG : result;
}
