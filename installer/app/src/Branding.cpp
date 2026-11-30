// A game's branding for OkayInstaller (Branding.hpp). Our own design; the PNG header rules are from the PNG specification
// (2nd edition, W3C / ISO 15948: the signature in 5.2, IHDR in 11.2.2 and its allowed bit depth / colour type pairs).
#include "okayinstall/app/Branding.hpp"

#include <cstdio>

#include "okay/Core/Json.hpp"
#include "okayinstall/Common.hpp"
#include "okayinstall/SafePath.hpp"
#include "okayinstall/win/WinHttp.hpp"   // AllowedUrl: the same rule as --source-url

namespace okayinstall::app {

namespace json = okay::json;

namespace {

bool Fail(std::string& err, std::string why) { err = std::move(why); return false; }

bool Shown(std::string_view s, std::size_t max, bool lines = false) {
    if (s.size() > max) return false;
    for (unsigned char c : s)
        if (c < 0x20 && !(lines && c == '\n')) return false;
    return true;
}

const std::string* Str(const json::Value& o, const char* key) {
    const json::Value* v = o.Get(key);
    return v && v->IsString() ? &v->string : nullptr;
}

bool BoolOr(const json::Value& o, const char* key, bool dflt) {
    const json::Value* v = o.Get(key);
    return v && v->IsBool() ? v->boolean : dflt;
}

std::uint32_t Be32(const std::uint8_t* p) { return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) | p[3]; }

}  // namespace

bool ParseColour(std::string_view t, std::uint32_t& rgb) {
    if (t.size() != 7 || t[0] != '#') return false;
    std::uint32_t v = 0;
    for (std::size_t i = 1; i < 7; ++i) {
        const char c = t[i];
        int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return false;
        v = (v << 4) | std::uint32_t(d);
    }
    rgb = v;
    return true;
}

std::string ColourText(std::uint32_t rgb) {
    char b[8];
    std::snprintf(b, sizeof b, "#%06x", unsigned(rgb & 0xffffffu));
    return b;
}

bool ValidateBranding(const Branding& b, std::string& err) {
    if (b.productName.empty() || !Shown(b.productName, 100)) return Fail(err, "the product name must be 1 to 100 characters on one line");
    if (!Shown(b.publisher, 100)) return Fail(err, "the publisher must be at most 100 characters on one line");
    if (!b.version.empty() && !IsVersionText(b.version)) return Fail(err, "the version must be 1 to 4 numbers separated by dots, such as 1.2.0");
    if (!Shown(b.description, 2000, true)) return Fail(err, "the description must be at most 2000 characters");
    if (!Shown(b.website, 300)) return Fail(err, "the website must be at most 300 characters on one line");
    if (!b.logo.empty() && b.logo != kBrandLogoName) return Fail(err, std::string("the logo must be named ") + kBrandLogoName);
    if (!b.background.empty() && b.background != kBrandBackgroundName)
        return Fail(err, std::string("the background must be named ") + kBrandBackgroundName);
    if (b.shortcuts.size() > kMaxShortcuts) return Fail(err, "at most 8 shortcuts");
    for (const BrandShortcut& s : b.shortcuts) {
        if (s.name.empty() || !Shown(s.name, 100)) return Fail(err, "a shortcut needs a name of 1 to 100 characters");
        std::string why;
        // The name becomes a file name (<name>.lnk): one plain name, the same rules as an install path's part.
        if (s.name.find('/') != std::string::npos || s.name.find('\\') != std::string::npos || !IsSafeRelative(s.name, &why))
            return Fail(err, "the shortcut name \"" + s.name + "\" cannot be a file name on Windows");
        if (!IsSafeRelative(s.target, &why)) return Fail(err, "the shortcut \"" + s.name + "\" points to an unsafe path: " + why);
    }
    if (!b.onlineUrl.empty()) {
        std::string why;
        std::string probe = b.onlineUrl;
        for (std::size_t at = probe.find("{channel}"); at != std::string::npos; at = probe.find("{channel}")) probe.replace(at, 9, "latest");
        if (!Shown(b.onlineUrl, 1000) || !win::AllowedUrl(probe, why)) return Fail(err, "the online address cannot be used: " + why);
    }
    if (!b.manifestSha256.empty() && !IsHex64(b.manifestSha256)) return Fail(err, "the manifest pin must be 64 hex digits");
    return true;
}

bool ParseBranding(std::string_view text, Branding& out, std::string& err) {
    out = Branding();
    if (text.size() > kMaxBrandingBytes) return Fail(err, "the branding file is too large");
    json::Value root;
    std::string jerr;
    if (!json::Parse(std::string(text), root, &jerr) || !root.IsObject()) return Fail(err, "the branding is not valid JSON: " + jerr);
    const std::string* fmt = Str(root, "format");
    std::uint64_t v = 0;
    if (!fmt || *fmt != "okay-installer-branding") return Fail(err, "not an OkayInstaller branding file");
    const json::Value* fv = root.Get("formatVersion");
    if (!fv || !fv->AsIndex(v) || v != 1) return Fail(err, "unknown branding format version");
    if (const std::string* s = Str(root, "productName")) out.productName = *s;
    if (const std::string* s = Str(root, "publisher")) out.publisher = *s;
    if (const std::string* s = Str(root, "version")) out.version = *s;
    if (const std::string* s = Str(root, "description")) out.description = *s;
    if (const std::string* s = Str(root, "website")) out.website = *s;
    if (const std::string* s = Str(root, "accent")) {
        if (!ParseColour(*s, out.accent)) return Fail(err, "the accent colour must be #rrggbb");
        out.hasAccent = true;
    }
    if (const std::string* s = Str(root, "header")) {
        if (!ParseColour(*s, out.header)) return Fail(err, "the header colour must be #rrggbb");
        out.hasHeader = true;
    }
    if (const std::string* s = Str(root, "logo")) out.logo = *s;
    if (const std::string* s = Str(root, "background")) out.background = *s;
    if (const std::string* s = Str(root, "scope")) {
        if (!ParseScope(*s, out.scope)) return Fail(err, "the scope must be \"user\" or \"system\"");
        out.scopeSet = true;
    }
    out.desktopShortcut = BoolOr(root, "desktopShortcut", true);
    if (const json::Value* arr = root.Get("shortcuts")) {
        if (!arr->IsArray()) return Fail(err, "\"shortcuts\" must be a list");
        if (arr->array.size() > kMaxShortcuts) return Fail(err, "at most 8 shortcuts");
        for (const json::Value& sv : arr->array) {
            if (!sv.IsObject()) return Fail(err, "a shortcut must be an object");
            BrandShortcut s;
            const std::string* n = Str(sv, "name");
            const std::string* t = Str(sv, "target");
            if (!n || !t) return Fail(err, "a shortcut needs a name and a target");
            s.name = *n;
            s.target = *t;
            s.startMenu = BoolOr(sv, "startMenu", true);
            s.desktop = BoolOr(sv, "desktop", true);
            out.shortcuts.push_back(std::move(s));
        }
    }
    if (const std::string* s = Str(root, "onlineUrl")) out.onlineUrl = *s;
    if (const std::string* s = Str(root, "manifestSha256")) out.manifestSha256 = *s;
    return ValidateBranding(out, err);
}

std::string WriteBranding(const Branding& b) {
    json::Value o = json::Value::Obj();
    o.Set("format", json::Value::Str("okay-installer-branding"));
    o.Set("formatVersion", json::Value::Num(1));
    o.Set("productName", json::Value::Str(b.productName));
    if (!b.publisher.empty()) o.Set("publisher", json::Value::Str(b.publisher));
    if (!b.version.empty()) o.Set("version", json::Value::Str(b.version));
    if (!b.description.empty()) o.Set("description", json::Value::Str(b.description));
    if (!b.website.empty()) o.Set("website", json::Value::Str(b.website));
    if (b.hasAccent) o.Set("accent", json::Value::Str(ColourText(b.accent)));
    if (b.hasHeader) o.Set("header", json::Value::Str(ColourText(b.header)));
    if (!b.logo.empty()) o.Set("logo", json::Value::Str(b.logo));
    if (!b.background.empty()) o.Set("background", json::Value::Str(b.background));
    if (b.scopeSet) o.Set("scope", json::Value::Str(ScopeName(b.scope)));
    o.Set("desktopShortcut", json::Value::Boolean(b.desktopShortcut));
    json::Value arr = json::Value::Arr();
    for (const BrandShortcut& s : b.shortcuts) {
        json::Value sv = json::Value::Obj();
        sv.Set("name", json::Value::Str(s.name));
        sv.Set("target", json::Value::Str(s.target));
        sv.Set("startMenu", json::Value::Boolean(s.startMenu));
        sv.Set("desktop", json::Value::Boolean(s.desktop));
        arr.Push(std::move(sv));
    }
    o.Set("shortcuts", std::move(arr));
    if (!b.onlineUrl.empty()) o.Set("onlineUrl", json::Value::Str(b.onlineUrl));
    if (!b.manifestSha256.empty()) o.Set("manifestSha256", json::Value::Str(b.manifestSha256));
    return json::Write(o, 1);
}

bool PngInfo(const std::vector<std::uint8_t>& d, PngHeader& out, std::string& err) {
    static const std::uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
    out = PngHeader();
    if (d.size() < 8 + 8 + 13 + 4) return Fail(err, "is not a PNG file (too short)");
    for (int i = 0; i < 8; ++i)
        if (d[std::size_t(i)] != sig[i]) {
            if (d[0] == 0xff && d[1] == 0xd8) return Fail(err, "is a JPEG file, not a PNG (save it as PNG first)");
            if (d[0] == 'B' && d[1] == 'M') return Fail(err, "is a BMP file, not a PNG (save it as PNG first)");
            if (d[0] == 'G' && d[1] == 'I' && d[2] == 'F') return Fail(err, "is a GIF file, not a PNG (save it as PNG first)");
            return Fail(err, "is not a PNG file");
        }
    const std::uint8_t* c = d.data() + 8;
    if (Be32(c) != 13 || c[4] != 'I' || c[5] != 'H' || c[6] != 'D' || c[7] != 'R') return Fail(err, "is not a valid PNG file (no IHDR first)");
    const std::uint8_t* h = c + 8;
    const std::uint32_t w = Be32(h), ht = Be32(h + 4);
    if (w == 0 || ht == 0 || w > 0x7fffffffu || ht > 0x7fffffffu) return Fail(err, "is not a valid PNG file (its size is 0 or too large)");
    const int depth = h[8], type = h[9];
    bool okPair = false;
    switch (type) {
        case 0: okPair = depth == 1 || depth == 2 || depth == 4 || depth == 8 || depth == 16; break;
        case 3: okPair = depth == 1 || depth == 2 || depth == 4 || depth == 8; break;
        case 2: case 4: case 6: okPair = depth == 8 || depth == 16; break;
        default: break;
    }
    if (!okPair) return Fail(err, "is not a valid PNG file (unknown colour type or bit depth)");
    if (h[10] != 0 || h[11] != 0 || h[12] > 1) return Fail(err, "is not a valid PNG file (unknown compression, filter or interlace method)");
    out.width = int(w);
    out.height = int(ht);
    out.bitDepth = depth;
    out.colourType = type;
    out.interlaced = h[12] == 1;
    return true;
}

bool CheckBrandPng(const std::vector<std::uint8_t>& bytes, int maxSide, const std::string& what, std::string& err) {
    if (bytes.size() > kMaxBrandPngBytes) return Fail(err, what + " is larger than 8 MB");
    PngHeader h;
    std::string why;
    if (!PngInfo(bytes, h, why)) return Fail(err, what + " " + why);
    if (h.width > maxSide || h.height > maxSide)
        return Fail(err, what + " is " + std::to_string(h.width) + " x " + std::to_string(h.height) + " pixels; at most " +
                             std::to_string(maxSide) + " x " + std::to_string(maxSide) + " is used");
    return true;
}

}  // namespace okayinstall::app
