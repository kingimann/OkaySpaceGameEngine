#pragma once
// Where the installer gets the release from, in this order (the first one found wins):
//   1. --payload <file or folder>: a container file (Container.hpp), or a folder holding install-manifest.json and the files
//      at their install paths (a release folder as scripts/build-windows-dist.sh lays it out);
//   2. --source-url <address>: online; <address>/install-manifest.json, then each file from <address>/<its install path>,
//      downloaded with the core's resumable queue (Download.hpp) and checked by its SHA-256. "{channel}" in the address
//      becomes the server channel's folder ("latest", "lts", "dev"; Args.hpp ServerChannelFor). https only, except to
//      this computer (127.0.0.1, ::1, localhost) for tests. --manifest-sha256 pins the manifest;
//   3. a container appended to the installer program itself (an offline installer);
//   4. next to the program: a folder "payload" holding install-manifest.json, or a file "payload.okpk".
// None of them: no source. The installer can still repair-check (Verify), uninstall, recover and list, which need no files.
//
// The licence shown on the licence page is LICENCE.txt from the payload when it has one, else a short built-in text.
//
// Branding (stage 4, Branding.hpp): installer-branding.json and its pictures, read from the same place as the files (the
// appended container, a payload file or folder), else from next to the program (installer-branding.json and branding/).
// A container appended to the program with a branding but no manifest is an ONLINE installer: its branding's onlineUrl is
// used as --source-url and its manifestSha256 as --manifest-sha256 (the command line still wins when given). A branding
// that is refused never stops an install: the plain look is used and the reason is kept in `brand.problem`.
// Our own design.
#include <memory>
#include <string>

#include "okayinstall/Common.hpp"
#include "okayinstall/Download.hpp"
#include "okayinstall/Manifest.hpp"
#include "okayinstall/Operations.hpp"
#include "okayinstall/app/Args.hpp"
#include "okayinstall/app/Branding.hpp"
#include "okayinstall/app/Container.hpp"

namespace okayinstall::app {

enum class SourceKind { None, Embedded, ContainerFile, Folder, Online };
const char* SourceKindName(SourceKind k);   ///< "none", "built in", "payload file", "payload folder", "online"

struct Source {
    SourceKind kind = SourceKind::None;
    std::string where;          ///< the file, folder or address (for the page and the log)
    Manifest manifest;          ///< valid when kind != None
    std::string manifestSha256; ///< of the manifest's bytes
    std::string licence;        ///< the licence text
    std::string note;           ///< a plain sentence for the page ("" = none), e.g. the beta-channel note
    Container container;        ///< Embedded / ContainerFile
    fs::path folder;            ///< Folder
    std::string baseUrl;        ///< Online, without a trailing '/'
    LoadedBranding brand;       ///< the game's branding (stage 4); brand.has false = the plain OkaySpace look
    bool Has() const { return kind != SourceKind::None; }
};

/// Built-in licence text, used when the payload has no LICENCE.txt.
const char* DefaultLicenceText();

struct FindSourceInput {
    Options options;            ///< --payload, --source-url, --manifest-sha256, --channel
    fs::path selfExe;           ///< this program (for an appended container and the folder next to it)
    /// Fetch a small file over HTTP (the online manifest). Tests pass a fake; the program passes FetchTextHttp.
    std::function<bool(const std::string& url, std::string& body, std::string& err)> fetchText;
};
/// Find the source. False with a reason when one was named or found but cannot be used (a damaged container, a refused
/// manifest); true with kind None when there simply is none.
bool FindSource(const FindSourceInput& in, Source& out, std::string& err);

/// The core payload for a source. Online sources download through `downloader`; `pausedOrCancelled` is asked between
/// files and while a download is paused (see Session.hpp). The source must outlive the payload.
Payload PayloadFor(const Source& s, Downloader* downloader);

/// "https://host/a/{channel}/" with the server channel -> "https://host/a/latest". Trailing '/' removed.
std::string ResolveBaseUrl(const std::string& url, const ServerChannel& ch);
/// <base>/<rel> with each part of rel percent-encoded (RFC 3986 unreserved characters kept).
std::string JoinUrl(const std::string& base, const std::string& rel);

/// A small body fetched over HTTP with the platform's transfer (our own client on Linux, WinHTTP on Windows) through a
/// temporary file. Refuses anything but https, or http to this computer.
bool FetchTextHttp(const std::string& url, std::string& body, std::string& err);
/// The transfer the downloader uses on this platform.
TransferFn PlatformTransfer();

}  // namespace okayinstall::app
