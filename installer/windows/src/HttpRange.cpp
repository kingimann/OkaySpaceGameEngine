// The pure half of the WinHTTP transfer (WinHttp.hpp): Content-Range, If-Range, what an answer means, which addresses
// are allowed. Written from RFC 9110 (sections 13.1.5 If-Range, 14.2 Range, 14.4 Content-Range, 15.3.7 206, 15.5.17
// 416) and RFC 3986 (the parts of a URI). Our own code.
#include "okayinstall/win/WinHttp.hpp"

#include "okay/Core/StringUtil.hpp"

namespace okayinstall::win {

static bool Digits(const std::string& s, std::size_t& i, std::uint64_t& out) {
    const std::size_t start = i;
    out = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
        if (i - start >= 19) return false;   // more than fits: refuse
        out = out * 10 + std::uint64_t(s[i] - '0');
        ++i;
    }
    return i > start;
}

bool ParseContentRange(const std::string& text, ContentRange& out) {
    out = ContentRange();
    std::string s = text;
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.pop_back();
    std::size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    if (okay::str::LowerAscii(s.substr(i, 6)) != "bytes ") return false;
    i += 6;
    while (i < s.size() && s[i] == ' ') ++i;
    if (i < s.size() && s[i] == '*') {
        ++i;   // "bytes */total" (a 416 answer)
    } else {
        if (!Digits(s, i, out.first) || i >= s.size() || s[i] != '-') return false;
        ++i;
        if (!Digits(s, i, out.last) || out.last < out.first) return false;
        out.known = true;
    }
    if (i >= s.size() || s[i] != '/') return false;
    ++i;
    if (i < s.size() && s[i] == '*') {
        ++i;
        if (!out.known) return false;   // "bytes */*" says nothing
    } else {
        if (!Digits(s, i, out.total)) return false;
        out.totalKnown = true;
        if (out.known && out.last >= out.total) return false;
    }
    return i == s.size();
}

std::string IfRangeValue(const std::string& etag) {
    // A strong entity tag is a quoted string without the "W/" prefix; nothing else may protect a range request.
    if (etag.size() < 2 || etag.front() != '"' || etag.back() != '"') return {};
    for (std::size_t i = 1; i + 1 < etag.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(etag[i]);
        if (c == '"' || c < 0x21 || c == 0x7f) return {};
    }
    return etag;
}

RangeAction DecideRange(const RangeAnswer& a) {
    const int s = a.status;
    if (s == 408 || s == 429 || (s >= 500 && s <= 599)) return RangeAction::Retry;
    if (s == 200) return RangeAction::WriteFromStart;   // a full body: the server ignored the range (or none was asked)
    if (s == 206) {
        ContentRange cr;
        if (!ParseContentRange(a.contentRange, cr) || !cr.known) return RangeAction::StartOver;
        const std::uint64_t at = a.rangeAsked ? a.have : 0;
        if (cr.first != at) return RangeAction::StartOver;   // not where we stopped
        return at == 0 ? RangeAction::WriteFromStart : RangeAction::Append;
    }
    if (s == 416) {
        if (!a.rangeAsked) return RangeAction::Fail;
        ContentRange cr;
        if (ParseContentRange(a.contentRange, cr) && cr.totalKnown && cr.total == a.have) return RangeAction::AlreadyWhole;
        return RangeAction::StartOver;
    }
    return RangeAction::Fail;
}

const char* RangeActionName(RangeAction a) {
    switch (a) {
    case RangeAction::WriteFromStart: return "write-from-start";
    case RangeAction::Append: return "append";
    case RangeAction::AlreadyWhole: return "already-whole";
    case RangeAction::StartOver: return "start-over";
    case RangeAction::Retry: return "retry";
    case RangeAction::Fail: return "fail";
    }
    return "fail";
}

std::string UrlForLog(const std::string& url) {
    const std::size_t cut = url.find_first_of("?#");
    return cut == std::string::npos ? url : url.substr(0, cut);
}

bool AllowedUrl(const std::string& url, std::string& why) {
    const std::string lower = okay::str::LowerAscii(url);
    std::size_t hostAt = 0;
    bool https = false;
    if (lower.compare(0, 8, "https://") == 0) { https = true; hostAt = 8; }
    else if (lower.compare(0, 7, "http://") == 0) hostAt = 7;
    else { why = "only https addresses are used"; return false; }
    const std::size_t end = lower.find_first_of("/?#", hostAt);
    std::string authority = lower.substr(hostAt, end == std::string::npos ? std::string::npos : end - hostAt);
    if (authority.find('@') != std::string::npos) { why = "addresses with a user name are not used"; return false; }
    if (authority.empty()) { why = "the address has no host"; return false; }
    if (https) return true;
    std::string host = authority;
    if (!host.empty() && host[0] == '[') host = host.substr(0, host.find(']') + 1);
    else host = host.substr(0, host.find(':'));
    if (host == "127.0.0.1" || host == "localhost" || host == "[::1]") return true;
    why = "plain http is only used for this computer; other addresses must be https";
    return false;
}

#if !defined(_WIN32)
bool WinHttpAvailable() { return false; }
TransferFn WinHttpTransfer() {
    return [](const TransferRequest&) {
        return TransferResult{TransferStatus::Fatal, "WinHTTP is only available on Windows", 0};
    };
}
#endif

}  // namespace okayinstall::win
