#pragma once
// Downloads on Windows through WinHTTP, behind the core's transfer seam (Download.hpp TransferFn).
//
// The queue (Download.hpp) keeps the bytes in "<dest>.part". This transfer continues a part file with an HTTP range
// request (RFC 9110 section 14: "Range: bytes=N-", the 206 answer and its Content-Range, 416 when the range starts at
// or past the end), and protects a resume with If-Range and the strong ETag the server sent the first time (kept next to
// the part file in "<dest>.part.etag"), so bytes of two different files are never glued together. Whatever the
// transport says, the finished file is hashed with the engine's SHA-256 before it is renamed to `dest`; a mismatch is
// deleted.
//
// Only https is used, except plain http to this machine (127.0.0.1, ::1, localhost) for tests. The address is logged
// without its query part.
//
// The decisions (which answer means append, start again, done, retry or give up) are pure and tested on Linux. The
// WinHTTP calls (WinHttpOpen with WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, falling back to the default proxy,
// WinHttpCrackUrl, WinHttpConnect, WinHttpOpenRequest with WINHTTP_FLAG_SECURE, WinHttpAddRequestHeaders,
// WinHttpSendRequest, WinHttpReceiveResponse, WinHttpQueryHeaders, WinHttpReadData, WinHttpSetTimeouts) were written
// from Microsoft's WinHTTP reference. Compiled with MinGW; run under Wine against a local server; NOT run on Windows.
#include <cstdint>
#include <string>

#include "okayinstall/Download.hpp"

namespace okayinstall::win {

struct ContentRange {
    bool known = false;              ///< "bytes a-b/..." was read
    std::uint64_t first = 0, last = 0;
    bool totalKnown = false;         ///< false for "/*"
    std::uint64_t total = 0;
};
/// Read a Content-Range header ("bytes 100-199/1000", "bytes 100-199/*", "bytes */1000"). False when it is malformed.
bool ParseContentRange(const std::string& text, ContentRange& out);

/// A strong ETag can protect a resume (RFC 9110 section 13.1.5: If-Range needs a strong validator). "" when weak or bad.
std::string IfRangeValue(const std::string& etag);

enum class RangeAction {
    WriteFromStart,   ///< throw the part away and write the body from byte 0
    Append,           ///< the body continues the part
    AlreadyWhole,     ///< 416 with a total equal to what we have: the part is the whole file
    StartOver,        ///< the answer does not fit the part: delete it and ask again without a range
    Retry,            ///< try again later (408, 429, 5xx), keep the part
    Fail              ///< give up (404 and other client errors, a redirect that was not followed)
};

struct RangeAnswer {
    int status = 0;
    std::uint64_t have = 0;          ///< bytes in the part file when the request was sent (0 = no range asked)
    bool rangeAsked = false;
    std::string contentRange;        ///< the header, "" when absent
};
RangeAction DecideRange(const RangeAnswer& a);
const char* RangeActionName(RangeAction a);

/// https anywhere; http only to this machine. False with a reason.
bool AllowedUrl(const std::string& url, std::string& why);
/// The address without "?..." and "#..." (for logs).
std::string UrlForLog(const std::string& url);

/// The WinHTTP transfer (Windows). Elsewhere it answers Fatal "not available".
TransferFn WinHttpTransfer();
bool WinHttpAvailable();

}  // namespace okayinstall::win
