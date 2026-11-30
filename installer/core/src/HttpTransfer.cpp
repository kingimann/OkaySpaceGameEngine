// OkayInstaller core: the real HTTP transfer (Download.hpp HttpTransfer). On Linux with OKAY_INSTALLER_OWN_HTTP (set by
// CMake when -DOKAY_OWN_HTTP=ON) it is our own HTTP client's DownloadToFile (engine/include/okay/Platform/
// OwnHttpDownload.hpp, header-only): the part file is named by us and kept on a cancel or a dropped connection
// (keepPartialOnFailure), and a later run adopts it (resumeExisting) and asks for the rest with Range / If-Range.
// Everywhere else (Windows: WinHTTP is stage 2) it answers "not available". Only a mapping of statuses lives here.
#include "okayinstall/Download.hpp"

#if defined(OKAY_INSTALLER_OWN_HTTP) && !defined(_WIN32)
#include "okay/Platform/OwnHttpDownload.hpp"
#endif

namespace okayinstall {

#if defined(OKAY_INSTALLER_OWN_HTTP) && !defined(_WIN32)

bool HttpTransferAvailable() { return true; }

TransferFn HttpTransfer() {
    return [](const TransferRequest& q) -> TransferResult {
        namespace oh = okay::ownhttp;
        oh::DownloadSpec spec;
        spec.expectedSha256 = q.sha256;
        spec.expectedSize = q.size;
        spec.tempPath = PathText(q.part);
        spec.resume = true;
        spec.resumeExisting = true;
        spec.keepPartialOnFailure = true;
        spec.retry.maxAttempts = 3;   // short in-transfer retries; the queue adds its own with longer waits
        spec.retry.baseDelayMs = 200;
        spec.cancel = q.cancel;
        if (q.progress) spec.progress = [&q](std::uint64_t done, std::uint64_t) { q.progress(done); return true; };
        const oh::DownloadResult d = oh::DownloadToFile(q.url, PathText(q.dest), spec);
        TransferResult r;
        r.resumedFrom = d.reusedBytes;
        r.message = d.message;
        switch (d.status) {
        case oh::DownloadStatus::Ok: r.status = TransferStatus::Ok; break;
        case oh::DownloadStatus::Cancelled: r.status = TransferStatus::Cancelled; break;
        case oh::DownloadStatus::ChecksumMismatch:
        case oh::DownloadStatus::SizeMismatch: r.status = TransferStatus::Mismatch; break;
        case oh::DownloadStatus::NetworkError: r.status = TransferStatus::Retryable; break;
        case oh::DownloadStatus::HttpError: {
            const int s = d.httpStatus;
            r.status = (s == 408 || s == 429 || s >= 500) ? TransferStatus::Retryable : TransferStatus::Fatal;
            r.message = "the server answered " + std::to_string(s);
            break;
        }
        case oh::DownloadStatus::TooLarge:
        case oh::DownloadStatus::WriteFailed:
        case oh::DownloadStatus::BadInput: r.status = TransferStatus::Fatal; break;
        }
        return r;
    };
}

#else

bool HttpTransferAvailable() { return false; }

TransferFn HttpTransfer() {
    return [](const TransferRequest&) {
        return TransferResult{TransferStatus::Fatal, "downloads are not available in this build yet (Windows: stage 2)", 0};
    };
}

#endif

}  // namespace okayinstall
