// The engine's scene optimization report (engine/src/Optimize/SceneOptimizationReport.cpp) against its OkayScript port
// (okayscript/engine/stream/scene_report.okay, through scene_report_c.okay, compiled with `okayscript build --emit obj`
// and linked here). Random scenes (0 to 3,000 objects; names with quotes, backslashes, control bytes and UTF-8; shared,
// unnamed and huge textures; materials with repeated ids and repeated (shader, signature) pairs; piles of overlapping
// transparent boxes, some big enough to reach the overlap sweep's 4,000,000-step limit) under random settings: the
// statistics (float bits), every finding's kind, severity, impact bits, object list and listed count in order, the
// severity counts, the first finding of each kind, and the text and JSON reports byte for byte; the severity and kind
// names. Our own code.
#include "c_abi.hpp"

#include "../../../engine/src/Optimize/SceneOptimizationReport.cpp"

#include "compare_util.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using okay::Bounds;
using okay::Vec3;
using namespace okay::optimize;

struct CTexture {
    const char* name;
    uint64_t nameLen;
    int32_t width, height;
    float bytesPerPixel;
    bool mipmaps;
};
struct CObject {
    const char* name;
    uint64_t nameLen;
    int32_t triangles, materialId, meshId;
    Bounds bounds;
    bool isStatic, transparent, skinned, hasLod;
    float screenPixels;
    uint64_t firstTexture, textureCount;
};
struct CMaterial {
    int32_t id;
    const char* name;
    uint64_t nameLen;
    const char* shader;
    uint64_t shaderLen;
    const char* signature;
    uint64_t signatureLen;
};
struct CFinding {
    int32_t kind, severity;
    float impact;
    uint64_t objectCount, listedCount;
};

extern "C" {
OKAY_C uint64_t okay_report_analyze(const CObject* o, uint64_t no, const CTexture* t, uint64_t nt, const CMaterial* m,
                                    uint64_t nm, OptSettings set);
OKAY_C void okay_report_destroy(uint64_t h);
OKAY_C void okay_report_stats(uint64_t h, SceneStats* s);
OKAY_C uint64_t okay_report_finding_count(uint64_t h);
OKAY_C void okay_report_finding(uint64_t h, uint64_t i, CFinding* out, int32_t* objects, uint64_t room);
OKAY_C int32_t okay_report_count(uint64_t h, int32_t severity);
OKAY_C int64_t okay_report_find(uint64_t h, int32_t kind);
OKAY_C uint64_t okay_report_text(uint64_t h, unsigned char* out, uint64_t room);
OKAY_C uint64_t okay_report_json(uint64_t h, unsigned char* out, uint64_t room);
OKAY_C uint64_t okay_report_severity_name(int32_t s, unsigned char* out, uint64_t room);
OKAY_C uint64_t okay_report_kind_name(int32_t k, unsigned char* out, uint64_t room);
}

namespace {

InputRandom rnd(0x5CE7E2E9027ULL);

bool SameInt(long long a, long long b, const char* what, int i) { return SameIntShown(a, b, what, i); }

bool SameText(const std::string& a, const std::vector<unsigned char>& buf, uint64_t n, const char* what, int i) {
    if (a.size() == n && std::memcmp(a.data(), buf.data(), n) == 0) return true;
    static int shown = 0;
    if (shown++ < 5) {
        size_t k = 0;
        while (k < a.size() && k < n && (unsigned char)a[k] == buf[k]) ++k;
        std::printf("  %s #%d: lengths %zu and %llu, first difference at byte %zu\n    C++:        %.80s\n    OkayScript: %.80s\n",
                    what, i, a.size(), (unsigned long long)n, k, a.c_str() + k,
                    std::string(buf.begin() + std::ptrdiff_t(std::min<uint64_t>(k, n)), buf.begin() + std::ptrdiff_t(n)).c_str());
    }
    return false;
}

const char* const kPieces[] = {"rock", "tree", "Lamp", "wall_01", "glass", "a \"quoted\" name", "back\\slash", "tab\there",
                               "new\nline", "bell\x07", "\x01\x1f", "caf\xc3\xa9", "\xe2\x82\xac", "del\x7f", "#3", "x"};

std::string RandomName(int emptyOneIn) {
    if (rnd.OneIn(uint32_t(emptyOneIn))) return std::string();
    std::string s = kPieces[rnd.Below(16)];
    if (rnd.OneIn(3)) s += std::to_string(rnd.Below(50));
    if (rnd.OneIn(8)) s += kPieces[rnd.Below(16)];
    return s;
}

OptTexture RandomTexture() {
    OptTexture t;
    t.name = rnd.OneIn(6) ? std::string() : "tex" + std::to_string(rnd.Below(40));   // shared names, some unnamed
    static const int sizes[] = {0, 1, 16, 64, 256, 512, 1000, 1024, 2048, 4096, 8192};
    t.width = rnd.OneIn(5) ? rnd.Between(0, 9000) : sizes[rnd.Below(11)];
    t.height = rnd.OneIn(5) ? rnd.Between(0, 9000) : sizes[rnd.Below(11)];
    t.bytesPerPixel = rnd.OneIn(3) ? 4.0f : rnd.Range(0.25f, 16.0f);
    t.mipmaps = !rnd.OneIn(3);
    if (rnd.OneIn(60)) {   // a strip far wider than any screen (the wanted size stops at 2^20)
        t.width = 1 << rnd.Between(19, 23);
        t.height = 1;
    }
    return t;
}

OptSettings RandomSettings() {
    OptSettings s;
    if (rnd.OneIn(4)) return s;   // the defaults
    s.tinyTriangleLimit = rnd.Between(0, 300);
    s.tinyWarnCount = rnd.Between(0, 200);
    s.tinyCriticalCount = rnd.Between(0, 600);
    s.highPolyTriangles = rnd.Between(1, 60000);
    s.highPolyCritical = rnd.Between(1, 150000);
    s.hugeTextureSize = rnd.Between(0, 4096);
    s.recommendedTexelsPerUnit = rnd.Range(0.0f, 512.0f);
    s.hugeTextureRatio = rnd.Range(0.5f, 8.0f);
    s.wasteWarnMB = rnd.Range(0.0f, 20.0f);
    s.wasteCriticalMB = rnd.Range(0.0f, 100.0f);
    s.overdrawLayers = rnd.Between(1, 12);
    s.overdrawCritical = rnd.Between(1, 30);
    s.drawCallBudget = rnd.Between(0, 2500);
    s.textureBudgetMB = rnd.Range(0.0f, 2048.0f);
    s.maxListed = rnd.Between(-1, 12);
    return s;
}

OptScene RandomScene(int round) {
    OptScene sc;
    const int big = round % 50 == 0 ? 3000 : (round % 7 == 0 ? 600 : 80);
    int n = rnd.OneIn(30) ? 0 : rnd.Between(1, big);
    if (round % 97 == 3) n = rnd.Between(2900, 3200);   // the pile below: about 4.2 to 5.1 million pairs
    // The last round: 6,713 boxes all overlapping, so the sweep's step count reaches exactly 4,000,000 at the end of
    // the 625th box (625 x 6,712 - 625 x 624 / 2), where the limit must stop it.
    if (round == 1999) n = 6713;
    const int nm = rnd.OneIn(5) ? 0 : rnd.Between(1, 40);
    const int shaders = rnd.Between(1, 4), signatures = rnd.Between(1, 6);
    for (int i = 0; i < nm; ++i) {
        OptMaterial m;
        m.id = rnd.OneIn(4) ? rnd.Between(-1, 30) : i;   // repeated ids now and then
        m.name = RandomName(4);
        m.shader = "shader" + std::to_string(rnd.Below(uint32_t(shaders)));
        if (rnd.OneIn(20)) m.shader = std::string("sh\0x", 4);
        m.signature = "sig" + std::to_string(rnd.Below(uint32_t(signatures)));
        sc.materials.push_back(m);
    }
    // Transparent things gather in a few piles so they overlap.
    const float spread = rnd.OneIn(4) ? 2.0f : rnd.Range(5.0f, 200.0f);
    for (int i = 0; i < n; ++i) {
        OptObject o;
        o.name = RandomName(6);
        switch (rnd.Below(4)) {
        case 0: o.triangles = rnd.Between(-5, 120); break;           // tiny
        case 1: o.triangles = rnd.Between(15000, 160000); break;     // dense
        default: o.triangles = rnd.Between(0, 20000); break;
        }
        o.materialId = rnd.Between(-1, 32);
        o.meshId = rnd.Between(-1, 10);
        o.bounds.center = Vec3{rnd.Range(-spread, spread), rnd.Range(-spread, spread), rnd.Range(-spread, spread)};
        o.bounds.extents = Vec3{rnd.Range(0.0f, 4.0f), rnd.Range(0.0f, 4.0f), rnd.Range(0.0f, 4.0f)};
        if (rnd.OneIn(10)) o.bounds.center = Vec3{float(rnd.Below(3)), 0.0f, 0.0f};   // exactly equal lower x
        if (rnd.OneIn(8)) {   // unit boxes on a grid: faces and edges exactly touching
            o.bounds.center = Vec3{float(rnd.Below(3)), float(rnd.Below(2)), float(rnd.Below(3))};
            o.bounds.extents = Vec3{0.5f, 0.5f, 0.5f};
        }
        o.isStatic = rnd.OneIn(2);
        o.transparent = rnd.OneIn(4);
        o.skinned = rnd.OneIn(10);
        o.hasLod = rnd.OneIn(3);
        o.screenPixels = rnd.OneIn(2) ? -1.0f : (rnd.OneIn(10) ? 0.0f : rnd.Range(0.5f, 4000.0f));
        if (rnd.OneIn(100)) o.screenPixels = rnd.Range(300000.0f, 1500000.0f);   // past the 2^20 cap of the wanted size
        const int nt = rnd.OneIn(3) ? 0 : rnd.Between(1, 3);
        for (int k = 0; k < nt; ++k) o.textures.push_back(RandomTexture());
        sc.objects.push_back(o);
    }
    if (round % 97 == 3 || round == 1999) {   // a pile of overlapping transparent boxes: the sweep stops at its step limit
        for (OptObject& o : sc.objects) {
            o.transparent = true;
            o.bounds.center = Vec3{rnd.Range(0, 1), rnd.Range(0, 1), rnd.Range(0, 1)};
            o.bounds.extents = Vec3{2, 2, 2};
        }
    }
    return sc;
}

}  // namespace

int main() {
    std::vector<unsigned char> text(1 << 20), json(1 << 20);
    std::vector<int32_t> objects(8192);
    int rounds = 0, bad = 0;
    long long findings = 0, objectsSeen = 0, kinds[7] = {0, 0, 0, 0, 0, 0, 0}, severities[3] = {0, 0, 0};
    for (int r = 0; r < 2000; ++r, ++rounds) {
        const OptScene sc = RandomScene(r);
        const OptSettings set = RandomSettings();
        std::vector<CTexture> ct;
        std::vector<CObject> co;
        std::vector<CMaterial> cm;
        for (const OptObject& o : sc.objects) {
            CObject c{o.name.data(), o.name.size(), o.triangles, o.materialId, o.meshId, o.bounds, o.isStatic,
                      o.transparent, o.skinned, o.hasLod, o.screenPixels, ct.size(), o.textures.size()};
            for (const OptTexture& t : o.textures)
                ct.push_back(CTexture{t.name.data(), t.name.size(), t.width, t.height, t.bytesPerPixel, t.mipmaps});
            co.push_back(c);
        }
        for (const OptMaterial& m : sc.materials)
            cm.push_back(CMaterial{m.id, m.name.data(), m.name.size(), m.shader.data(), m.shader.size(),
                                   m.signature.data(), m.signature.size()});
        const OptimizationReport a = AnalyzeScene(sc, set);
        const uint64_t h = okay_report_analyze(co.data(), co.size(), ct.data(), ct.size(), cm.data(), cm.size(), set);
        SceneStats sb{};
        okay_report_stats(h, &sb);
        bool ok = SameInt(a.stats.objects, sb.objects, "objects", r);
        ok = SameInt(a.stats.staticObjects, sb.staticObjects, "staticObjects", r) && ok;
        ok = SameInt(a.stats.transparentObjects, sb.transparentObjects, "transparentObjects", r) && ok;
        ok = SameInt(a.stats.triangles, sb.triangles, "triangles", r) && ok;
        ok = SameInt(a.stats.materials, sb.materials, "materials", r) && ok;
        ok = SameInt(a.stats.uniqueTextures, sb.uniqueTextures, "uniqueTextures", r) && ok;
        ok = SameBits(a.stats.textureMB, sb.textureMB, "textureMB", r) && ok;
        ok = SameInt(a.stats.estimatedDrawCalls, sb.estimatedDrawCalls, "estimatedDrawCalls", r) && ok;
        const uint64_t nf = okay_report_finding_count(h);
        if (SameInt((long long)a.findings.size(), (long long)nf, "finding count", r)) {
            for (size_t k = 0; k < nf; ++k) {
                const Finding& f = a.findings[k];
                CFinding g{};
                okay_report_finding(h, k, &g, objects.data(), objects.size());
                ok = SameInt(int(f.kind), g.kind, "kind", r) && ok;
                ok = SameInt(int(f.severity), g.severity, "severity", r) && ok;
                ok = SameBits(f.impact, g.impact, "impact", r) && ok;
                ok = SameInt((long long)f.listed.size(), (long long)g.listedCount, "listed", r) && ok;
                if (SameInt((long long)f.objects.size(), (long long)g.objectCount, "object count", r))
                    for (size_t q = 0; q < f.objects.size(); ++q) ok = SameInt(f.objects[q], objects[q], "object", r) && ok;
                else
                    ok = false;
                ++findings;
                ++kinds[int(f.kind)];
                ++severities[int(f.severity)];
                objectsSeen += (long long)f.objects.size();
            }
        } else {
            ok = false;
        }
        for (int s = -1; s <= 3; ++s) ok = SameInt(a.Count(Severity(s)), okay_report_count(h, s), "Count", r) && ok;
        for (int k = 0; k < 7; ++k) {
            const Finding* f = a.Get(FindingKind(k));
            ok = SameInt(f ? (long long)(f - a.findings.data()) : -1, okay_report_find(h, k), "Get", r) && ok;
        }
        ok = SameText(a.ToText(), text, okay_report_text(h, text.data(), text.size()), "ToText", r) && ok;
        ok = SameText(a.ToJson(), json, okay_report_json(h, json.data(), json.size()), "ToJson", r) && ok;
        okay_report_destroy(h);
        if (!ok) ++bad;
    }
    int names = 0, namesBad = 0;
    for (int k = -2; k <= 9; ++k, ++names) {
        const uint64_t n1 = okay_report_severity_name(k, text.data(), text.size());
        const uint64_t n2 = okay_report_kind_name(k, json.data(), json.size());
        const bool ok = SameText(SeverityName(Severity(k)), text, n1, "SeverityName", k) &&
                        SameText(FindingKindName(FindingKind(k)), json, n2, "FindingKindName", k);
        if (!ok) ++namesBad;
    }
    std::printf("scene reports: %lld findings (tiny %lld, huge textures %lld, high poly %lld, duplicate materials %lld, "
                "overdraw %lld, draw calls %lld, texture memory %lld; %lld critical, %lld warning, %lld info), %lld "
                "objects named in them\n",
                findings, kinds[0], kinds[1], kinds[2], kinds[3], kinds[4], kinds[5], kinds[6], severities[2],
                severities[1], severities[0], objectsSeen);
    ReportCount("scene reports (statistics, findings, counts, text, JSON)", rounds, bad);
    ReportCount("severity and kind names", names, namesBad);
    std::printf("%s\n", DifferTotal() ? "DIFFERENT" : "identical");
    return DifferTotal() ? 1 : 0;
}
