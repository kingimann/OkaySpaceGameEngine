// The What's New page's pure parts: the release-notes parser (shared/ReleaseNotes.hpp: sections, bullets, wrapped text, a release
// with no sections, the changelog splitter, search), and news.cfg with its "seen" marks (launcher/NewsFile.hpp: an old file still loads,
// the new keys round-trip, the New badge, the fold state). Written from the file formats in dist/CHANGELOG.txt and launcher/NewsHistory.cpp.
#include "test_framework.hpp"
#include "ReleaseNotes.hpp"
#include "NewsFile.hpp"

#include <sstream>

namespace R = okay::relnotes;

int main() {
    RUN_SUITE("release notes parser");
    {   // the shared line splitter the reader uses (okay::str::SplitLines): lines kept as written, no line after a final newline
        const std::vector<std::string> a = okay::str::SplitLines("a\n  b\n"), b = okay::str::SplitLines("x\r\n\ny"), c = okay::str::SplitLines("");
        CHECK(a.size() == 2 && a[0] == "a" && a[1] == "  b");
        CHECK(b.size() == 3 && b[0] == "x\r" && b[1].empty() && b[2] == "y");
        CHECK(c.empty());
    }
    {   // a release with no section words: one list, no heading
        const R::Notes n = R::Parse({"Browser: our own web browser", "Editor: Command Line panel", "Voice chat uses shared code"});
        CHECK(n.sections.size() == 1);
        CHECK(n.sections[0].kind == R::Kind::Other && n.sections[0].heading.empty());
        CHECK(n.sections[0].bullets.size() == 3 && n.total == 3);
        CHECK(n.summary.empty());
    }
    {   // bullets that say what they are: grouped New, Improved, Fixed, then the rest, in that order; the label word is dropped when it has a colon
        const R::Notes n = R::Parse({"Fixed a crash on start", "New: dark theme", "Browser: tabs", "Improved: faster project open", "Added a Console filter", "Fix: wrong date"});
        CHECK(n.sections.size() == 4);
        CHECK(n.sections[0].kind == R::Kind::New && n.sections[0].bullets.size() == 2);
        CHECK(n.sections[0].bullets[0] == "dark theme" && n.sections[0].bullets[1] == "Added a Console filter");
        CHECK(n.sections[1].kind == R::Kind::Improved && n.sections[1].bullets[0] == "faster project open");
        CHECK(n.sections[2].kind == R::Kind::Fixed && n.sections[2].bullets.size() == 2);
        CHECK(n.sections[2].bullets[0] == "Fixed a crash on start" && n.sections[2].bullets[1] == "wrong date");
        CHECK(n.sections[3].kind == R::Kind::Other && n.sections[3].heading == "Other changes");
        CHECK(n.total == 6);
    }
    {   // real changelog text: a summary line, "- " bullets and wrapped continuation lines
        const std::string t =
            "  The editor works again, and faster\n"
            "  - The editor signs in again on Windows and opens your project. Before,\n"
            "    it could not reach the OkaySpace server at all.\n"
            "  - Quit in the editor's sign-in window works.\n"
            "\n"
            "  - If the editor ever stops responding, it now writes okay_hang.txt\n"
            "    and offers Wait or Close.\n";
        const R::Notes n = R::ParseText(t);
        CHECK(n.summary == "The editor works again, and faster");
        CHECK(n.total == 3);
        CHECK(n.sections.size() == 1 && n.sections[0].bullets.size() == 3);
        CHECK(n.sections[0].bullets[0] == "The editor signs in again on Windows and opens your project. Before, it could not reach the OkaySpace server at all.");
        CHECK(n.sections[0].bullets[2] == "If the editor ever stops responding, it now writes okay_hang.txt and offers Wait or Close.");
    }
    {   // headings: "New", "## Fixed", "Improved:" start a section; bullets under them keep it
        const R::Notes n = R::ParseText("New\n- Dark theme\n- Console filter\n## Fixed\n- A crash\nImproved:\n- Faster open\n- Browser: tabs\n");
        CHECK(n.sections.size() == 3);
        CHECK(n.sections[0].kind == R::Kind::New && n.sections[0].bullets.size() == 2);
        CHECK(n.sections[1].kind == R::Kind::Fixed && n.sections[1].heading == "Fixed" && n.sections[1].bullets[0] == "A crash");
        CHECK(n.sections[2].kind == R::Kind::Improved && n.sections[2].bullets.size() == 2 && n.sections[2].bullets[1] == "Browser: tabs");
        // a bullet that only says "Fixed" is still a bullet, not a heading
        const R::Notes m = R::ParseText("- Fixed\n");
        CHECK(m.total == 1);
    }
    {   // limits: one bullet is cut at R::kMaxBulletBytes on a character boundary; otherwise the full text of every bullet is kept
        std::string longLine = "x"; while (longLine.size() < 3000) longLine += " word\xC3\xA9";
        const R::Notes n = R::Parse({longLine});
        CHECK(n.total == 1);
        const std::string& b = n.sections[0].bullets[0];
        CHECK(b.size() <= R::kMaxBulletBytes + 4);
        CHECK(b.size() > 100 && b.compare(b.size() - 3, 3, "\xE2\x80\xA6") == 0);
        {   // the text before the ellipsis ends on a whole character: its last lead byte says how many bytes follow it
            std::size_t e = b.size() - 3, i = e; while (i > 0 && ((unsigned char)b[i - 1] & 0xC0) == 0x80) --i;
            const unsigned char lead = (unsigned char)b[i - 1];
            const std::size_t want = lead < 0x80 ? 1 : lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;
            CHECK(e - (i - 1) == want);
        }
        CHECK(R::Parse({}).total == 0 && R::Parse({"", "  "}).sections.empty());
    }
    {   // summary line for a folded release, and search
        const R::Notes n = R::Parse({"Fixed a crash", "Fixed a hang", "New: dark theme", "Browser: tabs"});
        CHECK(R::SummaryLine(n) == "4 changes: 1 new, 2 fixed");
        CHECK(R::SummaryLine(R::Parse({"One thing"})) == "1 change");
        CHECK(R::SummaryLine(R::ParseText("  A web browser\n  - Browser: tabs\n  - Browser: keys\n")) == "A web browser");
        CHECK(R::Matches("Browser: Tabs you can drag", "tabs"));
        CHECK(R::Matches("anything", "") && R::Matches("anything", "  "));
        CHECK(!R::Matches("Browser", "voice"));
        CHECK(R::Matches("Voice chat", "  VOICE "));
    }
    {   // the changelog splitter: version, optional date, lines
        const std::string t =
            "OkaySpace Game Engine \xE2\x80\x94 Changelog\n\n"
            "v2.904.1\n  A web browser\n  - Browser: tabs\n\n"
            "v2.904.0 (2026-11-20)\n  The editor works again\n  - Quit works.\n"
            "v2.903.2 - 2026-11-18\n  - One\n";
        const std::vector<R::ChangelogBlock> bl = R::SplitChangelog(t);
        CHECK(bl.size() == 3);
        CHECK(bl[0].version == "v2.904.1" && bl[0].date.empty() && bl[0].lines.size() == 2);
        CHECK(bl[1].version == "v2.904.0" && bl[1].date == "2026-11-20");
        CHECK(bl[2].version == "v2.903.2" && bl[2].date == "2026-11-18" && bl[2].lines.size() == 1);
        CHECK(R::Parse(bl[0].lines).summary == "A web browser");
    }

    RUN_SUITE("news.cfg and the New badge");
    {   // an old file (v and l lines only) still loads; every release in it counts as seen, none is New
        const std::string old = "v\tv2.904.0\nl\tThe editor works again\nl\tQuit works\nv\tv2.903.0\nl\tOlder note\n";
        std::istringstream in(old);
        okl::NewsFileData d = okl::ParseNewsFile(in);
        CHECK(d.releases.size() == 2 && d.releases[0].lines.size() == 2 && d.releases[1].ver == "v2.903.0");
        CHECK(d.legacy);
        CHECK(!okl::IsNewRelease(d, "v2.904.0") && !okl::IsNewRelease(d, "v2.903.0"));
        // a release that arrives later is New
        d.releases.insert(d.releases.begin(), {"v2.905.0", {"A new thing"}});
        CHECK(okl::IsNewRelease(d, "v2.905.0"));
        // seen marks round trip; an unseen one stays New
        okl::MarkSeen(d, "v2.905.0");
        std::ostringstream out; okl::WriteNewsFile(out, d);
        std::istringstream in2(out.str());
        okl::NewsFileData e = okl::ParseNewsFile(in2);
        CHECK(!e.legacy && e.releases.size() == 3);
        CHECK(!okl::IsNewRelease(e, "v2.905.0") && !okl::IsNewRelease(e, "v2.904.0"));
        e.releases.insert(e.releases.begin(), {"v2.906.0", {"Newer"}});
        CHECK(okl::IsNewRelease(e, "v2.906.0"));
        // the old reader (only "v" and "l" lines, anything else skipped) still reads the new file the same way
        std::istringstream in3(out.str());
        std::string ln; int v = 0, l = 0, other = 0;
        while (std::getline(in3, ln)) { if (ln.size() > 1 && ln[1] == '\t') { if (ln[0] == 'v') ++v; else if (ln[0] == 'l') ++l; else ++other; } }
        CHECK(v == 3 && l == 4 && other >= 1);
        // marking twice does not duplicate
        const std::size_t n0 = e.seen.size();
        okl::MarkSeen(e, "v2.906.0"); okl::MarkSeen(e, "v2.906.0");
        CHECK(e.seen.size() == n0 + 1);
    }
    {   // a fresh file (no releases yet) is not legacy: the first release to arrive is New
        std::istringstream in("");
        okl::NewsFileData d = okl::ParseNewsFile(in);
        CHECK(!d.legacy);
        d.releases.push_back({"v2.1.0", {"x"}});
        CHECK(okl::IsNewRelease(d, "v2.1.0"));
    }
    RUN_SUITE("fold state");
    {   // the newest release is open and older ones folded; the person's choice sticks; a search opens what matches
        R::FoldState f;
        CHECK(f.IsOpen("v2.904.1", 0, false) && !f.IsOpen("v2.904.0", 1, false) && !f.IsOpen("v2.903.0", 2, false));
        f.Set("v2.904.0", true);
        CHECK(f.IsOpen("v2.904.0", 1, false));
        f.Set("v2.904.1", false);
        CHECK(!f.IsOpen("v2.904.1", 0, false));
        CHECK(f.IsOpen("v2.903.0", 2, true));            // searching: matching releases show their text
        CHECK(!f.IsOpen("v2.903.0", 2, false));          // ...and fold back afterwards
    }
    TEST_MAIN_RESULT();
}
