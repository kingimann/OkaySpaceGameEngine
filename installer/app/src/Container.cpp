// The offline payload container (Container.hpp). Our own format and code; DEFLATE through the engine's own decoder
// (okay/Core/Inflate.hpp, written from RFC 1951).
#include "okayinstall/app/Container.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <system_error>

#include "okay/Core/Inflate.hpp"
#include "okay/Core/Json.hpp"
#include "okay/Core/StringUtil.hpp"
#include "okay/Crypto/Sha256.hpp"
#include "okayinstall/Durable.hpp"
#include "okayinstall/LongPath.hpp"   // SysPath / MakeDirs: paths over 260 characters on Windows (stage 8)
#include "okayinstall/SafePath.hpp"

namespace okayinstall::app {

namespace json = okay::json;

namespace {

struct FileCloser { void operator()(std::FILE* f) const { if (f) std::fclose(f); } };
using FilePtr = std::unique_ptr<std::FILE, FileCloser>;

FilePtr OpenRead(const fs::path& p) {
#ifdef _WIN32
    return FilePtr(_wfopen(SysPath(p).wstring().c_str(), L"rb"));
#else
    return FilePtr(std::fopen(p.c_str(), "rb"));
#endif
}
FilePtr OpenWrite(const fs::path& p) {
#ifdef _WIN32
    return FilePtr(_wfopen(SysPath(p).wstring().c_str(), L"wb"));
#else
    return FilePtr(std::fopen(p.c_str(), "wb"));
#endif
}

bool Seek(std::FILE* f, std::uint64_t at) {
#ifdef _WIN32
    return _fseeki64(f, (long long)at, SEEK_SET) == 0;
#else
    return fseeko(f, (off_t)at, SEEK_SET) == 0;
#endif
}

bool ReadAt(std::FILE* f, std::uint64_t at, void* buf, std::size_t n) {
    return Seek(f, at) && std::fread(buf, 1, n, f) == n;
}

std::uint64_t Le64(const unsigned char* p) {
    std::uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | p[i];
    return v;
}
void PutLe64(unsigned char* p, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) { p[i] = (unsigned char)(v & 0xff); v >>= 8; }
}

std::string Sha256Hex(const void* data, std::size_t n) {
    std::uint8_t d[32];
    okay::crypto::Sha256Hash(d, static_cast<const std::uint8_t*>(data), n);
    return HexOf(d, 32);
}

bool Fail(std::string& err, std::string why) { err = std::move(why); return false; }

std::uint32_t Le32(const unsigned char* p) { return std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8) | (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24); }

// A signed Windows program (Authenticode) carries its signature in the PE "attribute certificate table" at the END of the
// file, after anything appended to the program, and the signing tool first pads the file to a multiple of 8 bytes
// (Microsoft, "PE Format": the optional header's data directory entry 4, IMAGE_DIRECTORY_ENTRY_SECURITY, whose
// VirtualAddress is a FILE offset; "Attribute Certificate Table (Image Only)": 8-byte aligned). So a game developer who
// signs <Game>-Setup.exe moves our trailer away from the end. This finds that table: true with its file offset and the
// file offset of the directory entry, when the file is a PE whose certificate table ends exactly at the end of the file.
bool PeCertificateTable(std::FILE* f, std::uint64_t size, std::uint64_t& certAt, std::uint64_t& entryAt) {
    unsigned char mz[64];
    if (size < 512 || !ReadAt(f, 0, mz, sizeof mz) || mz[0] != 'M' || mz[1] != 'Z') return false;
    const std::uint64_t pe = Le32(mz + 0x3c);
    unsigned char h[24 + 2];
    if (pe + sizeof h > size || !ReadAt(f, pe, h, sizeof h) || std::memcmp(h, "PE\0\0", 4) != 0) return false;
    const unsigned magic = unsigned(h[24]) | (unsigned(h[25]) << 8);
    // The data directories start 96 (PE32, magic 0x10b) or 112 (PE32+, magic 0x20b) bytes into the optional header, which
    // follows the 4-byte signature and the 20-byte file header; NumberOfRvaAndSizes is the 4 bytes before them.
    const std::uint64_t opt = pe + 24;
    const std::uint64_t dirs = opt + (magic == 0x20b ? 112 : magic == 0x10b ? 96 : 0);
    if (dirs == opt) return false;
    unsigned char n[4], e[8];
    if (!ReadAt(f, dirs - 4, n, 4) || Le32(n) < 5 || !ReadAt(f, dirs + 4 * 8, e, 8)) return false;
    const std::uint64_t at = Le32(e), len = Le32(e + 4);
    if (at == 0 || len == 0 || at + len != size || at % 8 != 0) return false;
    certAt = at;
    entryAt = dirs + 4 * 8;
    return true;
}

bool CopyRange(std::FILE* in, std::uint64_t at, std::uint64_t n, std::FILE* out, okay::crypto::Sha256* sha, std::string& err,
               const std::function<bool()>& cancelled) {
    if (!Seek(in, at)) return Fail(err, "cannot seek in the payload");
    std::vector<unsigned char> buf(1u << 20);
    while (n > 0) {
        if (cancelled && cancelled()) return Fail(err, "cancelled");
        const std::size_t k = (std::size_t)std::min<std::uint64_t>(n, buf.size());
        if (std::fread(buf.data(), 1, k, in) != k) return Fail(err, "the payload ends too early");
        if (sha) sha->Update(buf.data(), k);
        if (std::fwrite(buf.data(), 1, k, out) != k) return Fail(err, "cannot write (is the disk full?)");
        n -= k;
    }
    return true;
}

}  // namespace

bool Container::Open(const fs::path& file, std::string& err) {
    *this = Container();
    file_ = file;
    std::error_code ec;
    std::uint64_t size = fs::file_size(SysPath(file), ec);   // the container's end (moved before a signature, below)
    if (ec) return Fail(err, "cannot read " + PathText(file) + ": " + ec.message());
    FilePtr f = OpenRead(file);
    if (!f) return Fail(err, "cannot open " + PathText(file));
    if (size < kTrailerBytes + 8) return Fail(err, "no payload in " + PathText(file));
    unsigned char t[kTrailerBytes];
    if (!ReadAt(f.get(), size - kTrailerBytes, t, kTrailerBytes)) return Fail(err, "cannot read " + PathText(file));
    if (std::memcmp(t, kContainerEnd, 8) != 0) {
        // Signed after building: the container ends before the certificate table, followed by at most 7 zero bytes of padding.
        std::uint64_t certAt = 0, entryAt = 0;
        bool moved = false;
        if (PeCertificateTable(f.get(), size, certAt, entryAt)) {
            for (std::uint64_t pad = 0; pad < 8 && !moved && certAt >= kTrailerBytes + 8 + pad; ++pad) {
                unsigned char z[8] = {};
                if (pad && (!ReadAt(f.get(), certAt - pad, z, (std::size_t)pad) || std::memcmp(z, "\0\0\0\0\0\0\0", (std::size_t)pad) != 0)) continue;
                if (ReadAt(f.get(), certAt - pad - kTrailerBytes, t, kTrailerBytes) && std::memcmp(t, kContainerEnd, 8) == 0) {
                    size = certAt - pad;
                    moved = true;
                }
            }
        }
        if (!moved) return Fail(err, "no payload in " + PathText(file));
    }
    found_ = true;   // from here on, a problem is a damaged payload
    length_ = Le64(t + 8);
    indexOffset_ = Le64(t + 16);
    const std::uint64_t indexSize = Le64(t + 24);
    const std::string indexSha = HexOf(t + 32, 32);
    if (length_ < 8 + kTrailerBytes || length_ > size) return Fail(err, "the payload's length is wrong");
    start_ = size - length_;
    const std::uint64_t indexLimit = length_ - kTrailerBytes;
    if (indexOffset_ < 8 || indexOffset_ > indexLimit || indexSize > indexLimit - indexOffset_ || indexSize > kMaxIndexBytes)
        return Fail(err, "the payload's index is outside it");
    char mark[8];
    if (!ReadAt(f.get(), start_, mark, 8) || std::memcmp(mark, kContainerStart, 8) != 0) return Fail(err, "the payload's start marker is missing");
    std::string index((std::size_t)indexSize, '\0');
    if (indexSize && !ReadAt(f.get(), start_ + indexOffset_, &index[0], index.size())) return Fail(err, "cannot read the payload's index");
    if (Sha256Hex(index.data(), index.size()) != indexSha) return Fail(err, "the payload's index does not match its SHA-256 (damaged)");

    json::Value root;
    std::string jerr;
    if (!json::Parse(index, root, &jerr) || !root.IsObject()) return Fail(err, "the payload's index is not valid JSON: " + jerr);
    const json::Value* fmt = root.Get("format");
    const json::Value* ver = root.Get("version");
    std::uint64_t v = 0;
    if (!fmt || !fmt->IsString() || fmt->string != "okpk" || !ver || !ver->AsIndex(v) || v != 1)
        return Fail(err, "the payload is not an OKPK version 1 container");
    const json::Value* arr = root.Get("entries");
    if (!arr || !arr->IsArray()) return Fail(err, "the payload's index has no entries");
    if (arr->array.size() > kMaxFiles + 16) return Fail(err, "the payload has too many entries");
    std::map<std::string, int> names;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> spans;
    for (const json::Value& ev : arr->array) {
        if (!ev.IsObject()) return Fail(err, "a payload entry is not an object");
        ContainerEntry e;
        const json::Value* n = ev.Get("name");
        const json::Value* m = ev.Get("method");
        const json::Value* h = ev.Get("sha256");
        const json::Value* o = ev.Get("offset");
        const json::Value* s = ev.Get("size");
        const json::Value* r = ev.Get("rawSize");
        if (!n || !n->IsString() || !m || !m->IsString() || !h || !h->IsString() || !o || !o->AsIndex(e.offset) || !s ||
            !s->AsIndex(e.size) || !r || !r->AsIndex(e.rawSize))
            return Fail(err, "a payload entry needs name, offset, size, rawSize, method and sha256");
        e.name = n->string;
        std::string why;
        if (!IsSafeRelative(e.name, &why)) return Fail(err, "payload entry \"" + e.name + "\": " + why);
        if (names[FoldNameCase(e.name)]++) return Fail(err, "payload entry \"" + e.name + "\" is there twice");
        if (!IsHex64(h->string)) return Fail(err, "payload entry \"" + e.name + "\" has no valid SHA-256");
        e.sha256 = okay::str::LowerAscii(h->string);
        if (m->string == "store") e.method = Method::Store;
        else if (m->string == "deflate") e.method = Method::Deflate;
        else return Fail(err, "payload entry \"" + e.name + "\" uses an unknown method \"" + m->string + "\"");
        if (e.method == Method::Store && e.size != e.rawSize) return Fail(err, "payload entry \"" + e.name + "\": a stored entry's sizes differ");
        if (e.method == Method::Deflate && (e.rawSize > kMaxDeflatedEntry || e.size > kMaxDeflatedEntry))
            return Fail(err, "payload entry \"" + e.name + "\" is too large to inflate");
        if (e.rawSize > kMaxFileBytes) return Fail(err, "payload entry \"" + e.name + "\" is too large");
        if (e.offset < 8 || e.offset > indexOffset_ || e.size > indexOffset_ - e.offset)
            return Fail(err, "payload entry \"" + e.name + "\" lies outside the payload's data");
        if (e.size) spans.emplace_back(e.offset, e.offset + e.size);
        entries_.push_back(std::move(e));
    }
    std::sort(spans.begin(), spans.end());
    for (std::size_t i = 1; i < spans.size(); ++i)
        if (spans[i].first < spans[i - 1].second) return Fail(err, "two payload entries overlap");
    return true;
}

const ContainerEntry* Container::Find(const std::string& name) const {
    const std::string l = FoldNameCase(name);   // as Windows compares names (stage 6, bug 4)
    for (const ContainerEntry& e : entries_)
        if (FoldNameCase(e.name) == l) return &e;
    return nullptr;
}

bool Container::Extract(const ContainerEntry& e, const fs::path& dest, std::string& err, const std::function<bool()>& cancelled) const {
    FilePtr in = OpenRead(file_);
    if (!in) return Fail(err, "cannot open " + PathText(file_));
    std::error_code ec;
    fs::remove(SysPath(dest), ec);
    bool ok = false;
    {
        FilePtr out = OpenWrite(dest);
        if (!out) return Fail(err, "cannot write " + PathText(dest));
        if (e.method == Method::Store) {
            okay::crypto::Sha256 sha;
            ok = CopyRange(in.get(), start_ + e.offset, e.size, out.get(), &sha, err, cancelled);
            if (ok) {
                std::uint8_t d[32];
                sha.Final(d);
                if (HexOf(d, 32) != e.sha256) ok = Fail(err, "\"" + e.name + "\" in the payload does not match its SHA-256");
            }
        } else {
            std::vector<std::uint8_t> packed((std::size_t)e.size), raw;
            if (e.size && !ReadAt(in.get(), start_ + e.offset, packed.data(), packed.size())) ok = Fail(err, "the payload ends too early");
            else {
                okay::inflate::Options op;
                op.maxOutput = (std::size_t)e.rawSize + 1;
                op.hint = (std::size_t)e.rawSize;
                std::size_t used = 0;
                std::string why;
                if (!okay::inflate::Raw(packed.data(), packed.size(), raw, op, used, why)) ok = Fail(err, "\"" + e.name + "\" cannot be inflated: " + why);
                else if (raw.size() != e.rawSize || used != packed.size()) ok = Fail(err, "\"" + e.name + "\" inflates to the wrong size");
                else if (Sha256Hex(raw.data(), raw.size()) != e.sha256) ok = Fail(err, "\"" + e.name + "\" in the payload does not match its SHA-256");
                else if (!raw.empty() && std::fwrite(raw.data(), 1, raw.size(), out.get()) != raw.size()) ok = Fail(err, "cannot write (is the disk full?)");
                else ok = true;
            }
        }
        if (ok && std::fflush(out.get()) != 0) ok = Fail(err, "cannot write (is the disk full?)");
    }
    if (!ok) fs::remove(SysPath(dest), ec);
    return ok;
}

bool Container::ReadText(const std::string& name, std::string& out, std::size_t maxBytes, std::string& err) const {
    const ContainerEntry* e = Find(name);
    if (!e) return Fail(err, "the payload has no " + name);
    if (e->rawSize > maxBytes) return Fail(err, name + " in the payload is too large");
    const fs::path tmp = fs::temp_directory_path() / ("okayinstall-" + RandomTag() + ".txt");
    if (!Extract(*e, tmp, err)) return false;
    const bool ok = ReadSmallFile(tmp, out, maxBytes, err);
    std::error_code ec;
    fs::remove(SysPath(tmp), ec);
    return ok;
}

Payload ContainerPayload(const Container& c) {
    Payload p;
    p.fetch = [&c](const FileEntry& f, const fs::path& dest, std::string& err) {
        const ContainerEntry* e = c.Find(f.path);
        if (!e) { err = "the payload has no \"" + f.path + "\""; return false; }
        return c.Extract(*e, dest, err);
    };
    return p;
}

bool CopyPrefix(const fs::path& from, std::uint64_t bytes, const fs::path& to, std::string& err) {
    FilePtr in = OpenRead(from);
    if (!in) return Fail(err, "cannot open " + PathText(from));
    std::error_code ec;
    MakeDirs(to.parent_path(), ec);
    // A signed installer: the copy ends before the certificate table, so its directory entry would point past the end.
    // Clear it in the copy (an unsigned program, as the program part was before signing) instead of leaving a broken one.
    std::uint64_t certAt = 0, entryAt = 0;
    const std::uint64_t size = fs::file_size(SysPath(from), ec);
    const bool clearCert = !ec && PeCertificateTable(in.get(), size, certAt, entryAt) && certAt >= bytes && entryAt + 8 <= bytes;
    bool ok;
    {
        FilePtr out = OpenWrite(to);
        if (!out) return Fail(err, "cannot write " + PathText(to));
        ok = CopyRange(in.get(), 0, bytes, out.get(), nullptr, err, {});
        if (ok && clearCert) {
            const unsigned char zero[8] = {};
            ok = Seek(out.get(), entryAt) && std::fwrite(zero, 1, 8, out.get()) == 8;
            if (!ok) err = "cannot write " + PathText(to);
        }
        ok = ok && std::fflush(out.get()) == 0;
    }
    if (!ok) fs::remove(SysPath(to), ec);
    return ok;
}

bool WriteContainer(const fs::path& outPath, const std::vector<WriteEntry>& entries, std::string& err, const fs::path& prefix,
                    const CompressFn& compress, const WriteProgressFn& progress) {
    std::error_code ec;
    MakeDirs(outPath.parent_path(), ec);
    const fs::path tmp = outPath.string() + kTempSuffix;
    bool ok = true;
    {
        FilePtr out = OpenWrite(tmp);
        if (!out) return Fail(err, "cannot write " + PathText(tmp));
        if (!prefix.empty()) {
            FilePtr in = OpenRead(prefix);
            const std::uint64_t n = fs::file_size(SysPath(prefix), ec);
            if (!in || ec) { fs::remove(SysPath(tmp), ec); return Fail(err, "cannot read " + PathText(prefix)); }
            if (!CopyRange(in.get(), 0, n, out.get(), nullptr, err, {})) { out.reset(); fs::remove(SysPath(tmp), ec); return false; }
        }
        std::uint64_t pos = 8;   // relative to the container's start
        if (std::fwrite(kContainerStart, 1, 8, out.get()) != 8) ok = Fail(err, "cannot write");
        json::Value list = json::Value::Arr();
        std::map<std::string, int> names;
        for (const WriteEntry& w : entries) {
            if (!ok) break;
            std::string why;
            if (!IsSafeRelative(w.name, &why)) { ok = Fail(err, "\"" + w.name + "\": " + why); break; }
            if (names[FoldNameCase(w.name)]++) { ok = Fail(err, "\"" + w.name + "\" is listed twice"); break; }
            FilePtr in = OpenRead(w.from);
            const std::uint64_t n = fs::file_size(SysPath(w.from), ec);
            if (!in || ec) { ok = Fail(err, "cannot read " + PathText(w.from)); break; }
            std::uint64_t written = n;
            const char* method = "store";
            std::string sha256;
            bool done = false;
            if (compress && n > 0 && n <= kMaxCompressedWrite) {
                std::vector<std::uint8_t> raw((std::size_t)n);
                if (std::fread(raw.data(), 1, raw.size(), in.get()) != raw.size()) { ok = Fail(err, "cannot read " + PathText(w.from)); break; }
                sha256 = Sha256Hex(raw.data(), raw.size());
                const std::vector<std::uint8_t> packed = compress(raw.data(), raw.size());
                const bool smaller = !packed.empty() && packed.size() < raw.size();
                const std::vector<std::uint8_t>& bytes = smaller ? packed : raw;
                if (!bytes.empty() && std::fwrite(bytes.data(), 1, bytes.size(), out.get()) != bytes.size()) { ok = Fail(err, "cannot write (is the disk full?)"); break; }
                written = bytes.size();
                method = smaller ? "deflate" : "store";
                done = true;
            }
            if (!done) {
                okay::crypto::Sha256 sha;
                if (!CopyRange(in.get(), 0, n, out.get(), &sha, err, {})) { ok = false; break; }
                std::uint8_t d[32];
                sha.Final(d);
                sha256 = HexOf(d, 32);
            }
            json::Value e = json::Value::Obj();
            e.Set("name", json::Value::Str(w.name));
            e.Set("offset", json::Value::Num(double(pos)));
            e.Set("size", json::Value::Num(double(written)));
            e.Set("rawSize", json::Value::Num(double(n)));
            e.Set("method", json::Value::Str(method));
            e.Set("sha256", json::Value::Str(sha256));
            list.Push(std::move(e));
            pos += written;
            if (progress) progress(list.array.size(), entries.size(), w.name);
        }
        if (ok) {
            json::Value root = json::Value::Obj();
            root.Set("format", json::Value::Str("okpk"));
            root.Set("version", json::Value::Num(1));
            root.Set("entries", std::move(list));
            const std::string index = json::Write(root, 1);
            unsigned char t[kTrailerBytes];
            std::memcpy(t, kContainerEnd, 8);
            PutLe64(t + 8, pos + index.size() + kTrailerBytes);
            PutLe64(t + 16, pos);
            PutLe64(t + 24, index.size());
            std::uint8_t d[32];
            okay::crypto::Sha256Hash(d, reinterpret_cast<const std::uint8_t*>(index.data()), index.size());
            std::memcpy(t + 32, d, 32);
            if (std::fwrite(index.data(), 1, index.size(), out.get()) != index.size() ||
                std::fwrite(t, 1, kTrailerBytes, out.get()) != kTrailerBytes || std::fflush(out.get()) != 0)
                ok = Fail(err, "cannot write (is the disk full?)");
        }
    }
    if (!ok) { fs::remove(SysPath(tmp), ec); return false; }
    fs::rename(SysPath(tmp), SysPath(outPath), ec);
    if (ec) { fs::remove(SysPath(tmp), ec); return Fail(err, "cannot rename to " + PathText(outPath)); }
    return true;
}

}  // namespace okayinstall::app
