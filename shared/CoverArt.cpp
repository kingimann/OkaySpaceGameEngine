// Game cover art shared by the launcher and OkayConsole (CoverArt.hpp). Moved out of launcher/main.cpp (NameColor),
// launcher/ChatText.cpp (LoadRgbaFile) and launcher/CoverArtAvatars.cpp (the cover places, the crop, the no-cover art). Our own code.
#include "CoverArt.hpp"
#include "OkayTheme.hpp"                    // the theme's colours
#include "okay/Core/ImageDecode.hpp"        // okay::DecodeImageFile
#include "okay/Core/ThumbnailCache.hpp"     // okay::BoxDownscale

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace okaycover {
namespace fs = std::filesystem;

std::vector<fs::path> CoverCandidates(const std::string& scenePath) {
    fs::path gp(scenePath), dir = gp.parent_path(), stem = gp.stem();
    const char* names[] = { "cover.png", "cover.jpg", "cover.jpeg" };
    std::vector<fs::path> cands = { dir / (stem.string() + ".png"),
                                    dir / (stem.string() + ".jpg") };
    for (const char* n : names) cands.push_back(dir / n);
    {   // an exported game keeps its scene in Data/ or <Game>_Data/: its cover may sit beside the program instead
        const std::string dn = dir.filename().string();
        if (dn == "Data" || (dn.size() > 5 && dn.compare(dn.size() - 5, 5, "_Data") == 0))
            for (const char* n : names) cands.push_back(dir.parent_path() / n);
    }
    return cands;
}

unsigned char* LoadRgbaFile(const std::string& path, int* w, int* h, int maxSide) {
    okay::DecodedImage img;
    if (!okay::DecodeImageFile(path, img) || img.rgba.empty()) return nullptr;
    const int longest = std::max(img.width, img.height);
    if (maxSide > 0 && longest > maxSide && img.rgba.size() == (std::size_t)img.width * (std::size_t)img.height * 4) {
        okay::Image src;
        src.Set(img.width, img.height, std::move(img.rgba));
        const okay::Image fitted = okay::BoxDownscale(src, maxSide);   // area average, longest side = maxSide, shape kept
        const std::size_t n = (std::size_t)fitted.Width() * (std::size_t)fitted.Height() * 4;
        unsigned char* px = n ? static_cast<unsigned char*>(std::malloc(n)) : nullptr;
        if (!px) return nullptr;
        std::memcpy(px, fitted.Data(), n);
        *w = fitted.Width(); *h = fitted.Height();
        return px;
    }
    unsigned char* px = static_cast<unsigned char*>(std::malloc(img.rgba.size()));
    if (!px) return nullptr;
    std::memcpy(px, img.rgba.data(), img.rgba.size());
    *w = img.width; *h = img.height;
    return px;
}

okay::ui2d::Tex LoadImageTexture(okay::platform::Painter& painter, const std::string& file, int* w, int* h, int maxSide) {
    int pw = 0, ph = 0;
    unsigned char* px = LoadRgbaFile(file, &pw, &ph, maxSide);
    if (!px) return nullptr;
    okay::platform::TextureDesc d; d.width = pw; d.height = ph; d.scale = okay::platform::ScaleMode::Linear;
    okay::ui2d::Tex tex = painter.CreateTexture(d, px);
    std::free(px);
    if (w) *w = pw;
    if (h) *h = ph;
    return tex;
}

okay::ui2d::Tex LoadCoverTexture(okay::platform::Painter& painter, const std::string& scenePath, int* w, int* h) {
    std::error_code ec;
    for (const std::filesystem::path& p : CoverCandidates(scenePath)) {
        if (!std::filesystem::exists(p, ec)) continue;
        if (okay::ui2d::Tex tex = LoadImageTexture(painter, p.string(), w, h, 1024)) return tex;
    }
    return nullptr;
}

ImVec4 NameColor(const std::string& s) {
    unsigned h = 2166136261u;   // dup-allow: moved unchanged from launcher/main.cpp; a 32-bit hash so every name keeps its colour (StringId's is 64-bit)
    for (char ch : s) h = (h ^ (unsigned char)ch) * 16777619u;   // dup-allow: as above
    float hue = (float)(h % 360u) / 360.0f;
    const float v = 0.80f, sat = 0.52f;
    float i = std::floor(hue * 6.0f), f = hue * 6.0f - i;
    float p = v * (1.0f - sat), q = v * (1.0f - sat * f), t = v * (1.0f - sat * (1.0f - f));
    float r, g, b;
    switch ((int)i % 6) {
        case 0:  r = v; g = t; b = p; break;
        case 1:  r = q; g = v; b = p; break;
        case 2:  r = p; g = v; b = t; break;
        case 3:  r = p; g = q; b = v; break;
        case 4:  r = t; g = p; b = v; break;
        default: r = v; g = p; b = q; break;
    }
    return ImVec4(r, g, b, 1.0f);
}

void DrawCoverFill(ImDrawList* dl, ImTextureID tex, int tw, int th, ImVec2 a, ImVec2 b, float rounding, int flags) {
    if (!tex) return;
    const float bw = std::max(1.0f, b.x - a.x), bh = std::max(1.0f, b.y - a.y);
    const float ta = th > 0 ? (float)tw / (float)th : 1.0f, ba = bw / bh;
    ImVec2 uv0(0, 0), uv1(1, 1);
    if (ta > ba) { uv0.x = (1.0f - ba / ta) * 0.5f; uv1.x = 1.0f - uv0.x; }
    else         { uv0.y = (1.0f - ta / ba) * 0.5f; uv1.y = 1.0f - uv0.y; }
    dl->AddImageRounded(tex, a, b, uv0, uv1, IM_COL32_WHITE, rounding, flags);
}

void DrawCoverPlaceholder(ImDrawList* dl, const std::string& name, const ImVec4& accent, ImVec2 a, ImVec2 b, float rounding, int flags, bool initials) {
    const ImVec4 hue = NameColor(name.empty() ? std::string("?") : name);
    const float w = b.x - a.x, h = b.y - a.y;
    dl->AddRectFilled(a, b, ImGui::GetColorU32(okaytheme::Mix(hue, okaytheme::kDeep, 0.62f)), rounding, flags);
    const float r1 = std::min(h * 0.40f, w * 0.26f), r2 = std::min(h * 0.28f, w * 0.18f);
    dl->AddCircleFilled(ImVec2(a.x + w * 0.74f, a.y + h * 0.42f), r1, ImGui::GetColorU32(okaytheme::WithAlpha(hue, 0.30f)), 48);
    dl->AddCircleFilled(ImVec2(a.x + w * 0.30f, a.y + h * 0.64f), r2, ImGui::GetColorU32(okaytheme::WithAlpha(okaytheme::Mix(hue, accent, 0.5f), 0.22f)), 40);
    const int sf = flags == 0 ? (int)ImDrawFlags_RoundCornersBottom : (flags & (int)ImDrawFlags_RoundCornersBottom);   // the bottom corners it shares
    dl->AddRectFilled(ImVec2(a.x, a.y + h * 0.62f), b, okaytheme::Shade(46), sf ? rounding : 0.0f, sf);
    if (!initials) return;
    // Initials: the first letter of the first two words.
    std::string ini;
    bool start = true;
    for (char c : name) {
        if (c == ' ' || c == '_' || c == '-') { start = true; continue; }
        if (start && std::isalnum((unsigned char)c)) { ini += (char)std::toupper((unsigned char)c); if (ini.size() == 2) break; }
        start = false;
    }
    if (ini.empty()) ini = "?";
    const float fs = std::max(12.0f, h * 0.36f);
    ImFont* f = ImGui::GetFont();
    const ImVec2 ts = f->CalcTextSizeA(fs, 1e9f, 0.0f, ini.c_str());
    const ImVec2 tp(a.x + (w - ts.x) * 0.5f, a.y + (h - ts.y) * 0.5f);
    dl->AddText(f, fs, ImVec2(tp.x, tp.y + fs * 0.04f), okaytheme::Shade(90), ini.c_str());
    dl->AddText(f, fs, tp, ImGui::GetColorU32(okaytheme::Mix(okaytheme::kText, hue, 0.15f)), ini.c_str());
}

}  // namespace okaycover
