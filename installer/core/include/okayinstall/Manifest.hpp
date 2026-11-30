#pragma once
// The install manifest: what a product version is made of (components, and every file with its size and SHA-256), its
// version and its release channel. Also the shape of the install record an install keeps in <root>/.okayinstall/.
//
// This EXTENDS the per-file list the release already publishes (install-manifest.json, schema 1, written by
// scripts/install_manifest.py and read by the launcher's Verify files, launcher/InstallVerify.cpp, through this reader).
// Schema 1 is read as it is: its "part" becomes the component ("editor" or "launcher"; without one, "editor" for Tools/
// and "launcher" for the rest, the script's rule), and the components are made from the parts (both required). Schema 2 adds the product, the channel and the component list:
//
//   { "schema": 2, "kind": "okay-install", "product": "okayspace", "name": "OkaySpace", "version": "2.905.0",
//     "channel": "stable",
//     "package": "OkaySpace-windows-v2.905.0.zip", "packageRoot": "OkaySpace-windows-v2.905.0/",   (optional)
//     "installFolder": "My Game",                                                                      (optional, stage 4)
//     "components": [ { "id": "editor", "name": "Editor", "description": "...", "required": true, "default": true } ],
//     "files": [ { "path": "Tools/OkayEngine.exe", "size": 123, "sha256": "<64 hex>", "component": "editor",
//                  "source": "OkayEngine.exe" } ] }                                                   (source optional)
//
// The install record is the same object with "kind": "okay-install-record", plus "scope" ("user" / "system"),
// "installedAt" and "selected" (the component ids that are installed; "files" then lists only their files).
//
// Everything read here is untrusted: every path is checked (SafePath.hpp), sizes and counts are capped, duplicate
// paths (compared without case, as Windows does) are refused, and every file must name a component that exists.
// Our own design; the JSON is read with the engine's strict reader (okay/Core/Json.hpp, RFC 8259).
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace okayinstall {

inline constexpr int kManifestSchema = 2;
inline constexpr std::size_t kMaxManifestBytes = 32u << 20;
inline constexpr std::size_t kMaxFiles = 200000;
inline constexpr std::size_t kMaxComponents = 256;
inline constexpr std::uint64_t kMaxFileBytes = 64ull << 30;

/// Release channels (owner request 2026-11-30: stable, beta and experimental). The release server's names are read as
/// aliases: "latest" and "lts" are stable; a test build ("dev", "test") is experimental.
enum class Channel { Stable, Beta, Experimental };
const char* ChannelName(Channel c);                         ///< "stable", "beta", "experimental"
bool ParseChannel(std::string_view text, Channel& out);     ///< false for anything unknown

enum class Scope { PerUser, AllUsers };
const char* ScopeName(Scope s);                             ///< "user", "system"
bool ParseScope(std::string_view text, Scope& out);

struct Component {
    std::string id;                    ///< [a-z0-9_-], 1 to 64 characters
    std::string name;                  ///< shown to people
    std::string description;
    bool required = false;             ///< always installed, cannot be removed by Modify
    bool selectedByDefault = true;
};

struct FileEntry {
    std::string path;                  ///< relative, forward slashes (SafePath.hpp IsSafeRelative)
    std::uint64_t size = 0;
    std::string sha256;                ///< 64 lower-case hex digits
    std::string component;             ///< a Component::id
    std::string source;                ///< where the payload finds it ("" = the same as path)
};

struct Manifest {
    int schema = kManifestSchema;      ///< as read (1 or 2); WriteManifest always writes schema 2
    std::string product;               ///< [a-z0-9_-]: the machine name, also the folder name under the index
    std::string displayName;
    std::string version;               ///< digits and dots, 1 to 4 numbers ("2.905.0", a test build "2.905.0.17")
    Channel channel = Channel::Stable;
    std::string package, packageRoot;  ///< optional: the release zip that holds the files (offline installs, repairs)
    /// Optional ("installFolder", stage 4): the default folder's name under the programs folder, one plain name without
    /// '/' (a game whose name has ':' or '?' still gets a folder Windows accepts). Empty: the display name (DefaultRoot).
    std::string installFolder;
    std::vector<Component> components;
    std::vector<FileEntry> files;

    const Component* FindComponent(std::string_view id) const;
    /// The files of the given components, in manifest order.
    std::vector<const FileEntry*> FilesOf(const std::set<std::string>& components) const;
    std::uint64_t BytesOf(const std::set<std::string>& components) const;
};

/// What an install keeps about itself in <root>/.okayinstall/record.json.
struct Record {
    Manifest manifest;                 ///< files: only those of `selected`
    Scope scope = Scope::PerUser;
    std::set<std::string> selected;    ///< installed component ids
    std::string installedAt;           ///< UTC, "2026-11-30T12:34:56Z"
};

/// Read a manifest (schema 1 or 2). False with a plain reason.
bool ParseManifest(std::string_view text, Manifest& out, std::string& err);
/// Write schema 2 (pretty-printed, stable order). Call ValidateManifest first; this does not check.
std::string WriteManifest(const Manifest& m);
/// Every rule ParseManifest applies, for a manifest built in code.
bool ValidateManifest(const Manifest& m, std::string& err);

bool ParseRecord(std::string_view text, Record& out, std::string& err);
std::string WriteRecord(const Record& r);

/// The components to install: every required one, plus `requested` (ids), or the default ones when `requested` is
/// empty and `useDefaults` is true. False with a reason for an unknown id.
bool ResolveSelection(const Manifest& m, const std::vector<std::string>& requested, bool useDefaults,
                      std::set<std::string>& out, std::string& err);

/// True for 1 to 4 dot-separated numbers of at most 9 digits each (stricter than okayver::ParseVersion, which also
/// takes a leading "v" and a "-dev" suffix). Versions are compared with okayver::CompareVersions
/// (shared/ProjectVersion.hpp), the launcher's and editor's one comparison.
bool IsVersionText(std::string_view v);

}  // namespace okayinstall
