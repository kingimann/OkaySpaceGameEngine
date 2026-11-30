// okay-winrun's own winhttp.dll: WinHttpCrackUrl, which splits a URL into its parts. Written from Microsoft's
// documentation of WinHttpCrackUrl and URL_COMPONENTS (its x64 layout, INTERNET_SCHEME_*, the default ports, and the
// rule for each part: a non-zero length with a null pointer asks for a pointer into the URL and the part's length; a
// pointer with a length asks for a copy into that buffer; a zero length skips the part) and the generic URI syntax of
// RFC 3986 (scheme "://" [user [":" password] "@"] host [":" port] path ["?" query]). Our own code.
//
// Sessions and requests answer as an offline Windows machine does: WinHttpOpen, WinHttpConnect and WinHttpOpenRequest
// make their handles (they touch no network on Windows either), and WinHttpSendRequest fails with
// ERROR_WINHTTP_CANNOT_CONNECT, so a program sees "no connection" and takes its offline path; the calls that need an
// answer then fail with ERROR_WINHTTP_INCORRECT_HANDLE_STATE. Written from Microsoft's page of each function and the
// WinHTTP error codes (12000 + n). okay-winrun has no TLS, so it does not reach the network at all.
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

// ---- sessions, connections and requests: an offline machine ----
constexpr uint32_t kErrorCannotConnect = 12029, kErrorIncorrectHandleType = 12018, kErrorIncorrectHandleState = 12019;

struct InternetObject : KernelObject {
    enum Kind { Session, Connection, Request } kind = Session;
    uint32_t timeouts[4] = {0, 60000, 30000, 30000};  // resolve, connect, send, receive (the documented defaults)
};

void* NewInternet(InternetObject::Kind kind) {
    auto o = std::make_shared<InternetObject>();
    o->kind = kind;
    return NewHandle(o);
}
std::shared_ptr<InternetObject> InternetOf(void* h, int kind = -1) {
    auto o = HandleAs<InternetObject>(h);
    if (!o) { SetLastErrorValue(kErrorInvalidHandle); return nullptr; }
    if (kind >= 0 && o->kind != kind) { SetLastErrorValue(kErrorIncorrectHandleType); return nullptr; }
    return o;
}

void* WINAPI WinHttpOpen(const char16_t*, DWORD, const char16_t*, const char16_t*, DWORD) {
    return NewInternet(InternetObject::Session);
}
void* WINAPI WinHttpConnect(void* session, const char16_t* server, uint16_t, DWORD) {
    if (!InternetOf(session, InternetObject::Session)) return nullptr;
    if (!server || !*server) { SetLastErrorValue(kErrorInvalidUrl); return nullptr; }
    return NewInternet(InternetObject::Connection);
}
void* WINAPI WinHttpOpenRequest(void* connection, const char16_t*, const char16_t*, const char16_t*, const char16_t*,
                                const char16_t* const*, DWORD) {
    if (!InternetOf(connection, InternetObject::Connection)) return nullptr;
    return NewInternet(InternetObject::Request);
}
BOOL WINAPI WinHttpSendRequest(void* request, const char16_t*, DWORD, void*, DWORD, DWORD, uint64_t) {
    if (!InternetOf(request, InternetObject::Request)) return 0;
    SetLastErrorValue(kErrorCannotConnect);
    return 0;
}
// Every call that needs the server's answer: there is none, because sending failed.
BOOL NoAnswer(void* request) {
    if (!InternetOf(request, InternetObject::Request)) return 0;
    SetLastErrorValue(kErrorIncorrectHandleState);
    return 0;
}
BOOL WINAPI WinHttpReceiveResponse(void* request, void*) { return NoAnswer(request); }
BOOL WINAPI WinHttpQueryHeaders(void* request, DWORD, const char16_t*, void*, DWORD*, DWORD*) { return NoAnswer(request); }
BOOL WINAPI WinHttpQueryDataAvailable(void* request, DWORD* bytes) {
    if (bytes) *bytes = 0;
    return NoAnswer(request);
}
BOOL WINAPI WinHttpReadData(void* request, void*, DWORD, DWORD* read) {
    if (read) *read = 0;
    return NoAnswer(request);
}
// WinHttpAddRequestHeaders (round 7): headers for a request; kept nowhere, since sending fails anyway. A null or empty
// header text is ERROR_INVALID_PARAMETER, as documented. WinHttpWriteData (a request body) needs a sent request.
BOOL WINAPI WinHttpAddRequestHeaders(void* request, const char16_t* headers, DWORD length, DWORD) {
    if (!InternetOf(request, InternetObject::Request)) return 0;
    if (!headers || length == 0 || !*headers) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    return 1;
}
BOOL WINAPI WinHttpWriteData(void* request, const void*, DWORD, DWORD* written) {
    if (written) *written = 0;
    return NoAnswer(request);
}
BOOL WINAPI WinHttpCloseHandle(void* h) {
    if (!HandleAs<InternetObject>(h)) { SetLastErrorValue(kErrorInvalidHandle); return 0; }
    CloseHandleImpl(h);
    return 1;
}
// Options are accepted and not used (nothing is ever sent); asking for one gives ERROR_WINHTTP_INCORRECT_HANDLE_STATE.
BOOL WINAPI WinHttpSetOption(void* h, DWORD, void*, DWORD) { return InternetOf(h) ? 1 : 0; }
BOOL WINAPI WinHttpQueryOption(void* h, DWORD, void*, DWORD*) {
    if (!InternetOf(h)) return 0;
    SetLastErrorValue(kErrorIncorrectHandleState);
    return 0;
}
BOOL WINAPI WinHttpSetTimeouts(void* h, int resolve, int connect, int send, int receive) {
    auto o = InternetOf(h);
    if (!o) return 0;
    if (resolve < -1 || connect < -1 || send < -1 || receive < -1) { SetLastErrorValue(kErrorInvalidParameter); return 0; }
    const int v[4] = {resolve, connect, send, receive};
    for (int i = 0; i < 4; ++i) o->timeouts[i] = v[i] == -1 ? 0xFFFFFFFFu : static_cast<uint32_t>(v[i]);
    return 1;
}

#define X(name) {"winhttp.dll", #name, reinterpret_cast<void*>(&name)}
const Export kWinHttpExports[] = {
    X(WinHttpCrackUrl), X(WinHttpOpen), X(WinHttpConnect), X(WinHttpOpenRequest), X(WinHttpSendRequest),
    X(WinHttpReceiveResponse), X(WinHttpQueryHeaders), X(WinHttpQueryDataAvailable), X(WinHttpReadData),
    X(WinHttpCloseHandle), X(WinHttpSetOption), X(WinHttpQueryOption), X(WinHttpSetTimeouts),
    X(WinHttpAddRequestHeaders), X(WinHttpWriteData),
};
#undef X
const RegisterExports<sizeof(kWinHttpExports) / sizeof(kWinHttpExports[0])> gWinHttpExports(kWinHttpExports);

}  // namespace
}  // namespace okaywinrun
