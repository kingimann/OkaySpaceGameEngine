#pragma once
// ---------------------------------------------------------------------------
// IncidentLog.hpp : OkayAntiCheat's evidence log, one record per incident (docs/online/okay_anticheat.md, section 12,
// round D5).
//
// An incident is one enforcement decision (Enforcement.hpp) with the rule, the level, why, and the detector's minimal
// evidence. Records are JSON lines in a local file, each with:
//   * "prev": the hash of the record before it and "hash": SHA-256 of this record without its hash, so a record that was
//     changed, removed or reordered breaks the chain (VerifyChain finds the first bad line);
//   * "mac" (optional): HMAC-SHA256 of the same bytes under the server's incident key (OKAY_AC_INCIDENT_KEY), so a record
//     cannot be forged by someone who can write the file but does not hold the key.
// Caps: a record is at most kMaxRecordBytes (evidence is cut first), the file is rotated at maxFileBytes keeping one old
// file, and rotated files older than retentionDays are deleted (Purge). Players appear only as the pseudonym the caller
// passes (the server's salted tag), never a name, address or account id.
//
// The same record goes to OkayBackend's ac_incidents table (docs/sql/anticheat_incidents.sql) through InsertRequest:
// only a report-server account may insert, only admins may read, and rows are purged after 90 days.
//
// Written for OkayAntiCheat from the design document, FIPS 180-4 and RFC 2104; no outside code.
// ---------------------------------------------------------------------------
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "AntiCheatBackend.hpp"   // backend::Request, JStr, Text
#include "Enforcement.hpp"
#include "okay/Crypto/Sha256.hpp"

namespace okayac {

struct Incident {
    std::uint64_t seq = 0;
    std::int64_t unixTime = 0;
    std::string game, build, server;   // ids, not secrets
    std::string subject;               // a pseudonym (salted tag); never a name, address or account id
    std::string rule, category, source, level, why;
    int severity = 1;
    bool devtool = false;
    double banHours = 0.0;
    std::uint64_t packVersion = 0;
    std::string evidence;              // the detector's minimal evidence (already redacted)
    std::string prev, hash, mac;       // filled in by IncidentLog::Append
};

namespace incident_detail {
// Printable ASCII only; long token-like runs (keys, tokens) cut; at most `cap` characters.
inline std::string Clean(const std::string& s, std::size_t cap) {
    std::string o;
    std::size_t run = 0;
    for (char c : s) {
        if (o.size() >= cap) break;
        const unsigned char u = (unsigned char)c;
        if (u < 0x20 || u > 0x7e) { o += '?'; run = 0; continue; }
        const bool tok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_' || c == '+' || c == '/';
        run = tok ? run + 1 : 0;
        if (run == 97) { o += "[cut]"; continue; }   // longer than a SHA-256 in hex (64): not evidence we write
        if (run > 97) continue;
        o += c;
    }
    return o;
}
inline std::string IsoTime(std::int64_t t) {
    std::time_t tt = (std::time_t)t;
    std::tm g{};
#if defined(_WIN32)
    gmtime_s(&g, &tt);
#else
    gmtime_r(&tt, &g);
#endif
    char b[32];
    std::strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%SZ", &g);
    return b;
}
} // namespace incident_detail

// The record's JSON without "hash" and "mac" (what they are computed over), in a fixed key order.
inline std::string IncidentBody(const Incident& i) {
    using backend::JStr;
    char hours[32];
    std::snprintf(hours, sizeof hours, "%.2f", i.banHours);
    return "{\"v\":1,\"seq\":" + std::to_string(i.seq) + ",\"t\":" + JStr(incident_detail::IsoTime(i.unixTime)) +
           ",\"game\":" + JStr(i.game) + ",\"build\":" + JStr(i.build) + ",\"server\":" + JStr(i.server) +
           ",\"subject\":" + JStr(i.subject) + ",\"rule\":" + JStr(i.rule) + ",\"category\":" + JStr(i.category) +
           ",\"severity\":" + std::to_string(i.severity) + ",\"devtool\":" + (i.devtool ? "true" : "false") +
           ",\"source\":" + JStr(i.source) + ",\"level\":" + JStr(i.level) + ",\"ban_hours\":" + hours +
           ",\"why\":" + JStr(i.why) + ",\"pack\":" + std::to_string(i.packVersion) + ",\"evidence\":" + JStr(i.evidence) +
           ",\"prev\":" + JStr(i.prev) + "}";
}

// Build an incident from a decision (the caller fills game / build / server / pack and the time).
inline Incident MakeIncident(const RuleFinding& f, const Decision& d, const std::string& pseudonym) {
    Incident i;
    i.subject = pseudonym;
    i.rule = d.rule;
    i.category = CategoryName(d.category);
    i.severity = d.severity;
    i.devtool = d.devtool;
    i.source = SourceName(f.source);
    i.level = LevelName(d.level);
    i.why = d.WhyText();
    i.banHours = d.banHours;
    i.evidence = f.evidence;
    return i;
}

class IncidentLog {
public:
    struct Limits {
        std::size_t maxRecordBytes = 2048;     // one JSON line, all included
        std::size_t maxEvidenceChars = 1024;
        std::uintmax_t maxFileBytes = 1u << 20; // rotate past this (one old file kept: <path>.1)
        int retentionDays = 30;                // rotated files older than this are deleted
    };
    static constexpr std::size_t kMaxRecordBytes = 4096;   // hard ceiling whatever Limits say

    IncidentLog() = default;
    IncidentLog(std::string path, Limits lim, std::string macKey = std::string())
        : path_(std::move(path)), lim_(lim), key_(std::move(macKey)) {
        if (lim_.maxRecordBytes > kMaxRecordBytes) lim_.maxRecordBytes = kMaxRecordBytes;
        ResumeChain();
    }
    ~IncidentLog() { if (!key_.empty()) Wipe(&key_[0], key_.size()); }

    // Append one record (chained, capped); returns the line written ("" when there is no file, or it could not be written:
    // the record is still returned in `out` if given).
    std::string Append(Incident i, Incident* out = nullptr) {
        i.seq = ++seq_;
        i.prev = last_;
        i.game = incident_detail::Clean(i.game, 64); i.build = incident_detail::Clean(i.build, 64);
        i.server = incident_detail::Clean(i.server, 64); i.subject = incident_detail::Clean(i.subject, 64);
        i.rule = incident_detail::Clean(i.rule, 64); i.why = incident_detail::Clean(i.why, 600);
        i.evidence = incident_detail::Clean(i.evidence, lim_.maxEvidenceChars);
        std::string body = IncidentBody(i);
        // Over the record cap: cut the evidence, then the explanation, until it fits.
        while (body.size() + 160 > lim_.maxRecordBytes && (!i.evidence.empty() || !i.why.empty())) {
            if (!i.evidence.empty()) i.evidence = i.evidence.size() > 64 ? i.evidence.substr(0, i.evidence.size() / 2) + "[cut]" : std::string();
            else i.why = i.why.size() > 64 ? i.why.substr(0, i.why.size() / 2) + "[cut]" : std::string();
            body = IncidentBody(i);
        }
        i.hash = Sha256Hex(body);
        if (!key_.empty()) i.mac = Mac(body);
        const std::string line = body.substr(0, body.size() - 1) + ",\"hash\":\"" + i.hash + "\"" +
                                 (i.mac.empty() ? std::string() : ",\"mac\":\"" + i.mac + "\"") + "}";
        last_ = i.hash;
        if (out) *out = i;
        ++written_;
        if (path_.empty()) return line;
        Rotate(line.size() + 1);
        std::ofstream f(fs::u8path(path_), std::ios::app | std::ios::binary);
        if (!f) return std::string();
        f << line << "\n";
        return f ? line : std::string();
    }

    // Delete the rotated file when it is older than the retention period. Returns true when something was deleted.
    bool Purge(std::time_t now = std::time(nullptr)) {
        if (path_.empty() || lim_.retentionDays <= 0) return false;
        const fs::path old = fs::u8path(path_ + ".1");
        std::error_code ec;
        if (!fs::exists(old, ec)) return false;
        const auto ft = fs::last_write_time(old, ec);
        if (ec) return false;
        const auto age = fs::file_time_type::clock::now() - ft;
        (void)now;
        if (age < std::chrono::hours(24) * lim_.retentionDays) return false;
        return fs::remove(old, ec);
    }

    // Check a log's text: every line parses, its hash matches its body, and its prev is the previous line's hash (the first
    // line may continue an older, rotated file). With `macKey`, every line's mac must verify too. `bad` = first bad line (1-based).
    static bool VerifyChain(const std::string& text, std::size_t* bad = nullptr, const std::string& macKey = std::string()) {
        std::size_t pos = 0, lineNo = 0;
        std::string prev;
        while (pos < text.size()) {
            std::size_t nl = text.find('\n', pos);
            if (nl == std::string::npos) nl = text.size();
            const std::string line = text.substr(pos, nl - pos);
            pos = nl + 1;
            if (line.empty()) continue;
            ++lineNo;
            std::string body, hash, mac, linePrev;
            if (!Split(line, body, hash, mac) || Sha256Hex(body) != hash || !Field(body, "prev", linePrev) ||
                (lineNo > 1 && linePrev != prev) ||
                (!macKey.empty() && !okay::account::detail::SecureEquals(mac, MacWith(macKey, body)))) {
                if (bad) *bad = lineNo;
                return false;
            }
            prev = hash;
        }
        return true;
    }

    const std::string& LastHash() const { return last_; }
    std::uint64_t Written() const { return written_; }
    const std::string& Path() const { return path_; }

    // OkayBackend: the insert of one incident into ac_incidents (docs/sql/anticheat_incidents.sql), sent with the game
    // server's own session. The row carries the hash chain, so an admin can check it against the server's file.
    static backend::Request InsertRequest(const Incident& i) {
        using backend::JStr;
        backend::Request r;
        r.method = "POST";
        r.path = "/rest/v1/ac_incidents";
        r.header = "Prefer: return=minimal";
        char hours[32];
        std::snprintf(hours, sizeof hours, "%.2f", i.banHours);
        r.body = "{\"game\":" + JStr(i.game) + ",\"server_id\":" + JStr(i.server) + ",\"subject\":" + JStr(i.subject) +
                 ",\"rule\":" + JStr(i.rule) + ",\"category\":" + JStr(i.category) + ",\"severity\":" + std::to_string(i.severity) +
                 ",\"devtool\":" + (i.devtool ? "true" : "false") + ",\"source\":" + JStr(i.source) + ",\"level\":" + JStr(i.level) +
                 ",\"ban_hours\":" + hours + ",\"why\":" + JStr(i.why) + ",\"pack_version\":" + std::to_string(i.packVersion) +
                 ",\"evidence\":" + JStr(i.evidence) + ",\"record_hash\":" + JStr(i.hash) + ",\"prev_hash\":" + JStr(i.prev) + "}";
        return r;
    }

private:
    static std::string MacWith(const std::string& key, const std::string& body) {
        std::uint8_t d[32];
        okay::crypto::HmacSha256Mac(d, reinterpret_cast<const std::uint8_t*>(key.data()), key.size(),
                                    reinterpret_cast<const std::uint8_t*>(body.data()), body.size());
        return ToHex(d, 32);
    }
    std::string Mac(const std::string& body) const { return MacWith(key_, body); }
    // A written line is body-without-closing-brace + ,"hash":"..."[,"mac":"..."] + "}".
    static bool Split(const std::string& line, std::string& body, std::string& hash, std::string& mac) {
        const std::size_t h = line.rfind(",\"hash\":\"");
        if (h == std::string::npos || line.size() < h + 9 + 64 + 2) return false;
        hash = line.substr(h + 9, 64);
        std::string rest = line.substr(h + 9 + 64);
        if (rest.rfind("\",\"mac\":\"", 0) == 0 && rest.size() == 9 + 64 + 2) mac = rest.substr(9, 64);
        else if (rest != "\"}") return false;
        body = line.substr(0, h) + "}";
        return true;
    }
    static bool Field(const std::string& body, const char* name, std::string& out) {
        const std::string k = std::string(",\"") + name + "\":\"";
        const std::size_t a = body.rfind(k);
        if (a == std::string::npos) return false;
        const std::size_t b = body.find('"', a + k.size());
        if (b == std::string::npos) return false;
        out = body.substr(a + k.size(), b - a - k.size());
        return true;
    }
    // Pick the chain up where the file left it (after a restart).
    void ResumeChain() {
        if (path_.empty()) return;
        std::ifstream f(fs::u8path(path_), std::ios::binary);
        std::string line, lastLine;
        while (std::getline(f, line)) if (!line.empty()) lastLine = line;
        std::string body, hash, mac, seq;
        if (!lastLine.empty() && Split(lastLine, body, hash, mac)) {
            last_ = hash;
            const std::size_t a = body.find("\"seq\":");
            if (a != std::string::npos) seq_ = std::strtoull(body.c_str() + a + 6, nullptr, 10);
        }
    }
    void Rotate(std::size_t adding) {
        std::error_code ec;
        const fs::path p = fs::u8path(path_);
        const auto sz = fs::file_size(p, ec);
        if (ec || sz + adding <= lim_.maxFileBytes) return;
        const fs::path old = fs::u8path(path_ + ".1");
        fs::remove(old, ec);
        fs::rename(p, old, ec);
    }
    std::string path_;
    Limits lim_;
    std::string key_;
    std::string last_;
    std::uint64_t seq_ = 0, written_ = 0;
};

} // namespace okayac
