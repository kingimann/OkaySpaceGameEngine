// Game cover art and avatar textures (CoverArtAvatars.hpp): a game's cover image next to its scene, and profile pictures
// downloaded once from a public URL, each cached as a texture per render slot. Moved out of launcher/main.cpp unchanged
// (docs/engine/modularization_plan.md, Part C section 6, batch L3).
#include "LauncherShared.hpp"
#include "CoverArtAvatars.hpp"
#include "ChatText.hpp"   // IconTile, LoadRgbaFile
#include "OkayTheme.hpp"   // the theme palette's colours
#include "PictureCache.hpp"   // PictureCacheKey: the key of each size copy
#include "CoverArt.hpp"      // shared/: cover places, the crop, the no-cover art (OkayConsole draws the same)

namespace okl {

// ---- Optional per-game cover art -----------------------------------------
// A game can ship a cover image next to its .okayscene (cover.png/.jpg, or
// <stem>.png/.jpg). We load it once via okay::DecodeImage, upload an SDL texture, and
// cache it by game path. nullptr (cached) means "no cover — draw the initial".
std::map<std::string, okay::ui2d::Tex> g_coverCaches[2];
// Pictures are kept at most 2048 pixels on their long side: the biggest place one is drawn (the Play page's hero art across
// the page, the chat lightbox up to the window) is never wider than the window, so up to a 2048-pixel window nothing looks
// different, and a 3840 x 2160 cover takes 9 MB instead of 33 MB, a 4000 x 3000 photo 12 MB instead of 48 MB (plus the
// graphics driver's own copy on Windows).
constexpr int kCoverMaxSide = 2048;
constexpr int kChatImageMaxSide = 2048;

okay::ui2d::Tex GameCover(const std::string& gamePath, float drawPx) {
    // A cover drawn small is sampled from a copy averaged down to about the drawn size (512 or 1024 pixels on the long side), as an
    // avatar is (AvatarTexture): sampling a 2048-pixel picture at 280 pixels skips most of it and shimmers. 0 = the largest copy.
    const int level = drawPx <= 0.0f ? 0 : drawPx <= 512.0f ? 512 : drawPx <= 1024.0f ? 1024 : 0;
    const std::string key = PictureCacheKey(gamePath, level);
    auto it = g_coverCache.find(key);
    if (it != g_coverCache.end()) return it->second;
    okay::ui2d::Tex tex = nullptr;
    if (g_renderer) {
        const std::vector<fs::path> cands = okaycover::CoverCandidates(gamePath);   // shared/CoverArt.cpp
        std::error_code ec;
        for (const auto& c : cands) {
            if (!fs::exists(c, ec)) continue;
            int w = 0, h = 0;
            unsigned char* px = LoadRgbaFile(c.string(), &w, &h, level ? level : kCoverMaxSide);
            if (!px) continue;
            tex = TextureFromRgba(g_renderer, px, w, h);
            std::free(px);
            break;
        }
    }
    g_coverCache[key] = tex;   // cache even nullptr so we don't re-stat every frame
    return tex;
}

// Draw a game's cover (rounded, cover-fit) if it has one, else the initial tile.
void DrawGameIcon(const std::string& gamePath, const std::string& name, float size) {
    okay::ui2d::Tex tex = GameCover(gamePath, size);
    if (!tex) { IconTile(name, size); return; }
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddImageRounded(
        (ImTextureID)(intptr_t)tex, p, ImVec2(p.x + size, p.y + size),
        ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, size * 0.22f);
    ImGui::Dummy(ImVec2(size, size));
}

// Draw `tex` filling a..b, cropped to keep its shape (the middle of a wider or taller picture). `flags`: which corners
// are rounded (ImDrawFlags_RoundCorners*, 0 = all).
void DrawCoverFill(ImDrawList* dl, okay::ui2d::Tex tex, ImVec2 a, ImVec2 b, float rounding, int flags) {
    if (!tex) return;
    int tw = 0, th = 0;
    okay::pb::QueryTexture(g_renderer, tex, &tw, &th);
    okaycover::DrawCoverFill(dl, (ImTextureID)(intptr_t)tex, tw, th, a, b, rounding, flags);
}

// The art a game without a cover gets: a deep panel in the game's own colour (NameColor, so it never changes), two soft
// orbs and its initials, large. Drawn inside a..b only (the orbs never touch the rounded corners).
void DrawCoverPlaceholder(ImDrawList* dl, const std::string& name, ImVec2 a, ImVec2 b, float rounding, int flags) {
    okaycover::DrawCoverPlaceholder(dl, name, kAccent, a, b, rounding, flags);   // shared/CoverArt.cpp (OkayConsole draws the same)
}

// A game's cover filling a..b, else its placeholder art.
void DrawGameArt(ImDrawList* dl, const std::string& gamePath, const std::string& name, ImVec2 a, ImVec2 b, float rounding, int flags) {
    if (okay::ui2d::Tex tex = gamePath.empty() ? nullptr : GameCover(gamePath, std::max(b.x - a.x, b.y - a.y))) DrawCoverFill(dl, tex, a, b, rounding, flags);
    else DrawCoverPlaceholder(dl, name, a, b, rounding, flags);
}

// ---- Profile-picture (avatar) textures, loaded from a public URL ----------
// Downloaded once to a per-URL cache file, decoded via okay::DecodeImage, cached as an
// SDL texture. nullptr (cached) means "no avatar — draw the initial".
std::map<std::string, okay::ui2d::Tex> g_avatarCaches[2];
std::string* g_myAvatarSlot = nullptr;   // points at the Account card's cached avatar URL

// Avatar downloads used to block the render thread (a freeze the first time a
// friends/chat list showed uncached avatars). The network fetch now runs on a
// detached worker; decode + GPU upload stay on the main thread (local, fast).
okay::thr::Mutex*          g_avatarMutex = nullptr;   // guards the two sets below
std::set<std::string> g_avatarPending;         // URLs currently downloading
std::set<std::string> g_avatarFailed;          // URLs that failed (don't retry)
int AvatarDlWorker(void* p) {
    AvatarDl* d = (AvatarDl*)p;
    bool ok = false;
    try { ok = Download(d->url, d->path); } catch (...) {}
    std::error_code ec;
    if (g_avatarMutex) {
        okay::thr::LockMutex(g_avatarMutex);
        g_avatarPending.erase(d->url);
        if (!ok && !fs::exists(d->path, ec)) g_avatarFailed.insert(d->url);
        okay::thr::UnlockMutex(g_avatarMutex);
    }
    delete d;
    return 0;
}

okay::ui2d::Tex AvatarTexture(const std::string& url, float drawPx) {
    if (url.empty() || !g_renderer) return nullptr;
    // A picture drawn small is sampled from a copy averaged down to about its drawn size (64, 128 or 256 pixels on the long side):
    // sampling a 1000-pixel photo at 36 pixels skips most of its pixels and shimmers. 0 = the picture as it is (chat pictures).
    const int level = drawPx <= 0.0f ? 0 : drawPx <= 64.0f ? 64 : drawPx <= 128.0f ? 128 : drawPx <= 256.0f ? 256 : 0;
    const std::string key = PictureCacheKey(url, level);
    auto it = g_avatarCache.find(key);
    if (it != g_avatarCache.end()) return it->second;
    std::error_code ec;
    fs::path dir = fs::temp_directory_path(ec) / "okayspace_avatars";
    fs::create_directories(dir, ec);
    char name[32]; std::snprintf(name, sizeof(name), "%zu", std::hash<std::string>{}(url));
    fs::path cache = dir / (std::string(name) + ".img");
    if (fs::exists(cache, ec)) {
        // Already downloaded: decode + upload here (fast), then cache the texture.
        okay::ui2d::Tex tex = nullptr;
        int w = 0, h = 0;
        unsigned char* px = LoadRgbaFile(cache.string(), &w, &h, level ? level : kChatImageMaxSide);
        if (px) {
            tex = TextureFromRgba(g_renderer, px, w, h);
            std::free(px);
        }
        if (tex) { g_avatarCache[key] = tex; return tex; }
    }
    // Not on disk yet (or a bad decode): fetch in the background once, and show
    // the coloured-initial fallback until it lands. Never block the UI.
    if (!g_avatarMutex) g_avatarMutex = okay::thr::CreateMutex();
    bool kick = false;
    okay::thr::LockMutex(g_avatarMutex);
    if (g_avatarFailed.count(url)) { okay::thr::UnlockMutex(g_avatarMutex); return nullptr; }
    if (!g_avatarPending.count(url)) { g_avatarPending.insert(url); kick = true; }
    okay::thr::UnlockMutex(g_avatarMutex);
    if (kick) {
        AvatarDl* d = new AvatarDl{url, cache.string()};
        if (okay::thr::Thread* t = okay::thr::CreateThread(AvatarDlWorker, "okay-avdl", d)) okay::thr::DetachThread(t);
        else { okay::thr::LockMutex(g_avatarMutex); g_avatarPending.erase(url); okay::thr::UnlockMutex(g_avatarMutex); delete d; }
    }
    return nullptr;
}

// Draw a circular avatar: the image if the URL loads, else a colored initial.
void DrawAvatar(const std::string& url, const std::string& name, float size) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 ctr(p.x + size * 0.5f, p.y + size * 0.5f);
    okay::ui2d::Tex tex = AvatarTexture(url, size);
    if (tex) {
        dl->AddImageRounded((ImTextureID)(intptr_t)tex, p, ImVec2(p.x + size, p.y + size),
                            ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, size * 0.5f);
    } else {
        ImVec4 col = NameColor(name);
        dl->AddCircleFilled(ctr, size * 0.5f, ImGui::GetColorU32(ImVec4(col.x*0.55f, col.y*0.55f, col.z*0.55f, 1)), 32);
        char init[2] = { name.empty() ? '?' : (char)std::toupper((unsigned char)name[0]), 0 };
        ImVec2 ts = ImGui::CalcTextSize(init);
        dl->AddText(ImVec2(ctr.x - ts.x*0.5f, ctr.y - ts.y*0.5f), okaytheme::OnColorU32(), init);
    }
    ImGui::Dummy(ImVec2(size, size));
}

} // namespace okl
