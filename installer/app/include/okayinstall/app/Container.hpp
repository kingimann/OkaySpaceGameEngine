#pragma once
// The offline payload container ("OKPK", version 1): the files of a release in one file, either on its own
// ("payload.okpk" next to the installer) or appended to OkayInstaller.exe (an offline installer is the program with the
// container after it; Windows runs the program part and ignores the rest). Our own simple format, documented in
// docs/engine/okayinstaller_app.md ("The payload container"). Not zip: the repository's zip reader (engine/src/Render/
// ZipLite.hpp) reads the whole archive into memory and has no ZIP64, which does not fit a release of several hundred MB.
//
//   offset S (the container's start; S = file size - L):
//     "OKPKDATA"                          8 bytes, the start marker
//     entry bytes, back to back           each entry stored as it is, or raw DEFLATE (RFC 1951)
//     the index                           UTF-8 JSON, see below
//     the trailer, 64 bytes:
//        "OKPKEND1"                       8 bytes
//        L                                u64 little-endian: the container's length, from the start marker to the
//                                         trailer's end (so it can be appended to anything without rewriting offsets)
//        indexOffset, indexSize           u64 little-endian each, relative to S
//        SHA-256 of the index             32 bytes
//
//   index: { "format": "okpk", "version": 1,
//            "entries": [ { "name": "install-manifest.json", "offset": 8, "size": 1234, "rawSize": 1234,
//                           "method": "store" | "deflate", "sha256": "<64 hex of the raw bytes>" } ] }
//
// Reading is strict, because the file is untrusted: the trailer must fit, the index's SHA-256 must match, every entry
// must lie between the start marker and the index, entries may not overlap, names follow the manifest path rules
// (SafePath.hpp IsSafeRelative), no two names are equal ignoring case, and an entry's bytes must give exactly rawSize
// bytes with the given SHA-256 (DEFLATE through the engine's own decoder, okay/Core/Inflate.hpp, capped at rawSize).
// Stored entries are copied in 1 MiB pieces, so a 1 GB release never sits in memory; a deflated entry is inflated in
// memory (at most kMaxDeflatedEntry).
//
// The writer here stores entries, or deflates them through a compressor the caller passes (the editor passes the engine's);
// scripts/okayinstaller_pack.py writes the same format with Python's zlib.
// Our own design, written from RFC 1951 for the method and nothing else.
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "okayinstall/Common.hpp"
#include "okayinstall/Operations.hpp"

namespace okayinstall::app {

inline constexpr const char* kContainerStart = "OKPKDATA";
inline constexpr const char* kContainerEnd = "OKPKEND1";
inline constexpr std::size_t kTrailerBytes = 64;
inline constexpr std::size_t kMaxIndexBytes = 64u << 20;
inline constexpr std::uint64_t kMaxDeflatedEntry = 512ull << 20;
/// The writer compresses entries up to this size only (a whole entry and the encoder's tables sit in memory: about five times
/// its size); larger ones are stored. Game data that large is usually compressed already.
inline constexpr std::uint64_t kMaxCompressedWrite = 64ull << 20;
/// The manifest's name inside a container and inside a payload folder.
inline constexpr const char* kManifestName = "install-manifest.json";
/// The licence text's name (optional; the installer shows a short default when there is none).
inline constexpr const char* kLicenceName = "LICENCE.txt";

enum class Method { Store, Deflate };

struct ContainerEntry {
    std::string name;
    std::uint64_t offset = 0, size = 0, rawSize = 0;   ///< offset relative to the container's start
    Method method = Method::Store;
    std::string sha256;
};

class Container {
public:
    /// Open `file` and find a container at its end. False with a reason (none there, or a damaged one: `found` tells).
    bool Open(const fs::path& file, std::string& err);
    bool Found() const { return found_; }
    const fs::path& File() const { return file_; }
    /// Where the container starts in the file (the program's own bytes end here when it is appended to one).
    std::uint64_t Start() const { return start_; }
    const std::vector<ContainerEntry>& Entries() const { return entries_; }
    const ContainerEntry* Find(const std::string& name) const;
    /// Write an entry's raw bytes to `dest` (replaced), checking its size and SHA-256. False with a reason.
    bool Extract(const ContainerEntry& e, const fs::path& dest, std::string& err, const std::function<bool()>& cancelled = {}) const;
    /// A small entry (at most `maxBytes`) as text.
    bool ReadText(const std::string& name, std::string& out, std::size_t maxBytes, std::string& err) const;

private:
    fs::path file_;
    bool found_ = false;
    std::uint64_t start_ = 0, length_ = 0, indexOffset_ = 0;
    std::vector<ContainerEntry> entries_;
};

/// The core's payload (Operations.hpp) over an open container: each file is the entry named by its path in the install
/// (a manifest's "source" is the launcher's name for a program in the release server's version folder; payloads ignore it).
/// The container must outlive the payload.
Payload ContainerPayload(const Container& c);

struct WriteEntry {
    std::string name;
    fs::path from;          ///< a file on the disk
};
/// Raw DEFLATE (RFC 1951) of a whole entry. The installer library has no compressor of its own: the editor passes the
/// engine's (okay::ImageWrite::Deflate, our own LZ77 + Huffman encoder).
using CompressFn = std::function<std::vector<std::uint8_t>(const std::uint8_t* data, std::size_t size)>;
/// Called after each entry is written: (entries done, entries in all, the entry's name).
using WriteProgressFn = std::function<void(std::size_t done, std::size_t total, const std::string& name)>;
/// Write a container to `out`, or appended to a copy of `prefix` when it is not empty (an offline installer: prefix = the
/// installer program). Entries are stored; with `compress`, an entry of at most kMaxDeflatedEntry bytes is deflated when
/// that makes it smaller (the reader inflates and checks it). False with a reason.
bool WriteContainer(const fs::path& out, const std::vector<WriteEntry>& entries, std::string& err, const fs::path& prefix = {},
                    const CompressFn& compress = {}, const WriteProgressFn& progress = {});

/// Copy the first `bytes` bytes of `from` to `to` (the program without its payload, for the maintenance copy).
bool CopyPrefix(const fs::path& from, std::uint64_t bytes, const fs::path& to, std::string& err);

}  // namespace okayinstall::app
