// Where the installer gets the release from (Source.hpp). Our own design.
#include "okayinstall/app/Source.hpp"

#include <system_error>

#include "okay/Crypto/Sha256.hpp"
#include "okayinstall/Durable.hpp"
#include "okayinstall/SafePath.hpp"
#include "okayinstall/win/WinHttp.hpp"   // AllowedUrl (pure, built on every platform), WinHttpTransfer on Windows

namespace okayinstall::app {

namespace {

bool Fail(std::string& err, std::string why) { err = std::move(why); return false; }

std::string Sha256Of(const std::string& text) {
    std::uint8_t d[32];
    okay::crypto::Sha256Hash(d, reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
    return HexOf(d, 32);
}

bool TakeManifest(const std::string& text, const std::string& where, Source& out, std::string& err) {
    std::string why;
    if (!ParseManifest(text, out.manifest, why)) return Fail(err, "the manifest in " + where + " is not valid: " + why);
    out.manifestSha256 = Sha256Of(text);
    return true;
}

bool FromContainer(const fs::path& file, SourceKind kind, Source& out, std::string& err) {
    if (!out.container.Open(file, err)) return false;
    std::string text;
    if (!out.container.ReadText(kManifestName, text, kMaxManifestBytes, err)) return false;
    if (!TakeManifest(text, PathText(file), out, err)) return false;
    std::string lic, ignored;
    if (out.container.Find(kLicenceName) && out.container.ReadText(kLicenceName, lic, 1u << 20, ignored)) out.licence = lic;
    out.kind = kind;
    out.where = PathText(file);
    return true;
}

bool FromFolder(const fs::path& folder, Source& out, std::string& err) {
    std::string text;
    if (!ReadSmallFile(folder / kManifestName, text, kMaxManifestBytes, err)) return Fail(err, "no " + std::string(kManifestName) + " in " + PathText(folder));
    if (!TakeManifest(text, PathText(folder), out, err)) return false;
    std::string lic, ignored;
    if (ReadSmallFile(folder / kLicenceName, lic, 1u << 20, ignored)) out.licence = lic;
    out.kind = SourceKind::Folder;
    out.folder = folder;
    out.where = PathText(folder);
    return true;
}

}  // namespace

const char* SourceKindName(SourceKind k) {
    switch (k) {
        case SourceKind::None: return "none";
        case SourceKind::Embedded: return "built in";
        case SourceKind::ContainerFile: return "payload file";
        case SourceKind::Folder: return "payload folder";
        case SourceKind::Online: return "online";
    }
    return "none";
}

const char* DefaultLicenceText() {
    return "OkaySpace licence\n"
           "\n"
           "This installer did not come with its own licence file (LICENCE.txt), so this short text stands in for it.\n"
           "\n"
           "OkaySpace is provided as it is, without warranty of any kind. You may install and use it on your own computers.\n"
           "The parts written by others, and their licences, are listed in THIRD_PARTY_NOTICES.txt in the install folder.\n"
           "\n"
           "The installer only changes the files it installs. Your projects, settings and other files are never changed or removed.\n";
}

std::string ResolveBaseUrl(const std::string& url, const ServerChannel& ch) {
    std::string u = url;
    const std::string key = "{channel}";
    for (std::size_t at = u.find(key); at != std::string::npos; at = u.find(key, at + ch.name.size())) u.replace(at, key.size(), ch.name);
    while (!u.empty() && u.back() == '/') u.pop_back();
    return u;
}

std::string JoinUrl(const std::string& base, const std::string& rel) {
    static const char* hex = "0123456789ABCDEF";
    std::string out = base + "/";
    for (unsigned char c : rel) {
        const bool keep = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.' ||
                          c == '_' || c == '~' || c == '/';
        if (keep) out += char(c);
        else { out += '%'; out += hex[c >> 4]; out += hex[c & 15]; }
    }
    return out;
}

TransferFn PlatformTransfer() {
#ifdef _WIN32
    return win::WinHttpTransfer();
#else
    return HttpTransfer();
#endif
}

bool FetchTextHttp(const std::string& url, std::string& body, std::string& err) {
    std::string why;
    if (!win::AllowedUrl(url, why)) return Fail(err, why);
    const fs::path dir = fs::temp_directory_path() / ("okayinstall-fetch-" + RandomTag());
    std::error_code ec;
    fs::create_directories(dir, ec);
    TransferRequest q;
    q.url = url;
    q.dest = dir / "body";
    q.part = PartPathFor(q.dest);
    const TransferResult r = PlatformTransfer()(q);
    bool ok = r.status == TransferStatus::Ok && ReadSmallFile(q.dest, body, kMaxManifestBytes, err);
    if (r.status != TransferStatus::Ok) err = "cannot download " + win::UrlForLog(url) + ": " + (r.message.empty() ? "failed" : r.message);
    fs::remove_all(dir, ec);
    return ok;
}

bool FindSource(const FindSourceInput& in, Source& out, std::string& err) {
    out = Source();
    const Options& o = in.options;
    const ServerChannel sc = ServerChannelFor(o.channel, o.lts);
    std::error_code ec;
    if (!o.payload.empty()) {
        const fs::path p = fs::u8path(o.payload);
        if (fs::is_directory(p, ec)) return FromFolder(p, out, err);
        if (!fs::is_regular_file(p, ec)) return Fail(err, "the payload " + o.payload + " was not found");
        return FromContainer(p, SourceKind::ContainerFile, out, err);
    }
    if (!o.sourceUrl.empty()) {
        out.baseUrl = ResolveBaseUrl(o.sourceUrl, sc);
        const std::string murl = JoinUrl(out.baseUrl, kManifestName);
        std::string why;
        if (!win::AllowedUrl(murl, why)) return Fail(err, "that address cannot be used: " + why);
        if (!in.fetchText) return Fail(err, "online installs are not available here");
        std::string text;
        if (!in.fetchText(murl, text, err)) return false;
        if (!o.manifestSha256.empty() && Sha256Of(text) != o.manifestSha256)
            return Fail(err, "the online manifest does not match --manifest-sha256 (refused)");
        if (!TakeManifest(text, win::UrlForLog(murl), out, err)) return false;
        std::string lic;
        std::string ignored;
        if (in.fetchText(JoinUrl(out.baseUrl, kLicenceName), lic, ignored)) out.licence = lic;
        out.kind = SourceKind::Online;
        out.where = win::UrlForLog(out.baseUrl);
        out.note = sc.note;
        return true;
    }
    if (!in.selfExe.empty()) {
        std::string why;
        Container probe;
        if (probe.Open(in.selfExe, why)) return FromContainer(in.selfExe, SourceKind::Embedded, out, err);
        if (probe.Found()) return Fail(err, "the files built into this installer are damaged: " + why);
        const fs::path dir = in.selfExe.parent_path();
        if (fs::is_directory(dir / "payload", ec)) return FromFolder(dir / "payload", out, err);
        if (fs::is_regular_file(dir / "payload.okpk", ec)) return FromContainer(dir / "payload.okpk", SourceKind::ContainerFile, out, err);
    }
    return true;   // no source
}

Payload PayloadFor(const Source& s, Downloader* downloader) {
    switch (s.kind) {
        case SourceKind::Embedded:
        case SourceKind::ContainerFile: return ContainerPayload(s.container);
        case SourceKind::Folder: {
            Payload p;   // the files at their install paths (a release folder as build-windows-dist.sh lays it out)
            const fs::path folder = s.folder;
            p.fetch = [folder](const FileEntry& f, const fs::path& dest, std::string& err) {
                const fs::path from = ResolveInside(folder, f.path, &err);
                if (from.empty()) return false;
                std::error_code ec;
                fs::copy_file(from, dest, fs::copy_options::overwrite_existing, ec);
                if (ec) { err = "cannot copy " + PathText(from) + ": " + ec.message(); return false; }
                return true;
            };
            return p;
        }
        case SourceKind::Online: {
            Payload p;
            const std::string base = s.baseUrl;
            p.fetch = [base, downloader](const FileEntry& f, const fs::path& dest, std::string& err) {
                if (!downloader) { err = "no downloader"; return false; }
                DownloadItem it;
                it.url = JoinUrl(base, f.path);
                it.sha256 = f.sha256;
                it.size = f.size;
                it.dest = dest;
                const DownloadReport r = downloader->Run({it});
                if (r.AllDone()) return true;
                err = r.paused ? "paused" : (r.errors.empty() || r.errors[0].empty() ? "download failed" : r.errors[0]);
                return false;
            };
            return p;
        }
        case SourceKind::None: break;
    }
    return Payload();
}

}  // namespace okayinstall::app
