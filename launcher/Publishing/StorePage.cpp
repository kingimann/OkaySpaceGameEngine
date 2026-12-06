// Publishing Manager: store page and artwork checks (StorePage.hpp). Our own code; the sizes are from Valve's asset pages
// (docs/release/publishing_manager.md lists which are confirmed), the image headers are read by okay/Core/ImageDecode.hpp.
#include "StorePage.hpp"

#include "okay/Core/ImageDecode.hpp"

#include <cctype>
#include <cstdlib>
#include <system_error>

namespace okaypub {

const std::vector<ArtSlot>& ArtSlots() {
    static const std::vector<ArtSlot> slots = {
        {"header_capsule", "Header capsule", 920, 430, 0, SizeRule::Exact, "png,jpg", true, false,
         "Game artwork, the game's name and official subtitle only: no review scores, quotes, awards or discount text."},
        {"small_capsule", "Small capsule", 462, 174, 0, SizeRule::Exact, "png,jpg", true, false,
         "Must stay readable when Steam shrinks it to 120 x 45 and 184 x 69."},
        {"main_capsule", "Main capsule", 1232, 706, 0, SizeRule::Exact, "png,jpg", true, false,
         "Shown at the top of the front page; the artwork should generally not change."},
        {"vertical_capsule", "Vertical capsule", 748, 896, 0, SizeRule::Exact, "png,jpg", true, false, "Used in seasonal sales and some store lists."},
        {"page_background", "Page background", 1438, 810, 0, SizeRule::Exact, "png,jpg", false, false,
         "Optional and subtle; without it Steam makes one from the last screenshot."},
        {"library_capsule", "Library capsule", 600, 900, 0, SizeRule::Exact, "png,jpg", false, false, "Shown in the Steam library (300 x 450 is made from it)."},
        {"library_hero", "Library hero", 3840, 1240, 0, SizeRule::Exact, "png,jpg", false, false,
         "Keep the main content in the middle safe area; no text or logo (the logo is its own picture)."},
        {"library_logo", "Library logo", 1280, 720, 0, SizeRule::LogoBox, "png", false, false,
         "PNG with a transparent background, the logotype only: 1280 wide and/or 720 tall."},
        {"library_header", "Library header", 920, 430, 0, SizeRule::Exact, "png,jpg", false, false, "The library's wide picture."},
        {"community_icon", "App icon (community icon)", 184, 184, 0, SizeRule::Exact, "jpg", true, false, "A 184 x 184 JPG."},
        {"client_icon", "Shortcut icon", 256, 256, 0, SizeRule::Exact, "png,ico", false, false,
         "256 x 256 (or 512 x 512) PNG or ICO; Steam makes the .ico from a PNG."},
        {"achievement_icon", "Achievement icon", 256, 256, 64, SizeRule::SquareRange, "png,jpg", false, false,
         "Square, 256 x 256 PNG recommended, at least 64 x 64; each achievement needs an unlocked and a locked (grey) icon."},
        {"screenshot", "Screenshot", 1920, 1080, 0, SizeRule::AtLeast, "png,jpg", true, true,
         "At least 1920 x 1080, 16:9, real game footage only (no concept art, pre-rendered films or marketing text)."},
    };
    return slots;
}

const ArtSlot* FindArtSlot(const std::string& id) {
    for (const ArtSlot& s : ArtSlots()) if (id == s.id) return &s;
    return nullptr;
}

const char* SeverityName(Severity s) {
    switch (s) {
        case Severity::Ok: return "OK";
        case Severity::Guidance: return "Advice";
        case Severity::Error: return "Problem";
    }
    return "";
}

namespace {

std::string FormatName(okay::ImageFormat f) {
    switch (f) {
        case okay::ImageFormat::PNG: return "png";
        case okay::ImageFormat::JPEG: return "jpg";
        case okay::ImageFormat::BMP: return "bmp";
        case okay::ImageFormat::TGA: return "tga";
        case okay::ImageFormat::GIF: return "gif";
        case okay::ImageFormat::WEBP: return "webp";
        case okay::ImageFormat::SVG: return "svg";
        default: return "";
    }
}
bool Allowed(const char* formats, const std::string& f) {
    const std::string list = std::string(",") + formats + ",";
    return !f.empty() && list.find("," + f + ",") != std::string::npos;
}
std::string Ext(const std::string& path) {
    std::string e = fs::u8path(path).extension().string();
    for (char& c : e) c = (char)std::tolower((unsigned char)c);
    return e;
}
std::string Size(int w, int h) { return std::to_string(w) + " x " + std::to_string(h); }

}  // namespace

FileCheck CheckArtFile(const ArtSlot& slot, const std::string& path) {
    FileCheck c;
    c.slot = slot.id;
    c.path = path;
    std::error_code ec;
    if (path.empty() || !fs::is_regular_file(fs::u8path(path), ec)) {
        c.severity = Severity::Error;
        c.message = std::string(slot.name) + ": the file " + (path.empty() ? std::string("is not set") : path + " was not found") + ".";
        return c;
    }
    if (Ext(path) == ".ico") {
        c.format = "ico";
        if (Allowed(slot.formats, "ico")) { c.severity = Severity::Guidance; c.message = std::string(slot.name) + ": an .ico file; its sizes are not checked here."; }
        else { c.severity = Severity::Error; c.message = std::string(slot.name) + ": an .ico file is not accepted here (use " + slot.formats + ")."; }
        return c;
    }
    okay::ImageFormat f = okay::ImageFormat::Unknown;
    if (!okay::GetImageFileInfo(path, &c.width, &c.height, &f) || c.width <= 0 || c.height <= 0) {
        c.severity = Severity::Error;
        c.message = std::string(slot.name) + ": " + path + " is not a picture that could be read.";
        return c;
    }
    c.format = FormatName(f);
    std::vector<std::string> problems;
    if (!Allowed(slot.formats, c.format))
        problems.push_back("it is " + (c.format.empty() ? std::string("an unknown format") : c.format) + "; use " + slot.formats);
    const int w = c.width, h = c.height;
    switch (slot.rule) {
        case SizeRule::Exact:
            if (w != slot.width || h != slot.height) {
                // The shortcut icon may also be 512 x 512.
                const bool alt = std::string(slot.id) == "client_icon" && w == 512 && h == 512;
                if (!alt) problems.push_back("it is " + Size(w, h) + "; Steam needs exactly " + Size(slot.width, slot.height));
            }
            break;
        case SizeRule::AtLeast:
            if (w < slot.width || h < slot.height) problems.push_back("it is " + Size(w, h) + "; Steam needs at least " + Size(slot.width, slot.height));
            if ((long long)w * slot.height != (long long)h * slot.width) problems.push_back("it is not 16:9");
            break;
        case SizeRule::LogoBox:
            if (w > slot.width || h > slot.height) problems.push_back("it is " + Size(w, h) + "; it must fit in " + Size(slot.width, slot.height));
            else if (w != slot.width && h != slot.height) problems.push_back("it is " + Size(w, h) + "; make it 1280 wide or 720 tall");
            break;
        case SizeRule::SquareRange:
            if (w != h) problems.push_back("it is " + Size(w, h) + "; it must be square");
            else if (w < slot.minWidth) problems.push_back("it is " + Size(w, h) + "; at least " + Size(slot.minWidth, slot.minWidth));
            else if (w > slot.width) { c.severity = Severity::Guidance; c.message = std::string(slot.name) + ": " + Size(w, h) + " is scaled down to 256 x 256 by Steam."; }
            break;
    }
    if (!problems.empty()) {
        c.severity = Severity::Error;
        c.message = std::string(slot.name) + ": ";
        for (std::size_t i = 0; i < problems.size(); ++i) c.message += (i ? "; " : "") + problems[i];
        c.message += ".";
    } else if (c.message.empty()) {
        c.message = std::string(slot.name) + ": " + Size(w, h) + " " + c.format + ", fine.";
    }
    return c;
}

std::vector<FileCheck> CheckArtwork(const StorePageDraft& page) {
    std::vector<FileCheck> out;
    for (const ArtworkFile& a : page.artwork) {
        const ArtSlot* s = FindArtSlot(a.slot);
        if (!s) { FileCheck c; c.slot = a.slot; c.path = a.path; c.severity = Severity::Error; c.message = "Unknown artwork slot \"" + a.slot + "\"."; out.push_back(c); continue; }
        out.push_back(CheckArtFile(*s, a.path));
    }
    const ArtSlot* shot = FindArtSlot("screenshot");
    for (const std::string& p : page.screenshots) out.push_back(CheckArtFile(*shot, p));
    for (const ArtSlot& s : ArtSlots()) {
        if (!s.required) continue;
        if (std::string(s.id) == "screenshot") {
            if (page.screenshots.size() < 5) {
                FileCheck c;
                c.slot = s.id;
                c.severity = Severity::Guidance;   // "at least 5" is not confirmed from Valve's pages
                c.message = "Screenshots: " + std::to_string(page.screenshots.size()) + " added; Steam is understood to need at least 5 (unverified).";
                out.push_back(c);
            }
            continue;
        }
        bool have = false;
        for (const ArtworkFile& a : page.artwork) if (a.slot == s.id) have = true;
        if (!have) {
            FileCheck c;
            c.slot = s.id;
            c.severity = Severity::Error;
            c.message = std::string(s.name) + " is required (" + Size(s.width, s.height) + "). Add the file.";
            out.push_back(c);
        }
    }
    return out;
}

std::vector<TextCheck> CheckText(const Product& p) {
    std::vector<TextCheck> out;
    const StorePageDraft& d = p.page;
    if (d.shortDescription.empty()) out.push_back({"short_description", Severity::Error, "Write the short description (shown beside the header capsule)."});
    else if (d.shortDescription.size() > 300)
        out.push_back({"short_description", Severity::Guidance, "The short description is long (" + std::to_string(d.shortDescription.size()) +
                                                                     " characters); Steam's form may cut it (the limit is not confirmed here)."});
    if (d.about.empty()) out.push_back({"about", Severity::Error, "Write the \"About This Game\" text."});
    if (d.tags.empty()) out.push_back({"tags", Severity::Guidance, "Add tags; you choose them on the Steamworks site, this list is your plan."});
    if (d.requirements.empty() && p.kind != ProductKind::Dlc)
        out.push_back({"requirements", Severity::Error, "Write the system requirements for at least one operating system."});
    for (const SystemRequirements& r : d.requirements)
        if (r.minimum.empty()) out.push_back({"requirements", Severity::Error, "The minimum requirements for " + (r.os.empty() ? std::string("an OS") : r.os) + " are empty."});
    if (d.languages.empty()) out.push_back({"languages", Severity::Guidance, "List the supported languages."});
    if (d.priceUsd.empty()) out.push_back({"price", Severity::Guidance, "Plan a base price in US dollars (0 = free). Prices are proposed on the Steamworks site."});
    else {
        char* end = nullptr;
        const double v = std::strtod(d.priceUsd.c_str(), &end);
        if (!end || *end != '\0' || v < 0) out.push_back({"price", Severity::Error, "The price \"" + d.priceUsd + "\" is not a number of dollars."});
        else if (v > 0 && v < 0.99) out.push_back({"price", Severity::Guidance, "Steam's lowest base price is about USD 0.99."});
    }
    return out;
}

std::vector<PreviewBlock> Preview(const Product& p) {
    std::vector<PreviewBlock> out;
    out.push_back({"title", p.name, {}});
    for (const ArtworkFile& a : p.page.artwork)
        if (a.slot == "header_capsule") out.push_back({"header_image", "", {a.path}});
    out.push_back({"short_description", p.page.shortDescription, {}});
    out.push_back({"tags", "", p.page.tags});
    out.push_back({"screenshots", "", p.page.screenshots});
    if (!p.page.trailers.empty()) out.push_back({"trailers", "", p.page.trailers});
    out.push_back({"about", p.page.about, {}});
    PreviewBlock req{"requirements", "", {}};
    for (const SystemRequirements& r : p.page.requirements)
        req.items.push_back(r.os + ": minimum " + r.minimum + (r.recommended.empty() ? std::string() : "; recommended " + r.recommended));
    out.push_back(req);
    out.push_back({"languages", "", p.page.languages});
    out.push_back({"price", p.page.priceUsd.empty() ? std::string("Not set") : (p.page.priceUsd == "0" ? std::string("Free") : "USD " + p.page.priceUsd), {}});
    out.push_back({"status", ReleaseStatusName(p.status), {}});
    return out;
}

}  // namespace okaypub
