// The start screen: the cards (one plain sentence each), when it shows, how it is laid out, and what is remembered.
#include "test_framework.hpp"
#include "VisualScriptModel.hpp"
#include "VisualScriptStart.hpp"
#include "VisualScriptUsagePrefs.hpp"
#include "VisualScriptGlossary.hpp"
#include <cstdio>
#include <string>

using namespace okay::editor::vsed;

int main() {
    RUN_SUITE("vs_start");
    auto sink = okay::Log::sink;
    okay::Log::sink = [](okay::Log::Level, const std::string&) {};

    // Cards: 6 to 8, one per recipe, a short plain sentence each, in words a 10 year old knows.
    const auto cards = VsStartCards();
    CHECK(cards.size() >= 6 && cards.size() <= 8);
    for (const VsStartCard& c : cards) {
        CHECK(c.recipe >= 0 && c.recipe < VsRecipeCount());
        CHECK(!c.title.empty() && !c.line.empty());
        CHECK(c.line.size() < 110);
        CHECK(c.line.find("Example") == std::string::npos);
        CHECK(c.line.back() == '.');
        CHECK(c.line.find('.') == c.line.size() - 1);                        // exactly one sentence
        CHECK(VsGlossaryViolation(c.title).empty() && VsGlossaryViolation(c.line).empty());
    }
    CHECK(VsStartCards(3).size() == 3);
    CHECK(VsStartSentence("Slides. Example: go.") == "Slides.");

    // Every card inserts into an empty graph already wired (a wire for every recipe), and a second recipe
    // lands under the first without covering it.
    for (const VsStartCard& c : cards) {
        VsEditGraph g;
        const auto made = VsPlaceRecipe(g, VsRecipes()[(std::size_t)c.recipe]);   // as a card does (a rule's recipe: the rule built there)
        CHECK((int)made.size() == VsGraphNodeCount(VsRecipes()[(std::size_t)c.recipe].graph));
        CHECK(made.size() < 2 || !g.execLinks.empty());   // a one-block Quick recipe has nothing to wire
    }
    {
        VsEditGraph g;
        CHECK(!VsPlaceRecipe(g, VsRecipes()[0]).empty());
        CHECK(!VsPlaceRecipe(g, VsRecipes()[1]).empty());
        for (std::size_t i = 0; i < g.nodes.size(); ++i)
            for (std::size_t j = i + 1; j < g.nodes.size(); ++j)
                CHECK(!VsBoxesOverlap(VsEstBox(g, g.nodes[i]), VsEstBox(g, g.nodes[j]), 0.0f));
    }

    // When it shows.
    CHECK(VsStartVisible(0, false, false, false));
    CHECK(!VsStartVisible(1, false, false, false));     // something is on the canvas
    CHECK(!VsStartVisible(0, true, false, false));      // "do not show again"
    CHECK(!VsStartVisible(0, false, true, false));      // "Start empty"
    CHECK(!VsStartVisible(0, false, false, true));      // the file could not be opened

    // Layout: every card inside the canvas, none touching another, in two rows of four.
    for (float w : {700.0f, 1000.0f, 1400.0f}) {
        const float h = 700.0f;
        const auto r = VsStartLayout((int)cards.size(), w, h);
        CHECK(r.size() == cards.size());
        for (std::size_t i = 0; i < r.size(); ++i) {
            CHECK(r[i].x >= 0 && r[i].x + r[i].w <= w && r[i].y >= 100 && r[i].y + r[i].h <= h);
            for (std::size_t j = i + 1; j < r.size(); ++j) {
                const bool apart = r[i].x + r[i].w <= r[j].x || r[j].x + r[j].w <= r[i].x ||
                                   r[i].y + r[i].h <= r[j].y || r[j].y + r[j].h <= r[i].y;
                CHECK(apart);
            }
        }
    }
    CHECK(VsStartLayout(0, 800, 600).empty());

    // UI round 24 (audit item VS-12): the columns follow the width (4, 2 or 1; a card at least 180 px times the scale) and the sizes
    // follow the UI scale; in a wide canvas at 100% every card is where it was before.
    {
        auto cols = [](const std::vector<VsStartRect>& r) { int n = 0; for (const auto& q : r) if (q.y == r.front().y) ++n; return n; };
        CHECK(cols(VsStartLayout(8, 1000, 700)) == 4);
        CHECK(cols(VsStartLayout(8, 450, 700)) == 2);
        CHECK(cols(VsStartLayout(8, 300, 900)) == 1);
        CHECK(cols(VsStartLayout(8, 1400, 900, 110, 70, 4, 14, 1.5f)) == 4);
        CHECK(cols(VsStartLayout(8, 1000, 900, 110, 70, 4, 14, 1.5f)) == 2);   // 4 cards of 180 x 1.5 do not fit in 1000 px
        for (float w : {300.0f, 450.0f, 700.0f, 1000.0f, 1400.0f})
            for (float sc : {1.0f, 1.5f}) {
                const auto r = VsStartLayout(8, w, 900, 110, 70, 4, 14, sc);
                for (const auto& q : r) CHECK(q.w >= std::min(180.0f * sc, w - 48.0f * sc) - 0.01f && q.x >= 0 && q.x + q.w <= w + 0.01f);
            }
        const auto big = VsStartLayout(8, 2000, 900, 110, 70, 4, 14, 1.5f), small = VsStartLayout(8, 2000, 900);
        CHECK(big.front().w == 250.0f * 1.5f && small.front().w == 250.0f);
        // the layout before round 24 at 1000 and 1400 px, 100%
        for (float w : {1000.0f, 1400.0f}) {
            const float h = 700.0f, gap = 14.0f;
            const int c = 4, rows = 2;
            const float cw = std::max(std::min(250.0f, (w - 48.0f - gap * (c - 1)) / (float)c), 60.0f);
            const float ch = std::max(std::min(150.0f, (h - 110.0f - 70.0f - gap * (rows - 1)) / (float)rows), 50.0f);
            const float x0 = (w - (cw * c + gap * (c - 1))) * 0.5f, y0 = std::max(110.0f, (h - (ch * rows + gap)) * 0.5f - 10.0f);
            const auto r = VsStartLayout(8, w, h);
            CHECK(r.size() == 8);
            for (int i = 0; i < (int)r.size(); ++i)
                CHECK(r[(std::size_t)i].x == x0 + (i % c) * (cw + gap) && r[(std::size_t)i].y == y0 + (i / c) * (ch + gap) && r[(std::size_t)i].w == cw && r[(std::size_t)i].h == ch);
        }
    }

    // What is remembered: text round trip, bad lines ignored, a file round trip.
    {
        VsUsagePrefs p; p.hideStart = true; p.hintsDone = 5;
        CHECK(VsUsagePrefsFromText(VsUsagePrefsToText(p)) == p);
        CHECK(VsUsagePrefsFromText("").hideStart == false);
        CHECK(VsUsagePrefsFromText("nonsense\nhidestart x\nhintsdone 3\n").hintsDone == 3);
        const std::string path = "vs_usage_test_prefs.txt";
        CHECK(VsUsagePrefsSave(p, path));
        CHECK(VsUsagePrefsLoad(path) == p);
        std::remove(path.c_str());
        CHECK(VsUsagePrefsLoad("no_such_vs_usage_file.txt") == VsUsagePrefs{});
    }
    okay::Log::sink = sink;
    TEST_MAIN_RESULT();
}
