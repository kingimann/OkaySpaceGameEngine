// The WinHTTP transfer (WinHttp.hpp), Windows only. Written from Microsoft's WinHTTP reference: WinHttpOpen
// (WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY on Windows 8.1 and later, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY before),
// WinHttpSetTimeouts, WinHttpCrackUrl and URL_COMPONENTS, WinHttpConnect, WinHttpOpenRequest (WINHTTP_FLAG_SECURE for
// https), WinHttpAddRequestHeaders, WinHttpSendRequest, WinHttpReceiveResponse, WinHttpQueryHeaders
// (WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_QUERY_CONTENT_RANGE, WINHTTP_QUERY_ETAG),
// WinHttpQueryDataAvailable, WinHttpReadData, WinHttpCloseHandle, and the WinHTTP error codes; MoveFileExW
// (MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) for the final rename. Certificate errors are never ignored (no
// WINHTTP_OPTION_SECURITY_FLAGS). The range decisions are HttpRange.cpp's. Compiled with MinGW; run under Wine against a
// local server by the probe; NOT run on Windows (unverified). Our own code.
#include "okayinstall/win/WinText.hpp"
#include "okayinstall/win/WinHttp.hpp"

#include <winhttp.h>

#include <cstdio>
#include <vector>

#include "okayinstall/Durable.hpp"
#include "okayinstall/LongPath.hpp"

namespace okayinstall::win {

using detail::ErrorText;
using detail::Utf8;
using detail::Wide;

namespace {

struct Handle {
    HINTERNET h = nullptr;
    Handle() = default;
    explicit Handle(HINTERNET x) : h(x) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { if (h) WinHttpCloseHandle(h); }
};

struct File {
    FILE* f = nullptr;
    ~File() { if (f) fclose(f); }
};

std::uint64_t SizeOf(const fs::path& p) {
    std::error_code ec;
    const auto s = fs::file_size(SysPath(p), ec);
    return ec ? 0 : std::uint64_t(s);
}

fs::path EtagPath(const fs::path& part) { return fs::path(part.native() + L".etag"); }

std::string QueryText(HINTERNET req, DWORD what) {
    DWORD bytes = 0;
    WinHttpQueryHeaders(req, what, WINHTTP_HEADER_NAME_BY_INDEX, WINHTTP_NO_OUTPUT_BUFFER, &bytes, WINHTTP_NO_HEADER_INDEX);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || bytes == 0) return {};
    std::vector<wchar_t> buf(bytes / sizeof(wchar_t) + 1);
    if (!WinHttpQueryHeaders(req, what, WINHTTP_HEADER_NAME_BY_INDEX, buf.data(), &bytes, WINHTTP_NO_HEADER_INDEX)) return {};
    return Utf8(buf.data(), bytes / sizeof(wchar_t));
}

bool Retryable(DWORD e) {
    switch (e) {
    case ERROR_WINHTTP_TIMEOUT:
    case ERROR_WINHTTP_CANNOT_CONNECT:
    case ERROR_WINHTTP_CONNECTION_ERROR:
    case ERROR_WINHTTP_NAME_NOT_RESOLVED:
    case ERROR_WINHTTP_RESEND_REQUEST:
    case ERROR_WINHTTP_INVALID_SERVER_RESPONSE:
        return true;
    default:
        return false;   // ERROR_WINHTTP_SECURE_FAILURE and the rest: trying again will not help
    }
}

TransferResult Net(DWORD e, const char* step) {
    TransferResult r;
    r.status = Retryable(e) ? TransferStatus::Retryable : TransferStatus::Fatal;
    r.message = std::string(step) + ": " + ErrorText(e);
    return r;
}

TransferResult Finish(const TransferRequest& q, std::uint64_t resumedFrom) {
    TransferResult r;
    r.resumedFrom = resumedFrom;
    std::error_code ec;
    const std::uint64_t size = SizeOf(q.part);
    std::string got;
    if ((q.size && size != q.size) || (!q.sha256.empty() && (!HashFile(q.part, got) || got != q.sha256))) {
        fs::remove(SysPath(q.part), ec);
        fs::remove(SysPath(EtagPath(q.part)), ec);
        r.status = TransferStatus::Mismatch;
        r.message = "the downloaded file does not match its size or SHA-256";
        return r;
    }
    if (!MoveFileExW(SysPath(q.part).c_str(), SysPath(q.dest).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        r.status = TransferStatus::Fatal;
        r.message = "could not put the downloaded file in place: " + ErrorText(GetLastError());
        return r;
    }
    fs::remove(SysPath(EtagPath(q.part)), ec);
    r.status = TransferStatus::Ok;
    return r;
}

TransferResult Transfer(const TransferRequest& q) {
    std::string why;
    if (!AllowedUrl(q.url, why)) return {TransferStatus::Fatal, why, 0};
    const std::wstring url = Wide(q.url);
    URL_COMPONENTS uc;
    ZeroMemory(&uc, sizeof uc);
    uc.dwStructSize = sizeof uc;
    uc.dwHostNameLength = DWORD(-1);
    uc.dwUrlPathLength = DWORD(-1);
    uc.dwExtraInfoLength = DWORD(-1);
    uc.dwSchemeLength = DWORD(-1);
    if (!WinHttpCrackUrl(url.c_str(), DWORD(url.size()), 0, &uc)) return {TransferStatus::Fatal, "the address cannot be read", 0};
    const std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring path(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (uc.lpszExtraInfo) path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    if (path.empty()) path = L"/";
    const bool secure = uc.nScheme == INTERNET_SCHEME_HTTPS;

    Handle session(WinHttpOpen(L"OkayInstaller/1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session.h)   // before Windows 8.1 the automatic proxy type does not exist
        session.h = WinHttpOpen(L"OkayInstaller/1", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h) return Net(GetLastError(), "WinHttpOpen");
    WinHttpSetTimeouts(session.h, 15000, 15000, 30000, 60000);
    Handle connect(WinHttpConnect(session.h, host.c_str(), uc.nPort, 0));
    if (!connect.h) return Net(GetLastError(), "WinHttpConnect");

    std::error_code ec;
    std::uint64_t have = fs::exists(SysPath(q.part), ec) ? SizeOf(q.part) : 0;
    const std::uint64_t startedAt = have;
    std::string etag;
    if (have) {
        std::string err;
        ReadSmallFile(EtagPath(q.part), etag, 1024, err);
    }
    for (int round = 0; round < 2; ++round) {
        Handle req(WinHttpOpenRequest(connect.h, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                      secure ? WINHTTP_FLAG_SECURE : 0));
        if (!req.h) return Net(GetLastError(), "WinHttpOpenRequest");
        RangeAnswer ans;
        ans.rangeAsked = have > 0;
        ans.have = have;
        if (ans.rangeAsked) {
            std::wstring h = L"Range: bytes=" + std::to_wstring(have) + L"-";
            const std::string ifRange = IfRangeValue(etag);
            if (!ifRange.empty()) h += L"\r\nIf-Range: " + Wide(ifRange);
            WinHttpAddRequestHeaders(req.h, h.c_str(), DWORD(h.size()), WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
        }
        if (!WinHttpSendRequest(req.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0))
            return Net(GetLastError(), "WinHttpSendRequest");
        if (!WinHttpReceiveResponse(req.h, nullptr)) return Net(GetLastError(), "WinHttpReceiveResponse");
        DWORD status = 0, len = sizeof status;
        if (!WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                                 &status, &len, WINHTTP_NO_HEADER_INDEX))
            return Net(GetLastError(), "WinHttpQueryHeaders");
        ans.status = int(status);
        ans.contentRange = QueryText(req.h, WINHTTP_QUERY_CONTENT_RANGE);
        const RangeAction act = DecideRange(ans);
        switch (act) {
        case RangeAction::Retry: return {TransferStatus::Retryable, "the server answered " + std::to_string(status), startedAt};
        case RangeAction::Fail: return {TransferStatus::Fatal, "the server answered " + std::to_string(status), startedAt};
        case RangeAction::AlreadyWhole: return Finish(q, startedAt);
        case RangeAction::StartOver:
            fs::remove(SysPath(q.part), ec);
            fs::remove(SysPath(EtagPath(q.part)), ec);
            have = 0;
            etag.clear();
            continue;
        case RangeAction::WriteFromStart:
        case RangeAction::Append: break;
        }
        const bool append = act == RangeAction::Append;
        if (!append) {
            have = 0;
            const std::string newTag = QueryText(req.h, WINHTTP_QUERY_ETAG);
            std::string err;
            if (!IfRangeValue(newTag).empty()) WriteDurable(EtagPath(q.part), newTag, err);
            else fs::remove(SysPath(EtagPath(q.part)), ec);
        }
        File out;
        out.f = _wfopen(SysPath(q.part).c_str(), append ? L"ab" : L"wb");
        if (!out.f) return {TransferStatus::Fatal, "cannot write " + PathText(q.part), startedAt};
        std::vector<char> buf(1 << 16);
        for (;;) {
            if (q.cancel && q.cancel()) return {TransferStatus::Cancelled, "paused", startedAt};
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(req.h, &avail)) return Net(GetLastError(), "WinHttpQueryDataAvailable");
            if (avail == 0) break;   // the end of the body
            DWORD got = 0;
            if (!WinHttpReadData(req.h, buf.data(), DWORD(avail < buf.size() ? avail : buf.size()), &got))
                return Net(GetLastError(), "WinHttpReadData");
            if (got == 0) break;
            if (fwrite(buf.data(), 1, got, out.f) != got) return {TransferStatus::Fatal, "the disk refused the download (full?)", startedAt};
            have += got;
            if (q.size && have > q.size) {
                fclose(out.f);
                out.f = nullptr;
                fs::remove(SysPath(q.part), ec);
                fs::remove(SysPath(EtagPath(q.part)), ec);
                return {TransferStatus::Mismatch, "the server sent more bytes than the file has", startedAt};
            }
            if (q.progress) q.progress(have);
        }
        if (fflush(out.f) != 0) return {TransferStatus::Fatal, "the disk refused the download (full?)", startedAt};
        fclose(out.f);
        out.f = nullptr;
        if (q.size && have < q.size) return {TransferStatus::Retryable, "the connection ended early", startedAt};
        return Finish(q, startedAt);
    }
    return {TransferStatus::Retryable, "the server's answers did not fit together", startedAt};
}

}  // namespace

bool WinHttpAvailable() { return true; }
TransferFn WinHttpTransfer() { return [](const TransferRequest& q) { return Transfer(q); }; }

}  // namespace okayinstall::win
