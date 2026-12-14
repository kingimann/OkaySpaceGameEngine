// The scene validator's report (engine/src/Testing/SceneValidator.cpp: okay::testing::ValidationReport) against the
// OkayScript port (okayscript/engine/debug/scene_validator.okay through scene_validator_c.okay, compiled with
// `okayscript build --emit obj` and linked here). Random reports: scene names and issues of every severity, with and
// without an object, texts with quotes, backslashes, control bytes and UTF-8; ToText from each severity up, ToJson, the
// counts by severity and by code. The scene-bound checks of SceneValidator.cpp are left out by the linker
// (debug_validator_compare.cxxflags). Every answer: the same text. Our own code.
#include "c_abi.hpp"

#include "okay/Testing/SceneValidator.hpp"
#include "../../../engine/src/Testing/SceneValidator.cpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <string>

extern "C" {
OKAY_C uint64_t okay_debug_validator_text(const uint8_t* r, uint64_t nr, int32_t atLeast, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_validator_json(const uint8_t* r, uint64_t nr, uint8_t* out, uint64_t room);
OKAY_C int32_t okay_debug_validator_count(const uint8_t* r, uint64_t nr, int32_t severity);
OKAY_C int32_t okay_debug_validator_count_code(const uint8_t* r, uint64_t nr, const uint8_t* c, uint64_t nc);
}

namespace {

using namespace okay::testing;

std::string Pick(InputRandom& r, std::initializer_list<const char*> v) { return *(v.begin() + r.Below((uint32_t)v.size())); }

std::string Text(InputRandom& r) {
    std::string s = Pick(r, {"", "Level 1", "Root/Child", "Missing texture 'gun.png' (SpriteRenderer.texture)", "a\"b\\c", "\xc3\xa9t\xc3\xa9"});
    if (r.Below(8) == 0) s.push_back((char)(1 + r.Below(27)));   // control bytes but the separators
    if (r.Below(12) == 0) s += "\x7f";
    return s;
}

}  // namespace

int main() {
    InputRandom rnd(0x5ce7e0a1);
    int bad = 0, n = 0, issues = 0;
    for (int i = 0; i < 20000; ++i) {
        ValidationReport rep;
        rep.sceneName = Text(rnd);
        std::string t = rep.sceneName + "\x1e";
        const uint32_t count = rnd.Below(10);
        for (uint32_t k = 0; k < count; ++k) {
            ValidationIssue is;
            is.severity = (Severity)rnd.Below(3);
            is.code = Pick(rnd, {"asset.missing", "camera.none", "name.duplicate", "script.compile", ""});
            is.object = rnd.Below(3) == 0 ? std::string() : Text(rnd);
            is.component = Text(rnd);
            is.message = Text(rnd);
            rep.issues.push_back(is);
            t += std::to_string((int)is.severity) + "\x1f" + is.code + "\x1f" + is.object + "\x1f" + is.component + "\x1f" + is.message + "\x1e";
        }
        issues += (int)count;
        for (int s = 0; s < 3; ++s) {
            ++n;
            if (!SameTextShown(rep.ToText((Severity)s), CBufferText([&](uint8_t* o, uint64_t room) {
                    return okay_debug_validator_text(CBytes(t), t.size(), s, o, room);
                }), "text", i)) ++bad;
            ++n;
            if (!SameIntShown(rep.Count((Severity)s), okay_debug_validator_count(CBytes(t), t.size(), s), "count", i)) ++bad;
        }
        ++n;
        if (!SameTextShown(rep.ToJson(), CBufferText([&](uint8_t* o, uint64_t room) { return okay_debug_validator_json(CBytes(t), t.size(), o, room); }),
                           "json", i)) ++bad;
        const std::string code = Pick(rnd, {"asset.missing", "camera.none", "x"});
        ++n;
        if (!SameIntShown(rep.CountCode(code), okay_debug_validator_count_code(CBytes(t), t.size(), CBytes(code), code.size()), "count code", i)) ++bad;
    }
    ReportCount("reports", n, bad);
    std::printf("issues: %d\n", issues);

    if (TimingWanted()) {
        ValidationReport rep;
        rep.sceneName = "Level";
        std::string t = "Level\x1e";
        for (int k = 0; k < 200; ++k) {
            rep.issues.push_back({(Severity)(k % 3), "asset.missing", "Root/Obj" + std::to_string(k), "SpriteRenderer", "Missing texture 'a.png'"});
            t += std::to_string(k % 3) + "\x1f" "asset.missing\x1fRoot/Obj" + std::to_string(k) + "\x1fSpriteRenderer\x1fMissing texture 'a.png'\x1e";
        }
        std::string room(1 << 16, '\0');
        const double cs = BestSeconds([&] { for (int k = 0; k < 200; ++k) (void)rep.ToJson(); });
        const double os = BestSeconds([&] {
            for (int k = 0; k < 200; ++k) okay_debug_validator_json(CBytes(t), t.size(), reinterpret_cast<uint8_t*>(&room[0]), room.size());
        });
        TimingLine("200-issue JSON", cs, os, 200, "report");
    }
    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
