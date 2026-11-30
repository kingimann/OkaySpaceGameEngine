// OkayConsole's pages drawn (PagesDraw.hpp). Our own drawing: rounded boxes and text in the theme's colours, the shared drawing
// kit of the home screen (HomeDraw.hpp: Pen, Ring, OnAccent), the launcher's no-cover art for store items and its name colours
// for pictures nobody uploaded (shared/CoverArt.hpp). Text on a fill is the fill's own "on" colour (4.5:1 or better).
#include "PagesDraw.hpp"
#include "SplashSteps.hpp"   // shared/: okay::SplashCube, the splash's OkaySpace mark
#include "OkayTheme.hpp"
#include "CoverArt.hpp"            // DrawCoverPlaceholder, NameColor
#include "ControllersPageUI.hpp"   // DrawPromptGlyph, DrawKeyCap: the input layer's own button pictures
#include "okay/Input/DeviceModel.hpp"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <functional>

namespace okay::console {
namespace {

Pen MakePen() { Pen p; ImGui::SetWindowFontScale(1.0f); p.base = ImGui::GetFontSize(); return p; }

// A click on a box: true once when it was clicked (an invisible button in the current window).
bool Clicked(const char* id, int n, const L::Rect& r, ImVec2 o) {
    if (r.w <= 0 || r.h <= 0) return false;
    ImGui::PushID(id); ImGui::PushID(n);
    ImGui::SetCursorScreenPos(ImVec2(o.x + r.x, o.y + r.y));
    const bool hit = ImGui::InvisibleButton("##hit", ImVec2(r.w, r.h));
    if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    ImGui::PopID(); ImGui::PopID();
    return hit;
}

// A round picture: the person's initials on their name colour (the launcher's no-picture look).
void Avatar(ImDrawList* dl, const Pen& pen, ImVec2 c, float d, const std::string& name, float px) {
    const ImVec4 col = okaycover::NameColor(name);
    dl->AddCircleFilled(c, d * 0.5f, okaytheme::U32(col), 40);
    const std::string ini = okayfriends::Initials(name);
    pen.Text(dl, px, ImVec2(c.x - pen.Width(ini, px) * 0.5f, c.y - px * 0.6f), OnAccent(col), ini);   // dark letters on a light colour
}
ImU32 PresenceU32(okayfriends::Presence p) {
    switch (p) {
        case okayfriends::Presence::InGame: case okayfriends::Presence::Online: return okaytheme::SuccessU32();
        case okayfriends::Presence::Away: return okaytheme::WarningU32();
        case okayfriends::Presence::Busy: return okaytheme::DangerU32();
        default: return okaytheme::OnColorU32(0.45f);
    }
}
// A row's background: the accent when it has the focus, a raised panel when it is chosen, nothing else.
void RowBack(ImDrawList* dl, const L::Rect& r, bool focus, bool chosen, const ImVec4& acc, float rounding, float u) {
    if (focus) {
        dl->AddRectFilled(P(r), Q(r), okaytheme::U32(acc), rounding);
        Ring(dl, r, std::round(4 * u), rounding, std::max(3.0f, std::round(4 * u)), acc);
    } else if (chosen) dl->AddRectFilled(P(r), Q(r), okaytheme::OnColorU32(0.12f), rounding);
}
void Badge(ImDrawList* dl, const Pen& pen, float px, ImVec2 rightMid, const std::string& text, const ImVec4& acc) {
    if (text.empty()) return;
    const float w = std::max(px * 1.6f, pen.Width(text, px) + px), h = px * 1.45f;
    const ImVec2 a(rightMid.x - w, rightMid.y - h * 0.5f);
    dl->AddRectFilled(a, ImVec2(rightMid.x, rightMid.y + h * 0.5f), okaytheme::U32(acc), h * 0.5f);
    pen.Text(dl, px, ImVec2(a.x + (w - pen.Width(text, px)) * 0.5f, rightMid.y - px * 0.6f), OnAccent(acc), text);
}
// A button: the accent when focused (or `primary`), a soft fill otherwise.
void Button(ImDrawList* dl, const Pen& pen, const L::Rect& r, const std::string& label, bool focus, bool primary, bool enabled,
            const ImVec4& acc, float px, float u) {
    const bool lit = enabled && (focus || primary);
    dl->AddRectFilled(P(r), Q(r), lit ? okaytheme::U32(acc) : okaytheme::OnColorU32(focus ? 0.30f : 0.16f), r.h * 0.5f);
    if (focus) Ring(dl, r, std::round(5 * u), r.h * 0.5f, std::max(3.0f, std::round(5 * u)), acc);
    const ImU32 ink = lit ? OnAccent(acc) : okaytheme::OnColorU32(enabled ? 0.95f : 0.55f);
    const float w = pen.Width(label, px);
    pen.Text(dl, px, ImVec2(r.x + (r.w - w) * 0.5f, r.y + (r.h - px * 1.2f) * 0.5f), ink, label, r.w - 2 * px * 0.5f);
}
void Bar(ImDrawList* dl, ImVec2 a, ImVec2 b, float f, const ImVec4& acc) {
    const float h = b.y - a.y;
    dl->AddRectFilled(a, b, okaytheme::OnColorU32(0.2f), h * 0.5f);
    if (f > 0.0f) dl->AddRectFilled(a, ImVec2(a.x + (b.x - a.x) * std::clamp(f, 0.0f, 1.0f), b.y), okaytheme::U32(acc), h * 0.5f);
}
// Words broken into lines that fit `w` (at most `maxLines`; the last one shortened).
std::vector<std::string> Wrap(const Pen& pen, const std::string& text, float px, float w, int maxLines) {
    std::vector<std::string> lines;
    std::string line, word;
    auto flush = [&] { if (!line.empty()) lines.push_back(line); line.clear(); };
    auto push = [&](const std::string& wd) {
        const std::string tryLine = line.empty() ? wd : line + " " + wd;
        if (pen.Width(tryLine, px) <= w || line.empty()) line = tryLine; else { flush(); line = wd; }
    };
    for (char c : text) {
        if (c == ' ' || c == '\n') { if (!word.empty()) push(word); word.clear(); if (c == '\n') flush(); }
        else word += c;
    }
    if (!word.empty()) push(word);
    flush();
    if ((int)lines.size() > maxLines) { lines.resize((std::size_t)maxLines); lines.back() += "\xE2\x80\xA6"; }
    return lines;
}

}  // namespace

std::string AgoText(long when, long now) {
    long s = now - when; if (s < 0) s = 0;
    if (s < 3600) return s < 120 ? "just now" : std::to_string(s / 60) + " minutes ago";
    if (s < 86400) return std::to_string(s / 3600) + (s < 7200 ? " hour ago" : " hours ago");
    return std::to_string(s / 86400) + (s < 172800 ? " day ago" : " days ago");
}

// ---- Friends ------------------------------------------------------------------------------------------------------------

PageResult DrawFriends(ImDrawList* dl, const Layout& lo, ImVec2 o, FriendsPage& page, const PageStyle& st, bool focused) {
    PageResult out;
    const Pen pen = MakePen();
    const Sizes& s = lo.s;
    const float u = s.u;
    const ImVec4 acc = st.accent;
    const TwoColumns tc = ComputeTwoColumns(lo);
    const auto& lines = page.Lines();
    const float headH = std::round(s.smallPx * 2.0f), rowH = tc.rowH, gap = std::round(8 * u);
    // Which lines show: from `top` down while they fit (headings are shorter).
    static int top = 0;
    {
        float y = 0; int first = top;
        if (page.LineIndex() < first) first = page.LineIndex();
        for (;;) {   // move `first` down until the focused line fits
            y = 0;
            for (int i = first; i <= page.LineIndex() && i < (int)lines.size(); ++i) y += (lines[(std::size_t)i].kind == FriendsPage::Line::Heading ? headH : rowH) + gap;
            if (y <= tc.list.h || first >= page.LineIndex()) break;
            ++first;
        }
        top = std::clamp(first, 0, std::max(0, (int)lines.size() - 1));
    }
    float y = tc.list.y;
    for (int i = top; i < (int)lines.size(); ++i) {
        const FriendsPage::Line& ln = lines[(std::size_t)i];
        const float h = ln.kind == FriendsPage::Line::Heading ? headH : rowH;
        if (y + h > tc.list.B()) break;
        const L::Rect r{tc.list.x, y, tc.list.w, h};
        const L::Rect R = Off(r, o);
        const bool focus = focused && page.Column() == 0 && page.LineIndex() == i;
        const bool chosen = page.LineIndex() == i;
        if (ln.kind == FriendsPage::Line::Heading) {
            std::string t = okayfriends::GroupTitle(ln.group);
            int n = 0; for (const auto& l2 : lines) if (l2.kind == FriendsPage::Line::Person && l2.group == ln.group) ++n;
            t += "  \xC2\xB7  " + std::to_string(n);
            pen.Text(dl, s.smallPx, ImVec2(R.x + std::round(8 * u), R.y + (R.h - s.smallPx * 1.2f) * 0.5f), okaytheme::OnColorU32(0.72f), t, R.w);
        } else if (ln.kind == FriendsPage::Line::Add) {
            RowBack(dl, R, focus, chosen && !focused, acc, s.rounding * 0.7f, u);
            const ImU32 ink = focus ? OnAccent(acc) : okaytheme::OnColorU32(0.95f);
            const float d = std::round(56 * u);
            const ImVec2 c(R.x + std::round(20 * u) + d * 0.5f, R.y + R.h * 0.5f);
            dl->AddCircle(c, d * 0.5f, ink, 40, std::max(2.0f, 2.5f * u));
            dl->AddLine(ImVec2(c.x - d * 0.22f, c.y), ImVec2(c.x + d * 0.22f, c.y), ink, std::max(2.0f, 3 * u));
            dl->AddLine(ImVec2(c.x, c.y - d * 0.22f), ImVec2(c.x, c.y + d * 0.22f), ink, std::max(2.0f, 3 * u));
            pen.Text(dl, s.bodyPx, ImVec2(c.x + d * 0.5f + std::round(20 * u), R.y + (R.h - s.bodyPx * 1.2f) * 0.5f), ink, "Add a friend");
            if (Clicked("fadd", i, r, o)) { page.FocusLine(i); out = page.Activate(); }
        } else {
            const okayfriends::Person& p = ln.p;
            RowBack(dl, R, focus, chosen && (!focused || page.Column() == 1), acc, s.rounding * 0.7f, u);
            const ImU32 ink = focus ? OnAccent(acc) : okaytheme::OnColorU32(0.95f);
            const ImU32 dim = focus ? OnAccent(acc) : okaytheme::OnColorU32(0.72f);
            const float d = std::round(56 * u);
            const ImVec2 c(R.x + std::round(20 * u) + d * 0.5f, R.y + R.h * 0.5f);
            Avatar(dl, pen, c, d, p.name, s.smallPx);
            const ImVec2 dc(c.x + d * 0.36f, c.y + d * 0.36f);
            dl->AddCircleFilled(dc, d * 0.15f, okaytheme::U32(okaytheme::kRaised), 16);
            dl->AddCircleFilled(dc, d * 0.105f, PresenceU32(p.presence()), 16);
            const float tx = c.x + d * 0.5f + std::round(20 * u), tw = R.R() - tx - std::round(80 * u);
            const float block = s.bodyPx * 1.2f + std::round(4 * u) + s.smallPx * 1.2f, ty = R.y + (R.h - block) * 0.5f;
            pen.Text(dl, s.bodyPx, ImVec2(tx, ty), ink, p.name, tw);
            pen.Text(dl, s.smallPx, ImVec2(tx, ty + s.bodyPx * 1.2f + std::round(4 * u)), dim, okayfriends::StatusLine(p, p.lastSeen > 0 ? "Last online " + AgoText(p.lastSeen, st.now) : std::string()), tw);
            if (p.unread > 0) Badge(dl, pen, s.smallPx, ImVec2(R.R() - std::round(20 * u), R.y + R.h * 0.5f), okayfriends::BadgeText(p.unread), focus ? okaytheme::WithAlpha(okaytheme::kDeep, 1.0f) : acc);
            if (Clicked("frow", i, r, o)) { page.FocusLine(i); out = page.Activate(); }
        }
        y += h + gap;
    }
    if (page.People().empty()) {
        pen.Text(dl, s.bodyPx, ImVec2(o.x + tc.list.x + std::round(8 * u), o.y + tc.list.y + rowH + std::round(24 * u)), okaytheme::OnColorU32(0.72f),
                 "No friends yet.", tc.list.w);
    }

    // ---- The focused person's profile and buttons ----
    const L::Rect D = Off(tc.detail, o);
    dl->AddRectFilled(P(D), Q(D), okaytheme::U32(okaytheme::kRaised, 0.85f), s.rounding);
    const float pad = std::round(40 * u);
    const okayfriends::Person* p = page.Focused();
    if (!p) {
        const bool add = !page.Lines().empty() && page.LineIndex() < (int)page.Lines().size() && page.Lines()[(std::size_t)page.LineIndex()].kind == FriendsPage::Line::Add;
        pen.Text(dl, s.titlePx * 0.8f, ImVec2(D.x + pad, D.y + pad), okaytheme::OnColorU32(1.0f), add ? "Add a friend" : "Friends", D.w - 2 * pad);
        const char* what = add ? "Type their user name with the on-screen keyboard. They get a friend request and can accept it in the launcher or here."
                               : "Your friends are the launcher's friends: the same account, no second sign-in.";
        float ly = D.y + pad + s.titlePx * 1.2f;
        for (const std::string& l : Wrap(pen, what, s.bodyPx, D.w - 2 * pad, 4)) { pen.Text(dl, s.bodyPx, ImVec2(D.x + pad, ly), okaytheme::OnColorU32(0.85f), l); ly += s.bodyPx * 1.35f; }
        return out;
    }
    const float big = std::round(160 * u);
    const ImVec2 ac(D.x + pad + big * 0.5f, D.y + pad + big * 0.5f);
    Avatar(dl, pen, ac, big, p->name, s.titlePx);
    const float tx = ac.x + big * 0.5f + pad, tw = D.R() - pad - tx;
    pen.Text(dl, s.titlePx, ImVec2(tx, D.y + pad + std::round(8 * u)), okaytheme::OnColorU32(1.0f), p->name, tw);
    if (!p->username.empty() && p->username != p->name)
        pen.Text(dl, s.smallPx, ImVec2(tx, D.y + pad + s.titlePx * 1.3f), okaytheme::OnColorU32(0.72f), "@" + p->username, tw);
    {
        const ImVec2 dc(tx + s.smallPx * 0.4f, D.y + pad + s.titlePx * 1.3f + s.smallPx * 1.6f + s.smallPx * 0.6f);
        dl->AddCircleFilled(dc, s.smallPx * 0.32f, PresenceU32(p->presence()), 16);
        pen.Text(dl, s.bodyPx, ImVec2(dc.x + s.smallPx, dc.y - s.bodyPx * 0.6f), ImGui::GetColorU32(okaytheme::AccentText(acc)),
                 okayfriends::StatusLine(*p, p->lastSeen > 0 ? "Last online " + AgoText(p->lastSeen, st.now) : std::string()), tw - s.smallPx);
    }
    float ly = D.y + pad + big + pad * 0.75f;
    if (const FriendProfile* fp = page.ProfileOf(p->id)) {
        auto field = [&](const char* label, const std::string& v) {
            if (v.empty() || ly + s.bodyPx * 2.6f > D.B() - pad - s.buttonH * 2.4f) return;
            pen.Text(dl, s.smallPx, ImVec2(D.x + pad, ly), okaytheme::OnColorU32(0.66f), label);
            pen.Text(dl, s.bodyPx, ImVec2(D.x + pad, ly + s.smallPx * 1.25f), okaytheme::OnColorU32(0.95f), v, D.w - 2 * pad);
            ly += s.smallPx * 1.25f + s.bodyPx * 1.25f + std::round(16 * u);
        };
        if (!fp->bio.empty()) {
            for (const std::string& l : Wrap(pen, fp->bio, s.bodyPx, D.w - 2 * pad, 3)) { pen.Text(dl, s.bodyPx, ImVec2(D.x + pad, ly), okaytheme::OnColorU32(0.88f), l); ly += s.bodyPx * 1.35f; }
            ly += std::round(12 * u);
        }
        field("Favourite game", fp->favoriteGame);
        field("Location", fp->location);
    }
    // The buttons, stacked at the bottom of the panel.
    const std::vector<okayfriends::MenuItem> acts = page.Actions();
    const float bw = std::min(D.w - 2 * pad, std::round(520 * u)), bh = s.buttonH, bg = std::round(16 * u);
    float by = D.B() - pad - (bh + bg) * (float)acts.size() + bg;
    for (std::size_t i = 0; i < acts.size(); ++i) {
        const L::Rect b{D.x + pad, by, bw, bh};
        const bool f = focused && page.Column() == 1 && page.ActionIndex() == (int)i;
        Button(dl, pen, b, acts[i].label, f, i == 0, acts[i].enabled, acc, s.bodyPx, u);
        if (Clicked("fact", (int)i, L::Rect{b.x - o.x, b.y - o.y, b.w, b.h}, o)) { page.FocusAction((int)i); out = page.Activate(); }
        by += bh + bg;
    }
    return out;
}

// ---- Messages -----------------------------------------------------------------------------------------------------------

PageResult DrawMessages(ImDrawList* dl, const Layout& lo, ImVec2 o, MessagesPage& page, const PageStyle& st, bool focused) {
    PageResult out;
    const Pen pen = MakePen();
    const Sizes& s = lo.s;
    const float u = s.u;
    const ImVec4 acc = st.accent;
    const TwoColumns tc = ComputeTwoColumns(lo);
    const auto& convs = page.Conversations();
    const float rowH = tc.rowH, gap = std::round(8 * u);
    static int top = 0;
    top = ListTop((int)convs.size(), page.ConversationIndex(), top, rowH + gap, tc.list.h);
    float y = tc.list.y;
    for (int i = top; i < (int)convs.size() && y + rowH <= tc.list.B(); ++i) {
        const Conversation& c = convs[(std::size_t)i];
        const L::Rect r{tc.list.x, y, tc.list.w, rowH};
        const L::Rect R = Off(r, o);
        const bool focus = focused && page.Column() == 0 && page.ConversationIndex() == i;
        const bool open = c.key == page.OpenKey();
        RowBack(dl, R, focus, open, acc, s.rounding * 0.7f, u);
        const ImU32 ink = focus ? OnAccent(acc) : okaytheme::OnColorU32(0.95f);
        const ImU32 dim = focus ? OnAccent(acc) : okaytheme::OnColorU32(0.72f);
        const float d = std::round(56 * u);
        const ImVec2 cc(R.x + std::round(20 * u) + d * 0.5f, R.y + R.h * 0.5f);
        Avatar(dl, pen, cc, d, c.title, s.smallPx);
        if (c.group) {   // a group: a second ring
            dl->AddCircle(cc, d * 0.5f + std::max(2.0f, 3 * u), okaytheme::OnColorU32(0.6f), 40, std::max(1.5f, 2 * u));
        } else if (c.online) {
            const ImVec2 dc(cc.x + d * 0.36f, cc.y + d * 0.36f);
            dl->AddCircleFilled(dc, d * 0.15f, okaytheme::U32(okaytheme::kRaised), 16);
            dl->AddCircleFilled(dc, d * 0.105f, okaytheme::SuccessU32(), 16);
        }
        const float tx = cc.x + d * 0.5f + std::round(20 * u), tw = R.R() - tx - std::round(90 * u);
        const float block = s.bodyPx * 1.2f + std::round(4 * u) + s.smallPx * 1.2f, ty = R.y + (R.h - block) * 0.5f;
        pen.Text(dl, s.bodyPx, ImVec2(tx, ty), ink, c.title, tw);
        pen.Text(dl, s.smallPx, ImVec2(tx, ty + s.bodyPx * 1.2f + std::round(4 * u)), dim, c.preview, tw);
        if (c.unread > 0) Badge(dl, pen, s.smallPx, ImVec2(R.R() - std::round(20 * u), R.y + R.h * 0.5f), okayfriends::BadgeText(c.unread), focus ? okaytheme::WithAlpha(okaytheme::kDeep, 1.0f) : acc);
        if (Clicked("conv", i, r, o)) { page.FocusConversation(i); out = page.Activate(); }
        y += rowH + gap;
    }
    if (convs.empty())
        pen.Text(dl, s.bodyPx, ImVec2(o.x + tc.list.x, o.y + tc.list.y + std::round(12 * u)), okaytheme::OnColorU32(0.72f),
                 "No conversations yet. Send a friend a message from Friends.", tc.list.w);

    // ---- The open conversation ----
    const L::Rect D = Off(tc.detail, o);
    dl->AddRectFilled(P(D), Q(D), okaytheme::U32(okaytheme::kRaised, 0.85f), s.rounding);
    const float pad = std::round(32 * u);
    const Conversation* oc = page.Open();
    if (!oc && page.OpenKey().empty()) {
        pen.Text(dl, s.titlePx * 0.8f, ImVec2(D.x + pad, D.y + pad), okaytheme::OnColorU32(1.0f), "Messages", D.w - 2 * pad);
        pen.Text(dl, s.bodyPx, ImVec2(D.x + pad, D.y + pad + s.titlePx * 1.2f), okaytheme::OnColorU32(0.85f),
                 "Choose a conversation on the left.", D.w - 2 * pad);
        return out;
    }
    pen.Text(dl, s.titlePx * 0.7f, ImVec2(D.x + pad, D.y + pad * 0.75f), okaytheme::OnColorU32(1.0f), oc ? oc->title : std::string("Conversation"), D.w - 2 * pad);
    if (oc && oc->group) pen.Text(dl, s.smallPx, ImVec2(D.x + pad, D.y + pad * 0.75f + s.titlePx * 0.9f), okaytheme::OnColorU32(0.72f),
                                  std::to_string(oc->members) + " members", D.w - 2 * pad);
    // The composer at the bottom.
    const L::Rect comp{D.x + pad, D.B() - pad - s.buttonH, D.w - 2 * pad, s.buttonH};
    const bool cf = focused && page.Column() == 1;
    dl->AddRectFilled(P(comp), Q(comp), cf ? okaytheme::U32(acc) : okaytheme::OnColorU32(0.14f), comp.h * 0.5f);
    if (cf) Ring(dl, comp, std::round(5 * u), comp.h * 0.5f, std::max(3.0f, std::round(5 * u)), acc);
    pen.Text(dl, s.bodyPx, ImVec2(comp.x + std::round(32 * u), comp.y + (comp.h - s.bodyPx * 1.2f) * 0.5f), cf ? OnAccent(acc) : okaytheme::OnColorU32(0.8f),
             "Write a message\xE2\x80\xA6", comp.w - std::round(64 * u));
    if (Clicked("compose", 0, L::Rect{comp.x - o.x, comp.y - o.y, comp.w, comp.h}, o)) { page.FocusCompose(); out = page.Activate(); }
    // The messages, newest at the bottom, scrolled up by Scroll() messages; bubbles wrap.
    const auto& th = page.Thread();
    const float maxW = std::round((D.w - 2 * pad) * 0.72f), bpad = std::round(18 * u), lineH = s.bodyPx * 1.3f;
    const float areaTop = D.y + pad * 0.75f + s.titlePx * 0.9f + s.smallPx * 1.6f, areaBot = comp.y - std::round(20 * u);
    float by = areaBot;
    dl->PushClipRect(ImVec2(D.x, areaTop), ImVec2(D.R(), areaBot));
    for (int i = (int)th.size() - 1 - page.Scroll(); i >= 0 && by > areaTop; --i) {
        const ChatLine& m = th[(std::size_t)i];
        const std::vector<std::string> ls = Wrap(pen, m.body, s.bodyPx, maxW - 2 * bpad, 8);
        float w = 0; for (const std::string& l : ls) w = std::max(w, pen.Width(l, s.bodyPx));
        const bool showSender = oc && oc->group && !m.mine;
        const float h = bpad * 2 + lineH * (float)ls.size() + (showSender ? s.smallPx * 1.3f : 0.0f);
        const float bw = std::min(maxW, std::max(w, showSender ? pen.Width(m.sender, s.smallPx) : 0.0f) + 2 * bpad);
        by -= h;
        const float bx = m.mine ? D.R() - pad - bw : D.x + pad;
        dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw, by + h), m.mine ? okaytheme::U32(acc) : okaytheme::OnColorU32(0.16f), std::round(22 * u));
        const ImU32 ink = m.mine ? OnAccent(acc) : okaytheme::OnColorU32(0.95f);
        float ty = by + bpad;
        if (showSender) { pen.Text(dl, s.smallPx, ImVec2(bx + bpad, ty), okaytheme::OnColorU32(0.75f), m.sender, bw - 2 * bpad); ty += s.smallPx * 1.3f; }
        for (const std::string& l : ls) { pen.Text(dl, s.bodyPx, ImVec2(bx + bpad, ty), ink, l); ty += lineH; }
        by -= std::round(14 * u);
    }
    dl->PopClipRect();
    if (th.empty()) pen.Text(dl, s.bodyPx, ImVec2(D.x + pad, areaBot - s.bodyPx * 1.4f), okaytheme::OnColorU32(0.72f), "No messages yet. Say hello.", D.w - 2 * pad);
    return out;
}

// ---- Store --------------------------------------------------------------------------------------------------------------

PageResult DrawStore(ImDrawList* dl, const Layout& lo, ImVec2 o, StorePage& page, const PageStyle& st, bool focused) {
    PageResult out;
    const Pen pen = MakePen();
    const Sizes& s = lo.s;
    const float u = s.u;
    const ImVec4 acc = st.accent;
    const StoreGrid g = ComputeStoreGrid(lo);
    page.SetColumns(g.cols);
    // The switch: Browse | Downloads (n)
    {
        const int rows = (int)page.Queue().size();   // the number of rows the Downloads list shows
        const std::string dlLabel = rows ? "Downloads  \xC2\xB7  " + std::to_string(rows) : std::string("Downloads");
        const L::Rect rs[2] = {g.browse, g.downloads};
        const std::string labels[2] = {"Browse", dlLabel};
        for (int i = 0; i < 2; ++i) {
            const L::Rect r = Off(rs[i], o);
            const bool cur = (int)page.CurrentView() == i, f = focused && page.OnSwitch() && cur;
            dl->AddRectFilled(P(r), Q(r), f ? okaytheme::U32(acc) : okaytheme::OnColorU32(cur ? 0.20f : 0.08f), r.h * 0.5f);
            if (f) Ring(dl, r, std::round(4 * u), r.h * 0.5f, std::max(3.0f, std::round(4 * u)), acc);
            const float w = pen.Width(labels[i], s.bodyPx);
            pen.Text(dl, s.bodyPx, ImVec2(r.x + (r.w - w) * 0.5f, r.y + (r.h - s.bodyPx * 1.2f) * 0.5f), f ? OnAccent(acc) : okaytheme::OnColorU32(cur ? 1.0f : 0.72f), labels[i]);
            if (Clicked("sw", i, rs[i], o)) { page.ShowView((StorePage::View)i); out = PageResult(PageCmd::SwitchView); }
        }
    }
    const L::Rect A = Off(g.area, o);
    if (page.CurrentView() == StorePage::Browse) {
        const auto& items = page.Items();
        if (page.Details() && page.FocusedItem()) {   // ---- an item's page ----
            const StoreItem& it = *page.FocusedItem();
            const float artW = std::min(A.w * 0.45f, A.h * 1.4f), artH = std::min(A.h, artW / 1.4f);
            okaycover::DrawCoverPlaceholder(dl, it.title, acc, ImVec2(A.x, A.y), ImVec2(A.x + artW, A.y + artH), s.rounding, 0, true);
            const float tx = A.x + artW + std::round(48 * u), tw = A.R() - tx;
            float ty = A.y;
            pen.Text(dl, s.titlePx, ImVec2(tx, ty), okaytheme::OnColorU32(1.0f), it.title, tw); ty += s.titlePx * 1.3f;
            const std::string by = (it.author.empty() ? std::string("Unknown maker") : "By " + it.author) + "  \xC2\xB7  " +
                                   (it.kind.empty() ? std::string("game") : it.kind) + "  \xC2\xB7  " + std::to_string(it.downloads) + " downloads";
            pen.Text(dl, s.smallPx, ImVec2(tx, ty), ImGui::GetColorU32(okaytheme::AccentText(acc)), by, tw); ty += s.smallPx * 1.6f;
            for (const std::string& l : Wrap(pen, it.description.empty() ? std::string("No description.") : it.description, s.bodyPx, tw, 6)) {
                pen.Text(dl, s.bodyPx, ImVec2(tx, ty), okaytheme::OnColorU32(0.88f), l); ty += s.bodyPx * 1.35f;
            }
            ty += std::round(16 * u);
            pen.Text(dl, s.smallPx, ImVec2(tx, ty), okaytheme::OnColorU32(0.72f), "Community uploads are not checked by OkaySpace: only get games from people you trust.", tw);
            const L::Rect b{tx, A.y + artH - s.buttonH, std::max(std::round(300 * u), pen.Width(ItemStateLabel(it.state), s.bodyPx) + std::round(96 * u)), s.buttonH};
            const bool can = ItemStatePressable(it.state);
            std::string lbl = ItemStateLabel(it.state);
            if (it.state == ItemState::Downloading && it.progress >= 0.0f) lbl += "  " + std::to_string((int)(it.progress * 100.0f)) + "%";
            Button(dl, pen, b, lbl, focused && can, true, can, acc, s.bodyPx, u);
            if (it.progress >= 0.0f) Bar(dl, ImVec2(b.x, b.B() + std::round(10 * u)), ImVec2(b.R(), b.B() + std::round(10 * u) + std::max(3.0f, 6 * u)), it.progress, acc);
            if (can && Clicked("get", 0, L::Rect{b.x - o.x, b.y - o.y, b.w, b.h}, o)) out = page.Activate();
            return out;
        }
        if (items.empty()) {
            pen.Text(dl, s.bodyPx, ImVec2(A.x, A.y), okaytheme::OnColorU32(0.78f), "Nothing in the Store yet, or it could not be reached. It is the launcher's Marketplace.", A.w);
            return out;
        }
        const float rowStep = g.cardH + s.bodyPx * 1.3f + s.smallPx * 1.3f + g.gap;
        static int topRow = 0;
        const int focusRow = page.ItemIndex() / g.cols, nRows = ((int)items.size() + g.cols - 1) / g.cols;
        topRow = ListTop(nRows, focusRow, topRow, rowStep, g.area.h);
        dl->PushClipRect(ImVec2(A.x - 20 * u, A.y - 20 * u), ImVec2(A.R() + 20 * u, A.B()));
        for (int i = topRow * g.cols; i < (int)items.size(); ++i) {
            const int row = i / g.cols - topRow, col = i % g.cols;
            const L::Rect r{g.area.x + (g.cardW + g.gap) * (float)col, g.area.y + rowStep * (float)row, g.cardW, g.cardH};
            if (r.y + g.cardH > g.area.B() + 1) break;
            const L::Rect R = Off(r, o);
            const StoreItem& it = items[(std::size_t)i];
            const bool f = focused && !page.OnSwitch() && page.ItemIndex() == i;
            okaycover::DrawCoverPlaceholder(dl, it.title, acc, P(R), Q(R), s.rounding, 0, true);
            if (!f) dl->AddRectFilled(P(R), Q(R), okaytheme::Shade(60), s.rounding);
            if (f) Ring(dl, R, s.ring, s.rounding, std::max(2.0f, std::round(4 * u)), acc);
            if (it.state != ItemState::Get) {   // the state on a pill in the corner
                const std::string t = ItemStateLabel(it.state);
                const float pw = pen.Width(t, s.smallPx) + std::round(24 * u), ph = s.smallPx * 1.5f;
                const ImVec2 pa(R.x + std::round(12 * u), R.y + std::round(12 * u));
                dl->AddRectFilled(pa, ImVec2(pa.x + pw, pa.y + ph), okaytheme::U32(okaytheme::kDeep, 0.9f), ph * 0.5f);
                pen.Text(dl, s.smallPx, ImVec2(pa.x + std::round(12 * u), pa.y + (ph - s.smallPx * 1.2f) * 0.5f), okaytheme::OnColorU32(1.0f), t);
            }
            if (it.progress >= 0.0f) Bar(dl, ImVec2(R.x + 12 * u, R.B() - 20 * u), ImVec2(R.R() - 12 * u, R.B() - 12 * u), it.progress, acc);
            pen.Text(dl, s.bodyPx, ImVec2(R.x, R.B() + std::round(8 * u)), okaytheme::OnColorU32(f ? 1.0f : 0.9f), it.title, R.w);
            pen.Text(dl, s.smallPx, ImVec2(R.x, R.B() + std::round(8 * u) + s.bodyPx * 1.25f), okaytheme::OnColorU32(0.72f),
                     it.author.empty() ? std::string("Community") : "By " + it.author, R.w);
            if (Clicked("item", i, L::Rect{r.x, r.y, r.w, r.h}, o)) { page.FocusItem(i); out = page.Activate(); }
        }
        dl->PopClipRect();
        return out;
    }
    // ---- Downloads: the install queue ----
    const auto& q = page.Queue();
    if (q.empty()) {
        pen.Text(dl, s.bodyPx, ImVec2(A.x, A.y), okaytheme::OnColorU32(0.78f), "Nothing downloading. Games you get in Browse are installed from here.", A.w);
        return out;
    }
    const float rowH = std::round(s.bodyPx * 1.3f + s.smallPx * 1.3f + 52 * u), gap = std::round(12 * u);
    static int top = 0;
    top = ListTop((int)q.size(), page.RowIndex(), top, rowH + gap, g.area.h);
    float y = A.y;
    for (int i = top; i < (int)q.size() && y + rowH <= A.B(); ++i) {
        const QueueRow& r = q[(std::size_t)i];
        const L::Rect R{A.x, y, A.w, rowH};
        const bool chosen = focused && !page.OnSwitch() && page.RowIndex() == i;
        dl->AddRectFilled(P(R), Q(R), okaytheme::U32(okaytheme::kRaised, chosen ? 0.98f : 0.82f), s.rounding * 0.7f);
        if (chosen) dl->AddRect(P(R), Q(R), okaytheme::OnColorU32(0.5f), s.rounding * 0.7f, 0, std::max(1.5f, 2 * u));
        const float pad = std::round(24 * u);
        const std::vector<QueueAct> acts = QueueActsFor(r.status);
        const float bw = std::round(190 * u), bh = std::round(s.buttonH * 0.8f), bgap = std::round(14 * u);
        const float buttonsW = (bw + bgap) * (float)acts.size();
        const float tw = R.w - 2 * pad - buttonsW;
        pen.Text(dl, s.bodyPx, ImVec2(R.x + pad, R.y + pad * 0.6f), okaytheme::OnColorU32(1.0f), r.title, tw * 0.65f);
        const std::string stt = QueueStatusText(r.status);
        const ImU32 sc = r.status == 3 ? okaytheme::DangerU32() : r.status == 2 ? okaytheme::SuccessU32() : r.status == 5 || r.status == 4 ? okaytheme::WarningU32()
                       : ImGui::GetColorU32(okaytheme::AccentText(acc));
        pen.Text(dl, s.smallPx, ImVec2(R.x + pad + tw - pen.Width(stt, s.smallPx), R.y + pad * 0.6f + (s.bodyPx - s.smallPx) * 0.6f), sc, stt);
        const float barY = R.y + pad * 0.6f + s.bodyPx * 1.35f;
        Bar(dl, ImVec2(R.x + pad, barY), ImVec2(R.x + pad + tw, barY + std::max(4.0f, 8 * u)), r.status == 2 ? 1.0f : r.progress, acc);
        pen.Text(dl, s.smallPx, ImVec2(R.x + pad, barY + std::round(16 * u)), okaytheme::OnColorU32(0.75f), r.detail, tw);
        float bx = R.R() - pad - buttonsW + bgap;
        for (std::size_t k = 0; k < acts.size(); ++k) {
            const L::Rect b{bx, R.y + (R.h - bh) * 0.5f, bw, bh};
            Button(dl, pen, b, QueueActLabel(acts[k]), chosen && page.ButtonIndex() == (int)k, false, true, acc, s.smallPx, u);
            if (Clicked("qa", i * 8 + (int)k, L::Rect{b.x - o.x, b.y - o.y, b.w, b.h}, o)) { page.FocusRow(i, (int)k); out = page.Activate(); }
            bx += bw + bgap;
        }
        y += rowH + gap;
    }
    return out;
}

// ---- The on-screen keyboard ----

okaykb::PadResult DrawKeyboard(okaykb::PadKeyboard& kb, const Layout& lo, const PageStyle& st) {
    okaykb::PadResult out = okaykb::PadResult::None;
    if (!kb.IsOpen()) return out;
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, okaytheme::WithAlpha(okaytheme::kDeep, 0.0f));
    ImGui::Begin("##consolekeyboard", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const Pen pen = MakePen();
    const Sizes& s = lo.s;
    const float u = s.u;
    const ImVec2 o = vp->Pos;
    const float W = vp->Size.x, H = vp->Size.y;
    const ImVec4 acc = st.accent;
    dl->AddRectFilled(o, ImVec2(o.x + W, o.y + H), okaytheme::Shade(150));
    // The panel: the lower part of the screen, centred, at most 1400 units wide.
    const float pw = std::min(W - 2 * s.margin, std::round(1400 * u)), ph = std::min(H * 0.62f, std::round(640 * u));
    const okaykb::KbBox panel{o.x + (W - pw) * 0.5f, o.y + H - ph - std::round(80 * u), pw, ph};
    dl->AddRectFilled(ImVec2(panel.x, panel.y), ImVec2(panel.R(), panel.B()), okaytheme::U32(okaytheme::kRaised, 1.0f), s.rounding);
    const okaykb::PadKeyboardLayout kl = okaykb::LayoutPadKeyboard(panel, kb.Rows(), s.bodyPx * 1.3f, s.titlePx * 0.9f);
    pen.Text(dl, s.bodyPx, ImVec2(kl.title.x, kl.title.y), okaytheme::OnColorU32(0.85f), kb.Title(), kl.title.w);
    dl->AddRectFilled(ImVec2(kl.field.x, kl.field.y), ImVec2(kl.field.R(), kl.field.B()), okaytheme::U32(okaytheme::kDeep, 1.0f), std::round(12 * u));
    {
        const float fpx = s.bodyPx * 1.15f, pad = std::round(20 * u);
        std::string t = kb.Text();
        while (!t.empty() && pen.Width(t, fpx) > kl.field.w - 3 * pad) {   // the end shows: drop whole characters from the front
            t.erase(0, 1);
            while (!t.empty() && ((unsigned char)t[0] & 0xC0) == 0x80) t.erase(0, 1);
        }
        const float ty = kl.field.y + (kl.field.h - fpx * 1.2f) * 0.5f, tx = kl.field.x + pad;
        pen.Text(dl, fpx, ImVec2(tx, ty), okaytheme::OnColorU32(1.0f), t);
        const float cx = tx + pen.Width(t, fpx) + std::round(3 * u);
        if (std::fmod(ImGui::GetTime(), 1.0) < 0.6) dl->AddLine(ImVec2(cx, ty), ImVec2(cx, ty + fpx * 1.2f), okaytheme::U32(acc), std::max(2.0f, 3 * u));
    }
    const auto& rows = kb.Rows();
    for (std::size_t r = 0; r < rows.size() && r < kl.keys.size(); ++r) {
        for (std::size_t c = 0; c < rows[r].size() && c < kl.keys[r].size(); ++c) {
            const okaykb::PadKey& k = rows[r][c];
            const okaykb::KbBox& b = kl.keys[r][c];
            const L::Rect R{b.x, b.y, b.w, b.h};
            const bool f = kb.Row() == (int)r && kb.Col() == (int)c;
            const bool special = k.kind != okaykb::KeyKind::Char;
            const bool on = k.kind == okaykb::KeyKind::Shift && kb.ShiftOn();
            const bool done = k.kind == okaykb::KeyKind::Enter;
            ImU32 fill = special ? okaytheme::OnColorU32(0.22f) : okaytheme::OnColorU32(0.12f);
            if (done || on || f) fill = okaytheme::U32(acc);
            dl->AddRectFilled(P(R), Q(R), fill, std::round(12 * u));
            if (f) Ring(dl, R, std::round(4 * u), std::round(12 * u), std::max(3.0f, std::round(4 * u)), acc);
            const float px = special ? s.smallPx : s.bodyPx * 1.1f;
            std::string label = k.label;
            if (k.kind == okaykb::KeyKind::Shift && kb.CapsLock()) label = "Caps";
            const float lw = pen.Width(label, px);
            pen.Text(dl, px, ImVec2(R.x + (R.w - lw) * 0.5f, R.y + (R.h - px * 1.2f) * 0.5f), (done || on || f) ? OnAccent(acc) : okaytheme::OnColorU32(0.95f), label, R.w);
            if (Clicked("key", (int)(r * 32 + c), L::Rect{R.x - o.x, R.y - o.y, R.w, R.h}, o)) { kb.FocusKey((int)r, (int)c); out = kb.Press(); }
        }
    }
    // The buttons' hints, under the panel.
    {
        struct H { int pad; const char* key; const char* words; };
        const H hs[] = {{okay::Input::PadA, "Enter", "Type"}, {okay::Input::PadX, "Backspace", "Delete"}, {okay::Input::PadY, "Space", "Space"},
                        {okay::Input::PadLB, "", "Shift"}, {okay::Input::PadStart, "", "Done"}, {okay::Input::PadB, "Esc", "Cancel"}};
        const float hh = std::round(44 * u), g = std::round(hh * 0.8f);
        float x = panel.x;
        const float cy = panel.B() + std::round(40 * u);
        for (const H& h : hs) {
            if (!st.padActive && !*h.key) continue;
            pen.Size(s.hintPx * 0.72f);
            float w = g;
            if (st.padActive) {
                const okay::PromptGlyph gl = okay::PromptGlyphFor(st.padStyle, h.pad);
                w = gl.shape == okay::PromptShape::Letter ? std::max(g, ImGui::CalcTextSize(gl.text.c_str()).x + g * 0.5f) : g;
                okaycontrollers::DrawPromptGlyph(dl, ImVec2(x + w * 0.5f, cy), g, gl, false);
            } else {
                w = std::max(g, ImGui::CalcTextSize(h.key).x + g * 0.5f);
                okaycontrollers::DrawKeyCap(dl, ImVec2(x + w * 0.5f, cy), g, h.key);
            }
            x += w + g * 0.35f;
            pen.Text(dl, s.hintPx, ImVec2(x, cy - s.hintPx * 0.62f), okaytheme::OnColorU32(0.92f), h.words);
            x += pen.Width(h.words, s.hintPx) + std::round(36 * u);
        }
    }
    ImGui::SetWindowFontScale(1.0f);
    ImGui::End();
    return out;
}

// ---- A toast ------------------------------------------------------------------------------------------------------------

void DrawToast(const Layout& lo, const std::string& title, const std::string& body, float t, const PageStyle& st) {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const Sizes& s = lo.s;
    const float u = s.u;
    const float w = std::min(vp->Size.x - 2 * s.margin, std::round(620 * u)), h = std::round(s.bodyPx * 1.3f + s.smallPx * 1.3f + 48 * u);
    // In over the first 8% of its time, out over the last 10%.
    const float in = std::clamp(t / 0.08f, 0.0f, 1.0f), outF = std::clamp((1.0f - t) / 0.10f, 0.0f, 1.0f);
    const float a = std::min(in, outF), slide = (1.0f - in) * std::round(40 * u);
    const ImVec2 p(vp->Pos.x + vp->Size.x - s.margin - w, vp->Pos.y + lo.topBar.B() + std::round(24 * u) - slide);
    ImGui::SetNextWindowPos(p);
    ImGui::SetNextWindowSize(ImVec2(w, h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, okaytheme::WithAlpha(okaytheme::kDeep, 0.0f));
    ImGui::Begin("##consoletoast", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoInputs |
                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const Pen pen = MakePen();
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), okaytheme::U32(okaytheme::kRaised, a), s.rounding);
    dl->AddRectFilled(p, ImVec2(p.x + std::round(8 * u), p.y + h), okaytheme::U32(st.accent, a), s.rounding);
    const float pad = std::round(28 * u);
    pen.Text(dl, s.bodyPx, ImVec2(p.x + pad, p.y + std::round(20 * u)), okaytheme::OnColorU32(a), title, w - 2 * pad);
    pen.Text(dl, s.smallPx, ImVec2(p.x + pad, p.y + std::round(20 * u) + s.bodyPx * 1.3f), okaytheme::OnColorU32(0.8f * a), body, w - 2 * pad);
    ImGui::SetWindowFontScale(1.0f);
    ImGui::End();
}


// ---- The loading screen and the game start screen (Loading.hpp) ----
namespace {
// A full-window layer of its own, above the screen under it, taking no input.
ImDrawList* BeginCover(const char* id) {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, okaytheme::WithAlpha(okaytheme::kDeep, 0.0f));
    ImGui::Begin(id, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoInputs |
                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
    return ImGui::GetWindowDrawList();
}
// The OkaySpace mark: the splash's isometric cube (okay::SplashCube) in the accent's three shades, with a rim on its top edges.
void DrawMark(ImDrawList* dl, ImVec2 c, float size, const ImVec4& acc, float a) {
    const okay::SplashCubeMark k = okay::SplashCube(c.x, c.y, size);
    auto P = [](const okay::SplashCubeMark::P& p) { return ImVec2(p.x, p.y); };
    auto shade = [&](float m) { return ImGui::GetColorU32(ImVec4(acc.x * m, acc.y * m, acc.z * m, a)); };
    dl->AddQuadFilled(P(k.top), P(k.right), P(k.mid), P(k.left), shade(1.0f));
    dl->AddQuadFilled(P(k.left), P(k.mid), P(k.midBottom), P(k.leftBottom), shade(0.52f));
    dl->AddQuadFilled(P(k.mid), P(k.right), P(k.rightBottom), P(k.midBottom), shade(0.76f));
    const ImU32 rim = ImGui::GetColorU32(ImVec4(acc.x + (1 - acc.x) * 0.6f, acc.y + (1 - acc.y) * 0.6f, acc.z + (1 - acc.z) * 0.6f, 0.9f * a));
    dl->AddLine(P(k.top), P(k.left), rim, std::max(1.5f, size * 0.02f));
    dl->AddLine(P(k.top), P(k.right), rim, std::max(1.5f, size * 0.02f));
}
}  // namespace

void DrawLoading(const Layout& lo, const std::string& status, float progress, float opacity, double timeSec, const PageStyle& st,
                 const std::string& footer) {
    if (opacity <= 0.0f) return;
    ImDrawList* dl = BeginCover("##consoleloading");
    const Pen pen = MakePen();
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 o = vp->Pos;
    const float W = vp->Size.x, H = vp->Size.y, u = lo.s.u, a = std::clamp(opacity, 0.0f, 1.0f);
    dl->AddRectFilled(o, ImVec2(o.x + W, o.y + H), okaytheme::U32(okaytheme::kDeep, a));
    // A soft glow behind the mark that breathes (a time-based sine: cheap, smooth at any frame rate).
    const float pulse = 0.5f + 0.5f * (float)std::sin(timeSec * 1.6);
    const ImVec2 c(o.x + W * 0.5f, o.y + H * 0.42f + (float)std::sin(timeSec * 2.2) * 5.0f * u);
    for (int i = 6; i >= 1; --i)
        dl->AddCircleFilled(c, (90.0f + 22.0f * i + pulse * 18.0f) * u, okaytheme::U32(st.accent, a * 0.025f * (7 - i)), 48);
    DrawMark(dl, c, std::round(150 * u), st.accent, a);
    // The words and the bar.
    const float px = lo.s.bodyPx, barW = std::round(std::min(W * 0.4f, 620 * u)), barH = std::max(4.0f, std::round(8 * u));
    const float y = o.y + H * 0.42f + std::round(150 * u);
    const float tw = pen.Width(status, px);
    pen.Text(dl, px, ImVec2(o.x + (W - std::min(tw, W - 2 * lo.s.margin)) * 0.5f, y), okaytheme::OnColorU32(0.92f * a), status, W - 2 * lo.s.margin);
    const ImVec2 b0(o.x + (W - barW) * 0.5f, y + px * 1.6f), b1(b0.x + barW, b0.y + barH);
    dl->AddRectFilled(b0, b1, okaytheme::OnColorU32(0.14f * a), barH * 0.5f);
    const float f = std::clamp(progress, 0.0f, 1.0f);
    if (f > 0.0f) dl->AddRectFilled(b0, ImVec2(b0.x + std::max(barH, barW * f), b1.y), okaytheme::U32(st.accent, a), barH * 0.5f);
    if (!footer.empty()) {
        const float fw = pen.Width(footer, lo.s.smallPx);
        pen.Text(dl, lo.s.smallPx, ImVec2(o.x + (W - fw) * 0.5f, o.y + H - lo.s.margin - lo.s.smallPx), okaytheme::OnColorU32(0.55f * a), footer);
    }
    ImGui::End();
}

void DrawGameStart(const Layout& lo, const Tile& game, const std::string& words, float opacity, double timeSec, const PageStyle& st,
                   const std::function<void(ImDrawList*, const Tile&, ImVec2, ImVec2, float, bool)>& drawArt) {
    if (opacity <= 0.0f) return;
    ImDrawList* dl = BeginCover("##consolegamestart");
    const Pen pen = MakePen();
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 o = vp->Pos;
    const float W = vp->Size.x, H = vp->Size.y, u = lo.s.u, a = std::clamp(opacity, 0.0f, 1.0f);
    dl->AddRectFilled(o, ImVec2(o.x + W, o.y + H), okaytheme::U32(okaytheme::kDeep, a));
    if (drawArt) {   // the cover over the whole screen, darkened, and once more in the middle
        drawArt(dl, game, o, ImVec2(o.x + W, o.y + H), 0.0f, true);
        dl->AddRectFilled(o, ImVec2(o.x + W, o.y + H), okaytheme::U32(okaytheme::kDeep, 0.72f));
        const float cw = std::round(360 * u), ch = std::round(360 * u);
        const ImVec2 c0(o.x + (W - cw) * 0.5f, o.y + H * 0.40f - ch * 0.5f);
        drawArt(dl, game, c0, ImVec2(c0.x + cw, c0.y + ch), lo.s.rounding, false);
    }
    if (a < 1.0f) dl->AddRectFilled(o, ImVec2(o.x + W, o.y + H), okaytheme::U32(okaytheme::kDeep, 1.0f - a));   // the fade
    const float px = std::round(lo.s.bodyPx * 1.3f), y = o.y + H * 0.40f + std::round(220 * u);
    const float tw = pen.Width(words, px);
    pen.Text(dl, px, ImVec2(o.x + (W - std::min(tw, W - 2 * lo.s.margin)) * 0.5f, y), okaytheme::OnColorU32(a), words, W - 2 * lo.s.margin);
    // A small spinner of dots under the words (time-based).
    const ImVec2 sc(o.x + W * 0.5f, y + px * 2.2f);
    for (int i = 0; i < 8; ++i) {
        const float ang = (float)i / 8.0f * 6.2831853f, lit = (float)std::fmod(timeSec * 1.2 + 1.0 - i / 8.0, 1.0);
        dl->AddCircleFilled(ImVec2(sc.x + std::cos(ang) * 18 * u, sc.y + std::sin(ang) * 18 * u), std::max(2.0f, 4 * u),
                            okaytheme::U32(st.accent, a * (0.25f + 0.75f * lit)), 12);
    }
    ImGui::End();
}

}  // namespace okay::console
