// The sdks.json reader (MobileSeam.hpp): the format there, PENDING Agree from claude/mobile-1. Our own design; JSON through the
// engine's strict reader (okay/Core/Json.hpp, RFC 8259).
#include "okayinstall/sdk/MobileSeam.hpp"

#include "okay/Core/Json.hpp"

namespace okayinstall::sdk {

namespace json = okay::json;

namespace {

constexpr std::size_t kMaxBytes = 64 * 1024;
constexpr std::size_t kMaxEntries = 64;

SeamRead Damaged(const std::string& why) {
    SeamRead r;
    r.kind = SeamRead::Kind::Damaged;
    r.problem = why;
    return r;
}

bool GoodId(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    for (char c : id)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
    return true;
}

// An optional string field: absent is fine, present must be a string.
bool OptStr(const json::Value& o, const char* key, std::string& out, std::string& err) {
    const json::Value* v = o.Get(key);
    if (!v) return true;
    if (!v->IsString()) { err = std::string("\"") + key + "\" is not text"; return false; }
    out = v->string;
    return true;
}

}  // namespace

std::string SdksJsonPath(const std::string& userData) { return userData + "/OkaySpace/sdks.json"; }

SeamRead ReadSdksJson(const std::string& text, bool present) {
    if (!present) return SeamRead();   // NoFile
    if (text.size() > kMaxBytes) return Damaged("it is larger than 64 KB");
    json::Value root;
    std::string err;
    if (!json::Parse(text, root, &err)) return Damaged("it is not valid JSON (" + err + ")");
    if (!root.IsObject()) return Damaged("it is not a JSON object");
    const json::Value* f = root.Get("format");
    if (!f || !f->IsString() || f->string != "okayspace-sdks") return Damaged("its \"format\" is not \"okayspace-sdks\"");
    const json::Value* v = root.Get("version");
    std::uint64_t ver = 0;
    if (!v || !v->AsIndex(ver) || ver > 1000000) return Damaged("its \"version\" is not a whole number");
    if (ver != std::uint64_t(kSdksJsonVersion)) {
        SeamRead r;
        r.kind = SeamRead::Kind::UnknownVersion;
        r.version = int(ver);
        return r;
    }
    const json::Value* list = root.Get("sdks");
    if (!list || !list->IsArray()) return Damaged("it has no \"sdks\" list");
    if (list->array.size() > kMaxEntries) return Damaged("it lists more than 64 SDKs");
    SeamRead r;
    r.kind = SeamRead::Kind::Good;
    r.version = kSdksJsonVersion;
    for (std::size_t i = 0; i < list->array.size(); ++i) {
        const json::Value& e = list->array[i];
        const std::string at = "entry " + std::to_string(i + 1);
        if (!e.IsObject()) return Damaged(at + " is not an object");
        Sdk s;
        const json::Value* id = e.Get("id");
        if (!id || !id->IsString() || !GoodId(id->string)) return Damaged(at + " has no usable \"id\" (a-z, 0-9 and -)");
        s.id = id->string;
        const json::Value* st = e.Get("state");
        if (!st || !st->IsString() || !ParseState(st->string, s.state))
            return Damaged(at + " (" + s.id + ") has no usable \"state\" (found, missing, too-old or incompatible)");
        std::string licence, get;
        if (!OptStr(e, "name", s.name, err) || !OptStr(e, "version", s.version, err) || !OptStr(e, "path", s.path, err) ||
            !OptStr(e, "note", s.note, err) || !OptStr(e, "licenceUrl", licence, err) || !OptStr(e, "getUrl", get, err))
            return Damaged(at + " (" + s.id + "): " + err);
        if (s.name.empty()) s.name = s.id;
        if (IsOpenableUrl(licence)) s.licenceUrl = licence;   // https only: anything else is dropped, never opened
        if (IsOpenableUrl(get)) s.getUrl = get;
        r.sdks.push_back(s);
    }
    return r;
}

std::vector<Sdk> SeamSdks(const SeamRead& r) {
    if (r.kind == SeamRead::Kind::Good) {
        if (!r.sdks.empty()) return r.sdks;
        Sdk none;
        none.id = "android-sdk";
        none.name = "Android SDK";
        none.state = State::Missing;
        none.note = "The Android tools list no SDK yet. Set Android up with the Android tools.";
        return {none};
    }
    Sdk m;
    m.id = "android";
    m.name = "Android SDK and NDK";
    m.state = State::Missing;
    m.managedBy = kManagedByAndroidTools;
    switch (r.kind) {
        case SeamRead::Kind::NoFile:
            m.note = "Managed by the Android tools. They have not written sdks.json yet, so OkayInstaller cannot show their state.";
            break;
        case SeamRead::Kind::UnknownVersion:
            m.note = "Managed by the Android tools. Their sdks.json has format version " + std::to_string(r.version) +
                     ", which this OkayInstaller does not read.";
            break;
        case SeamRead::Kind::Damaged:
            m.note = "Managed by the Android tools. Their sdks.json could not be read: " + r.problem + ".";
            break;
        case SeamRead::Kind::Good: break;
    }
    return {m};
}

}  // namespace okayinstall::sdk
