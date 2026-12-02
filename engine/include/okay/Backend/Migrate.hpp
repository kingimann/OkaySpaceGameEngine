// OkayBackend: copying files from one provider's Storage to another's (docs/platform/okay_backend.md, sections 8 and 20).
// What `okay backend migrate storage --from supabase --to aws` runs (tools/okay-cli/Backend.cpp).
//
// The rules it keeps:
//   - it never deletes or changes anything on the source: only List and Read are called on it;
//   - every copy is checked: the object is read back from the destination and its SHA-256 must equal the source's;
//   - it can be stopped and run again: each checked copy is written to a journal file ("<sha256> <bucket>/<path>", one line
//     each, flushed at once), and a rerun skips what the journal lists;
//   - a dry run lists and counts, and copies nothing.
// Files are copied one at a time through memory (the largest, the installer, is a few hundred MB).
//
// Our own code, written from the Storage interface (okay/Backend/Storage.hpp). SHA-256 is the engine's one (okay/Crypto/Sha256.hpp).
// Header-only and free of <mutex> / <thread> (CLAUDE.md rule 21a).
#pragma once

#include "okay/Backend/Aws.hpp"       // aws::sigv4::Sha256Hex, aws::sigv4::UriEncode
#include "okay/Backend/Storage.hpp"
#include "okay/Core/Json.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace okay::backend::migrate {

/// One object found in a listing.
struct Object {
    std::string path;          ///< relative to the bucket, as stored (not percent-encoded)
    long long size = 0;
    std::string contentType;   ///< from the listing's metadata ("" = not given)
    int cacheSeconds = -1;     ///< from the listing's "max-age=N" ("" = the destination's default)
};

/// Every object under `prefix` in `bucket` (folders followed, depth capped at 32), from listings in pages of 1000. False and
/// `error` when a page cannot be read.
inline bool ListAll(Storage& s, const std::string& bucket, const std::string& prefix, std::vector<Object>& out, std::string& error,
                    int depth = 0) {
    if (depth > 32) { error = "folders nested too deep under " + bucket + "/" + prefix; return false; }
    for (int offset = 0;; offset += 1000) {
        ListOptions o;
        o.prefix = aws::sigv4::UriEncode(prefix, false);
        o.limit = 1000;
        o.offset = offset;
        const Response r = s.List(bucket, o);
        okay::json::Value v;
        if (!r.ok || !okay::json::Parse(r.body, v) || !v.IsArray()) {
            error = "cannot list " + bucket + "/" + prefix + (r.reached ? " (status " + std::to_string(r.status) + ")" : " (" + r.error + ")");
            return false;
        }
        for (const okay::json::Value& e : v.array) {
            const okay::json::Value* name = e.Get("name");
            if (!name || !name->IsString() || name->string.empty()) continue;
            const okay::json::Value* id = e.Get("id");
            if (!id || id->IsNull()) {
                if (!ListAll(s, bucket, prefix + name->string + "/", out, error, depth + 1)) return false;
                continue;
            }
            Object obj;
            obj.path = prefix + name->string;
            if (const okay::json::Value* md = e.Get("metadata"); md && md->IsObject()) {
                if (const okay::json::Value* sz = md->Get("size"); sz && sz->IsNumber()) obj.size = (long long)sz->number;
                if (const okay::json::Value* mt = md->Get("mimetype"); mt && mt->IsString()) obj.contentType = mt->string;
                if (const okay::json::Value* cc = md->Get("cacheControl"); cc && cc->IsString()) {
                    const std::size_t p = cc->string.find("max-age=");
                    if (p != std::string::npos) obj.cacheSeconds = std::atoi(cc->string.c_str() + p + 8);
                }
            }
            out.push_back(obj);
        }
        if (v.array.size() < 1000) return true;
    }
}

struct Options {
    std::vector<std::string> buckets;   ///< the OkayBackend buckets to copy ("releases", "avatars" ...)
    std::string prefix;                 ///< only objects under this folder ("" = all)
    bool dryRun = false;
    std::string journal;                ///< the journal file ("" = none: nothing is remembered between runs)
};

struct Report {
    int listed = 0, copied = 0, skipped = 0, failed = 0;
    long long bytes = 0;
    std::vector<std::string> problems;
};

/// The objects the journal says were copied and checked ("<bucket>/<path>").
inline std::set<std::string> ReadJournal(const std::string& file) {
    std::set<std::string> done;
    std::ifstream f(file, std::ios::binary);
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() > 65 && line[64] == ' ') done.insert(line.substr(65));
    }
    return done;
}

/// Copy every object of `opt.buckets` from `from` to `to` (see the file comment). `say` gets one line per object and step.
inline Report CopyStorage(Storage& from, Storage& to, const Options& opt, const std::function<void(const std::string&)>& say) {
    Report rep;
    const std::set<std::string> done = opt.journal.empty() ? std::set<std::string>() : ReadJournal(opt.journal);
    std::ofstream journal;
    if (!opt.dryRun && !opt.journal.empty()) {
        journal.open(opt.journal, std::ios::binary | std::ios::app);
        if (!journal) { rep.problems.push_back("cannot write the journal " + opt.journal); ++rep.failed; return rep; }
    }
    std::error_code ec;
    const std::filesystem::path tmp = std::filesystem::temp_directory_path(ec) / ("okay-migrate-" + std::to_string(std::rand()) + ".part");
    for (const std::string& bucket : opt.buckets) {
        std::vector<Object> objects;
        std::string why;
        if (!ListAll(from, bucket, opt.prefix, objects, why)) { rep.problems.push_back(why); ++rep.failed; continue; }
        rep.listed += (int)objects.size();
        for (const Object& o : objects) {
            const std::string name = bucket + "/" + o.path;
            if (done.count(name)) { ++rep.skipped; continue; }
            if (opt.dryRun) { rep.bytes += o.size; say("would copy " + name + " (" + std::to_string(o.size) + " bytes)"); continue; }
            const std::string path = aws::sigv4::UriEncode(o.path, false);
            const Response src = from.Read(bucket, path);
            if (!src.ok) { rep.problems.push_back("cannot read " + name + " from the source"); ++rep.failed; continue; }
            const std::string sha = aws::sigv4::Sha256Hex(src.body);
            {
                std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
                f.write(src.body.data(), (std::streamsize)src.body.size());
                if (!f) { rep.problems.push_back("cannot write a temporary file for " + name); ++rep.failed; continue; }
            }
            UploadOptions uo;
            uo.upsert = true;
            uo.cacheSeconds = o.cacheSeconds;
            const Response up = to.Upload(bucket, path, tmp.string(), o.contentType, uo);
            std::filesystem::remove(tmp, ec);
            if (!up.ok) {
                rep.problems.push_back("the destination refused " + name + (up.reached ? " (status " + std::to_string(up.status) + ")" : " (" + up.error + ")"));
                ++rep.failed;
                continue;
            }
            const Response back = to.Read(bucket, path);
            if (!back.ok || aws::sigv4::Sha256Hex(back.body) != sha) {
                rep.problems.push_back("the copy of " + name + " does not read back the same (SHA-256 differs)");
                ++rep.failed;
                continue;
            }
            if (journal.is_open()) { journal << sha << ' ' << name << '\n'; journal.flush(); }
            ++rep.copied;
            rep.bytes += (long long)src.body.size();
            say("copied " + name + " (" + std::to_string(src.body.size()) + " bytes, SHA-256 checked)");
        }
    }
    return rep;
}

} // namespace okay::backend::migrate
