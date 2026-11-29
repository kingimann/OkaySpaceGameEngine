// okay-winrun (tools/okaywinrun) with MinGW programs that use COM: tests/winrun_com/core.c (the COM runtime: init,
// unknown classes, GUID text, PROPVARIANT, CoCreateGuid) and tests/winrun_com/audio.c (WASAPI: the device enumerator,
// the render endpoint, an event-driven IAudioClient playing half a second of sine, a polling client in another format).
//
// audio.c runs three ways:
//   1. as the machine is (no sound card in a CI container: both okay-winrun and Wine answer E_NOTFOUND): stdout and
//      exit code must be Wine's, byte for byte;
//   2. with OKAY_WINRUN_AUDIO=null (okay-winrun plays into the engine's null device): every check must pass;
//   3. with ALSA's "file" PCM (into a raw file, then "null") as the default device (a .asoundrc in a private HOME), so
//      the sound goes through the engine's real ALSA output: every check must pass; the file must hold what the last
//      client wrote (100 ms of a 660 Hz sine, 16-bit mono, peak 6000, then silence); and every check Wine passes on the
//      same ALSA device must pass under okay-winrun too (Wine accepts a non-mix format without AUTOCONVERTPCM, which Windows refuses, so Wine
//      fails a few of Microsoft's documented checks).
// Without MinGW the test is skipped; without Wine only okay-winrun is checked.
#include "check.hpp"
#include "winrun_check.hpp"

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

using namespace okayms_test;

namespace {

const std::string kDir = "/tmp/okayms-winrun-com";

std::string FindWine() {
    for (const char* c : {"/usr/lib/wine/wine64", "/usr/lib/x86_64-linux-gnu/wine/wine64", "/usr/bin/wine64"}) {
        if (Shell(std::string("test -x ") + c) == 0) return c;
    }
    return "";
}

int Run(const std::string& env, const std::string& runner, const std::string& exe, const std::string& tag) {
    const char* home = std::getenv("HOME");
    return Shell("cd " + kDir + " && env -u TMPDIR WINEDEBUG=-all WINEPREFIX=" + std::string(home ? home : "/root") +
                 "/.okayms-wine " + env + " timeout 90 " + runner + " " + exe + " >" + tag + ".out 2>" + tag + ".err");
}

std::vector<std::string> Lines(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream in(text);
    for (std::string l; std::getline(in, l);) out.push_back(l);
    return out;
}

}  // namespace

int main() {
    Tally tally;
    std::printf("okay-winrun: MinGW programs using COM (ole32, WASAPI audio)\n");
    if (Shell("command -v x86_64-w64-mingw32-gcc >/dev/null") != 0) {
        std::printf("skipping: MinGW is not installed\n");
        return tally.finish(0);
    }
    char real[PATH_MAX];
    CHECK(tally, realpath("build/okay-winrun", real) != nullptr);
    const std::string runner = real;
    Shell("rm -rf " + kDir + " && mkdir -p " + kDir + "/home");
    const std::string wine = FindWine();
    if (wine.empty()) std::printf("Wine is not installed: only okay-winrun is checked\n");
    int tests = 0;

    // core.c: stdout, stderr and exit code as Wine's.
    ++tests;
    const std::string core = kDir + "/core.exe";
    CHECK(tally, Shell("x86_64-w64-mingw32-gcc -w -o " + core + " tests/winrun_com/core.c -lole32 -luuid 2>" + kDir + "/core.log") == 0);
    const int coreOwn = Run("", runner, core, "core.own");
    CHECK(tally, coreOwn == 0);
    if (!wine.empty()) {
        const int coreWine = Run("", wine, core, "core.wine");
        const bool same = coreWine == coreOwn && Slurp(kDir + "/core.own.out") == Slurp(kDir + "/core.wine.out") &&
                          Slurp(kDir + "/core.own.err") == Slurp(kDir + "/core.wine.err");
        CHECK(tally, same);
        std::printf("core.c: %s Wine's output and exit code\n", same ? "same as" : "DIFFERS from");
    }

    const std::string audio = kDir + "/audio.exe";
    const int built = Shell("x86_64-w64-mingw32-gcc -w -o " + audio + " tests/winrun_com/audio.c -lole32 -luuid 2>" + kDir + "/audio.log");
    CHECK(tally, built == 0);
    if (built != 0) return tally.finish(tests);

    // 1. As the machine is. Only meaningful when there is no sound card (both then report no endpoint).
    ++tests;
    const int plainOwn = Run("", runner, audio, "plain.own");
    const std::string plainOut = Slurp(kDir + "/plain.own.out");
    CHECK(tally, plainOwn == 0);
    if (!wine.empty() && plainOut.find("no render endpoint") != std::string::npos) {
        const int plainWine = Run("", wine, audio, "plain.wine");
        const bool same = plainWine == plainOwn && plainOut == Slurp(kDir + "/plain.wine.out");
        CHECK(tally, same);
        std::printf("audio.c without a sound card: %s Wine's output and exit code\n", same ? "same as" : "DIFFERS from");
    }

    // 2. The engine's null device.
    ++tests;
    const int nullOwn = Run("OKAY_WINRUN_AUDIO=null", runner, audio, "null.own");
    const std::string nullOut = Slurp(kDir + "/null.own.out");
    CHECK(tally, nullOwn == 0);
    CHECK(tally, nullOut.find("endpoint: Speakers (okay-winrun)") != std::string::npos);
    const std::vector<std::string> nullLines = Lines(nullOut);
    std::printf("audio.c, null device: %s\n", nullLines.empty() ? "(no output)" : nullLines.back().c_str());
    if (nullOwn != 0) std::fprintf(stderr, "%s%s", nullOut.c_str(), Slurp(kDir + "/null.own.err").c_str());

    // 3. ALSA's null PCM through the engine's ALSA output.
    ++tests;
    Shell("printf 'pcm.!default { type file slave.pcm \"null\" file \"" + kDir + "/rec.raw\" format \"raw\" }\\n"
          "ctl.!default { type hw card 0 }\\n' >" + kDir + "/home/.asoundrc");
    const std::string alsaEnv = "HOME=" + kDir + "/home";
    const int alsaOwn = Run(alsaEnv, runner, audio, "alsa.own");
    const std::string alsaOut = Slurp(kDir + "/alsa.own.out");
    CHECK(tally, alsaOwn == 0);
    const std::vector<std::string> alsaLines = Lines(alsaOut);
    std::printf("audio.c, ALSA file PCM: %s\n", alsaLines.empty() ? "(no output)" : alsaLines.back().c_str());
    if (alsaOwn != 0) std::fprintf(stderr, "%s%s", alsaOut.c_str(), Slurp(kDir + "/alsa.own.err").c_str());
    {
        // What reached ALSA: the polling client's 16-bit mono samples (the file is rewritten by each client that opens).
        const std::string rec = Slurp(kDir + "/rec.raw");
        std::vector<int16_t> pcm(rec.size() / 2);
        if (!pcm.empty()) std::memcpy(pcm.data(), rec.data(), pcm.size() * 2);
        long first = -1, last = -1, crossings = 0, peak = 0;
        for (size_t i = 0; i < pcm.size(); ++i) {
            if (pcm[i] != 0 && first < 0) first = static_cast<long>(i);
            if (pcm[i] != 0) last = static_cast<long>(i);
            peak = std::max<long>(peak, std::labs(pcm[i]));
        }
        for (long i = first; first >= 0 && i < last; ++i) crossings += (pcm[i] < 0) != (pcm[i + 1] < 0);
        const double hz = last > first ? crossings / 2.0 / ((last - first + 1) / 44100.0) : 0.0;
        const bool good = last - first + 1 >= 4400 && last - first + 1 <= 4410 && peak >= 5990 && peak <= 6000 && hz > 640 && hz < 680;
        CHECK(tally, good);
        std::printf("audio.c, ALSA file: %ld sound samples, peak %ld, about %.0f Hz (wanted 4410, 6000, 660)\n",
                    last >= first ? last - first + 1 : 0, peak, hz);
    }
    if (!wine.empty()) {
        Run(alsaEnv, wine, audio, "alsa.wine");
        const std::vector<std::string> wineLines = Lines(Slurp(kDir + "/alsa.wine.out"));
        int wineOk = 0, alsoOk = 0;
        for (const std::string& w : wineLines) {
            if (w.compare(0, 3, "ok ") != 0) continue;
            ++wineOk;
            const std::string name = w.substr(0, w.rfind(" ("));
            bool found = false;
            for (const std::string& o : alsaLines) found = found || o.compare(0, name.size() + 2, name + " (") == 0;
            if (found) ++alsoOk;
            else std::fprintf(stderr, "  Wine passes, okay-winrun does not: %s\n", w.c_str());
        }
        CHECK(tally, wineOk > 0 && alsoOk == wineOk);
        std::printf("audio.c, ALSA file PCM: okay-winrun passes %d of the %d checks Wine passes\n", alsoOk, wineOk);
    }
    return tally.finish(tests);
}
