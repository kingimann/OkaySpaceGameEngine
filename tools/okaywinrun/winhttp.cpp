// okay-winrun's own winhttp.dll: WinHttpCrackUrl, which splits a URL into its parts. Written from Microsoft's
// documentation of WinHttpCrackUrl and URL_COMPONENTS (its x64 layout, INTERNET_SCHEME_*, the default ports, and the
// rule for each part: a non-zero length with a null pointer asks for a pointer into the URL and the part's length; a
// pointer with a length asks for a copy into that buffer; a zero length skips the part) and the generic URI syntax of
// RFC 3986 (scheme "://" [user [":" password] "@"] host [":" port] path ["?" query]). Our own code. The rest of
// WinHTTP (sessions, requests) is not written; the engine talks HTTP through its own client.
#include "handles.hpp"
#include "winrun.hpp"

#include <cstring>
#include <string>

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {
namespace {

using BOOL = int;
using DWORD = uint32_t;

constexpr int kSchemeHttp = 1, kSchemeHttps = 2;
constexpr uint32_t kErrorInvalidUrl = 12005, kErrorUnrecognizedScheme = 12006, kErrorInsufficientBuffer = 122;

// URL_COMPONENTS (x64): dwStructSize 0, lpszScheme 8, dwSchemeLength 16, nScheme 20, lpszHostName 24,
// dwHostNameLength 32, nPort 36, lpszUserName 40, dwUserNameLength 48, lpszPassword 56, dwPasswordLength 64,
// lpszUrlPath 72, dwUrlPathLength 80, lpszExtraInfo 88, dwExtraInfoLength 96; 104 bytes.
struct Part { size_t ptr, len; };
constexpr Part kScheme{8, 16}, kHost{24, 32}, kUser{40, 48}, kPassword{56, 64}, kPath{72, 80}, kExtra{88, 96};

// Fills one part: a pointer into the URL, or a copy into the caller's buffer (with the length set either way).
bool FillPart(uint8_t* uc, Part part, const char16_t* start, size_t length) {
    char16_t* given;
    DWORD room;
    std::memcpy(&given, uc + part.ptr, 8);
    std::memcpy(&room, uc + part.len, 4);
    if (room == 0) return true;  // the part is not wanted
    const DWORD len = static_cast<DWORD>(length);
    if (!given) {
        const char16_t* at = start;
        std::memcpy(uc + part.ptr, &at, 8);
        std::memcpy(uc + part.len, &len, 4);
        return true;
    }
    if (room <= len) {  // the buffer must also hold the terminating zero
        const DWORD need = len + 1;
        std::memcpy(uc + part.len, &need, 4);
        return false;
    }
    std::memcpy(given, start, length * sizeof(char16_t));
    given[length] = 0;
    std::memcpy(uc + part.len, &len, 4);
    return true;
}

BOOL WINAPI WinHttpCrackUrl(const char16_t* url, DWORD urlLength, DWORD /*flags*/, uint8_t* uc) {
    DWORD structSize = 0;
    if (uc) std::memcpy(&structSize, uc, 4);
    if (!url || !uc || structSize != 104) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    size_t n = urlLength;
    if (n == 0) while (url[n]) ++n;
    const std::u16string u(url, n);
    const size_t sep = u.find(u"://");
    if (sep == std::u16string::npos || sep == 0) { SetLastErrorValue(kErrorUnrecognizedScheme); return 0; }
    std::u16string scheme = u.substr(0, sep);
    for (char16_t& c : scheme) if (c >= u'A' && c <= u'Z') c = static_cast<char16_t>(c - u'A' + u'a');
    int schemeId;
    uint16_t port;
    if (scheme == u"http") { schemeId = kSchemeHttp; port = 80; }
    else if (scheme == u"https") { schemeId = kSchemeHttps; port = 443; }
    else { SetLastErrorValue(kErrorUnrecognizedScheme); return 0; }

    // authority: up to the first '/', '?' or '#'
    const size_t authStart = sep + 3;
    size_t authEnd = authStart;
    while (authEnd < n && u[authEnd] != u'/' && u[authEnd] != u'?' && u[authEnd] != u'#') ++authEnd;
    size_t hostStart = authStart, userEnd = 0, passStart = 0, passEnd = 0;
    bool haveUser = false, havePass = false;
    const size_t at = u.rfind(u'@', authEnd == 0 ? 0 : authEnd - 1);
    if (at != std::u16string::npos && at >= authStart && at < authEnd) {
        haveUser = true;
        const size_t colon = u.find(u':', authStart);
        userEnd = (colon != std::u16string::npos && colon < at) ? colon : at;
        if (userEnd < at) { havePass = true; passStart = userEnd + 1; passEnd = at; }
        hostStart = at + 1;
    }
    size_t hostEnd = authEnd;
    if (hostStart < authEnd && u[hostStart] == u'[') {  // an IPv6 address in brackets
        const size_t close = u.find(u']', hostStart);
        if (close == std::u16string::npos || close >= authEnd) { SetLastErrorValue(kErrorInvalidUrl); return 0; }
        hostEnd = close + 1;
    } else {
        const size_t colon = u.find(u':', hostStart);
        if (colon != std::u16string::npos && colon < authEnd) hostEnd = colon;
    }
    if (hostEnd < authEnd && u[hostEnd] == u':') {
        uint32_t p = 0;
        if (hostEnd + 1 == authEnd) { SetLastErrorValue(kErrorInvalidUrl); return 0; }
        for (size_t i = hostEnd + 1; i < authEnd; ++i) {
            if (u[i] < u'0' || u[i] > u'9') { SetLastErrorValue(kErrorInvalidUrl); return 0; }
            p = p * 10 + static_cast<uint32_t>(u[i] - u'0');
            if (p > 65535) { SetLastErrorValue(kErrorInvalidUrl); return 0; }
        }
        port = static_cast<uint16_t>(p);
    }
    if (hostEnd == hostStart) { SetLastErrorValue(kErrorInvalidUrl); return 0; }
    // path, then the extra information from '?' or '#'
    size_t extra = authEnd;
    while (extra < n && u[extra] != u'?' && u[extra] != u'#') ++extra;

    bool ok = FillPart(uc, kScheme, url, sep);
    ok = FillPart(uc, kHost, url + hostStart, hostEnd - hostStart) && ok;
    ok = FillPart(uc, kUser, url + authStart, haveUser ? userEnd - authStart : 0) && ok;
    ok = FillPart(uc, kPassword, url + passStart, havePass ? passEnd - passStart : 0) && ok;
    ok = FillPart(uc, kPath, url + authEnd, extra - authEnd) && ok;
    ok = FillPart(uc, kExtra, url + extra, n - extra) && ok;
    std::memcpy(uc + 20, &schemeId, 4);
    std::memcpy(uc + 36, &port, 2);
    if (!ok) { SetLastErrorValue(kErrorInsufficientBuffer); return 0; }
    return 1;
}

const Export kWinHttpExports[] = {
    {"winhttp.dll", "WinHttpCrackUrl", reinterpret_cast<void*>(&WinHttpCrackUrl)},
};
const RegisterExports<1> gWinHttpExports(kWinHttpExports);

}  // namespace
}  // namespace okaywinrun
