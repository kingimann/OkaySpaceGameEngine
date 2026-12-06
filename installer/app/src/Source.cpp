// Where the installer gets the release from (Source.hpp). Our own design.
#include "okayinstall/app/Source.hpp"

#include <system_error>

#include "okay/Core/FileCopy.hpp"   // okay::CopyFileOver: MinGW copy_file with overwrite_existing fails over an existing file
#include "okay/Core/StringUtil.hpp"
#include "okay/Crypto/Sha256.hpp"
#include "okayinstall/Durable.hpp"
#include "okayinstall/LongPath.hpp"   // SysPath / MakeDirs: paths over 260 characters on Windows (stage 8)
#include "LongPathForm.hpp"   // ListDir / WalkTree / RemoveAll / IsEmptyDir: folder walks safe past MAX_PATH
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

// The branding from a container: the JSON, then each picture it names (each checked as a PNG of the allowed size).
void BrandingFromContainer(const Container& c, LoadedBranding& b) {
    b = LoadedBranding();
    if (!c.Find(kBrandingName)) return;
    std::string text, why;
    if (!c.ReadText(kBrandingName, text, kMaxBrandingBytes, why) || !ParseBranding(text, b.branding, why)) { b.problem = why; return; }
    auto picture = [&](const std::string& name, int maxSide, const char* what, std::vector<std::uint8_t>& bytes) {
        if (name.empty()) return true;
        std::string t;
        if (!c.ReadText(name, t, kMaxBrandPngBytes, why)) return false;
        bytes.assign(t.begin(), t.end());
        return CheckBrandPng(bytes, maxSide, what, why);
    };
    if (!picture(b.branding.logo, kMaxLogoSide, "The logo", b.logoPng) ||
        !picture(b.branding.background, kMaxBackgroundSide, "The background", b.backgroundPng)) {
        b = LoadedBranding();
        b.problem = why;
        return;
    }
    b.has = true;
}

void BrandingFromFolder(const fs::path& folder, LoadedBranding& b) {
    b = LoadedBranding();
    std::error_code ec;
    if (!fs::is_regular_file(SysPath(folder / kBrandingName), ec)) return;
    std::string text, why;
    if (!ReadSmallFile(folder / kBrandingName, text, kMaxBrandingBytes, why) || !ParseBranding(text, b.branding, why)) { b.problem = why; return; }
    auto picture = [&](const std::string& name, int maxSide, const char* what, std::vector<std::uint8_t>& bytes) {
        if (name.empty()) return true;
        std::string t;
        if (!ReadSmallFile(folder / fs::u8path(name), t, kMaxBrandPngBytes, why)) return false;
        bytes.assign(t.begin(), t.end());
        return CheckBrandPng(bytes, maxSide, what, why);
    };
    if (!picture(b.branding.logo, kMaxLogoSide, "The logo", b.logoPng) ||
        !picture(b.branding.background, kMaxBackgroundSide, "The background", b.backgroundPng)) {
        b = LoadedBranding();
        b.problem = why;
        return;
    }
    b.has = true;
}

bool FromContainer(const fs::path& file, SourceKind kind, Source& out, std::string& err) {
    if (!out.container.Open(file, err)) return false;
    BrandingFromContainer(out.container, out.brand);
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
    BrandingFromFolder(folder, out.brand);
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
    MakeDirs(dir, ec);
    TransferRequest q;
    q.url = url;
    q.dest = dir / "body";
    q.part = PartPathFor(q.dest);
    const TransferResult r = PlatformTransfer()(q);
    bool ok = r.status == TransferStatus::Ok && ReadSmallFile(q.dest, body, kMaxManifestBytes, err);
    if (r.status != TransferStatus::Ok) err = "cannot download " + win::UrlForLog(url) + ": " + (r.message.empty() ? "failed" : r.message);
    okaylongpath::RemoveAll(dir, ec);
    return ok;
}

namespace {

// Online: <base>/install-manifest.json (pinned when `pin` is given), then LICENCE.txt when there is one.
bool FromOnline(const FindSourceInput& in, const std::string& url, const std::string& pin, Source& out, std::string& err) {
    const Options& o = in.options;
    const ServerChannel sc = ServerChannelFor(o.channel, o.lts);
    out.baseUrl = ResolveBaseUrl(url, sc);
    const std::string murl = JoinUrl(out.baseUrl, kManifestName);
    std::string why;
    if (!win::AllowedUrl(murl, why)) return Fail(err, "that address cannot be used: " + why);
    if (!in.fetchText) return Fail(err, "online installs are not available here");
    std::string text;
    if (!in.fetchText(murl, text, err)) return false;
    if (!pin.empty() && Sha256Of(text) != okay::str::LowerAscii(pin))
        return Fail(err, o.manifestSha256.empty() ? "the online manifest does not match the one this installer was built for (refused)"
                                                  : "the online manifest does not match --manifest-sha256 (refused)");
    if (!TakeManifest(text, win::UrlForLog(murl), out, err)) return false;
    std::string lic;
    std::string ignored;
    if (in.fetchText(JoinUrl(out.baseUrl, kLicenceName), lic, ignored)) out.licence = lic;
    out.kind = SourceKind::Online;
    out.where = win::UrlForLog(out.baseUrl);
    out.note = sc.note;
    return true;
}

}  // namespace

bool FindSource(const FindSourceInput& in, Source& out, std::string& err) {
    out = Source();
    const Options& o = in.options;
    std::error_code ec;
    if (!o.payload.empty()) {
        const fs::path p = fs::u8path(o.payload);
        if (fs::is_directory(SysPath(p), ec)) { if (!FromFolder(p, out, err)) return false; }
        else if (!fs::is_regular_file(SysPath(p), ec)) return Fail(err, "the payload " + o.payload + " was not found");
        else if (!FromContainer(p, SourceKind::ContainerFile, out, err)) return false;
    } else if (!o.sourceUrl.empty()) {
        // A branded online installer started with --source-url keeps its own look.
        LoadedBranding keep;
        Container probe;
        std::string why;
        if (!in.selfExe.empty() && probe.Open(in.selfExe, why)) BrandingFromContainer(probe, keep);
        if (!FromOnline(in, o.sourceUrl, o.manifestSha256, out, err)) return false;
        out.brand = std::move(keep);
    } else if (!in.selfExe.empty()) {
        std::string why;
        Container probe;
        if (probe.Open(in.selfExe, why)) {
            if (!probe.Find(kManifestName)) {
                // An online installer: the program, its branding and the address of the files (no files of its own).
                LoadedBranding b;
                BrandingFromContainer(probe, b);
                if (!b.has) return Fail(err, b.problem.empty() ? "the files built into this installer have no manifest" : "the installer's branding was refused: " + b.problem);
                if (b.branding.onlineUrl.empty()) return Fail(err, "this installer carries no files and no address to download them from");
                if (!FromOnline(in, b.branding.onlineUrl, b.branding.manifestSha256, out, err)) return false;
                out.brand = std::move(b);
                return true;
            }
            return FromContainer(in.selfExe, SourceKind::Embedded, out, err);
        }
        if (probe.Found()) return Fail(err, "the files built into this installer are damaged: " + why);
        const fs::path dir = in.selfExe.parent_path();
        if (fs::is_directory(SysPath(dir / "payload"), ec)) { if (!FromFolder(dir / "payload", out, err)) return false; }
        else if (fs::is_regular_file(SysPath(dir / "payload.okpk"), ec)) { if (!FromContainer(dir / "payload.okpk", SourceKind::ContainerFile, out, err)) return false; }
    }
    // No branding with the files: a branding next to the program (installer-branding.json and branding/) still applies.
    if (!out.brand.has && out.brand.problem.empty() && !in.selfExe.empty()) BrandingFromFolder(in.selfExe.parent_path(), out.brand);
    return true;   // a source, or none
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
                okay::CopyFileOver(SysPath(from), SysPath(dest), ec);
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
