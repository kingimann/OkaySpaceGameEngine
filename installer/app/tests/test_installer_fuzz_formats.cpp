// OkayInstaller stage 6, hardening (docs/engine/okayinstaller_plan.md): fuzzing the two readers that live outside the core,
// the OKPK payload container (installer/app/src/Container.cpp) and the mobile tools' sdks.json (installer/sdk/src/MobileSeam.cpp).
// Damaged, truncated and hostile inputs, huge sizes and offsets; with the container's index SHA-256 recomputed, so the
// mutations reach the index reader and not only the checksum. Nothing may crash, and what is accepted must be valid.
// Seeds are fixed; OKAY_FUZZ_ROUNDS makes a longer run. Written for this repository.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "TestSupport.hpp"
#include "okay/Crypto/Sha256.hpp"
#include "okayinstall/Common.hpp"
#include "okayinstall/SafePath.hpp"
#include "okayinstall/app/Container.hpp"
#include "okayinstall/sdk/MobileSeam.hpp"

using namespace okayinstall;
using namespace okayinstall::test;

namespace {

struct Rng {
    std::uint64_t s;
    explicit Rng(std::uint64_t seed) : s(seed) {}
    std::uint64_t Next() {
        s ^= s >> 12;
        s ^= s << 25;
        s ^= s >> 27;
        return s * 0x2545F4914F6CDD1Dull;
    }
    std::size_t Below(std::size_t n) { return n ? std::size_t(Next() % n) : 0; }
};

int Rounds() {
    const char* v = std::getenv("OKAY_FUZZ_ROUNDS");
    const int n = v ? std::atoi(v) : 0;
    return n > 0 ? n : 3000;
}

const char* const kTokens[] = {"18446744073709551615", "18446744073709551616", "-1", "1e309", "0", "8", "4294967296", "null", "\"deflate\"",
                               "\"store\"", "\"../x\"", "\"a/../../b\"", "\"con\"", "[[[[[[[[[[[[[[[[", "{}", "[]", "\"\\u0000\"",
                               "536870913", "9007199254740993", "\"" "0000000000000000000000000000000000000000000000000000000000000000" "\""};

std::string Mutate(std::string s, Rng& rng) {
    const int edits = 1 + int(rng.Below(4));
    for (int e = 0; e < edits; ++e) {
        if (s.empty()) { s = kTokens[rng.Below(sizeof kTokens / sizeof *kTokens)]; continue; }
        const std::size_t at = rng.Below(s.size());
        switch (rng.Below(6)) {
        case 0: s[at] = char(s[at] ^ (1u << rng.Below(8))); break;
        case 1: s.resize(at); break;
        case 2: s.erase(at, 1 + rng.Below(16)); break;
        case 3: s.insert(at, s.substr(rng.Below(s.size()), rng.Below(48))); break;
        case 4: s.insert(at, kTokens[rng.Below(sizeof kTokens / sizeof *kTokens)]); break;
        default: {
            const std::size_t d = s.find_first_of("0123456789", at);
            if (d != std::string::npos) s.replace(d, 1, kTokens[rng.Below(3)]);
            else s[at] = char(rng.Below(256));
        }
        }
    }
    return s;
}

std::uint64_t Le64(const std::string& s, std::size_t at) {
    std::uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | static_cast<unsigned char>(s[at + std::size_t(i)]);
    return v;
}
void PutLe64(std::string& s, std::size_t at, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) { s[at + std::size_t(i)] = char(v & 0xff); v >>= 8; }
}

// A container with `index` in place of its own, and the trailer (length, index place and size, the index's SHA-256) written
// to match, so the reader gets past the checksum to the JSON.
std::string WithIndex(const std::string& good, const std::string& index) {
    const std::size_t t = good.size() - app::kTrailerBytes;
    const std::uint64_t indexOffset = Le64(good, t + 16);
    std::string out = good.substr(0, std::size_t(indexOffset)) + index;
    std::string trailer = good.substr(t);
    PutLe64(trailer, 8, out.size() + app::kTrailerBytes);
    PutLe64(trailer, 24, index.size());
    std::uint8_t d[32];
    okay::crypto::Sha256Hash(d, reinterpret_cast<const std::uint8_t*>(index.data()), index.size());
    std::memcpy(&trailer[32], d, 32);
    return out + trailer;
}

// Open the bytes as a container; when it opens, every entry either extracts to exactly its size and SHA-256 or is refused.
bool Probe(const fs::path& dir, const std::string& bytes, int& opened, int& extracted) {
    const fs::path file = dir / "c.okpk";
    Put(file, bytes);
    app::Container c;
    std::string err;
    if (!c.Open(file, err)) {
        CHECK(!err.empty());
        return false;
    }
    ++opened;
    for (const app::ContainerEntry& e : c.Entries()) {
        CHECK(IsSafeRelative(e.name) && e.offset >= 8);
        const fs::path out = dir / "out.bin";
        if (c.Extract(e, out, err)) {
            ++extracted;
            std::error_code ec;
            CHECK(fs::file_size(out, ec) == e.rawSize);
            std::string sha;
            CHECK(HashFile(out, sha) && sha == e.sha256);
        } else {
            CHECK(!fs::exists(out));
        }
    }
    return true;
}

void FuzzContainer(int rounds) {
    const fs::path dir = fs::temp_directory_path() / ("okayinstall-fuzz-okpk-" + RandomTag());
    fs::create_directories(dir);
    Put(dir / "src" / "a.txt", "alpha");
    Put(dir / "src" / "b.bin", std::string(3000, 'b') + "end");
    Put(dir / "src" / "empty", "");
    std::string err;
    CHECK_MSG(app::WriteContainer(dir / "good.okpk",
                                  {{"a.txt", dir / "src" / "a.txt"}, {"dir/b.bin", dir / "src" / "b.bin"}, {"empty", dir / "src" / "empty"}}, err),
              err);
    const std::string good = Get(dir / "good.okpk");
    int opened = 0, extracted = 0;
    CHECK(Probe(dir, good, opened, extracted) && extracted == 3);
    const std::size_t t = good.size() - app::kTrailerBytes;
    const std::string index = good.substr(std::size_t(Le64(good, t + 16)), std::size_t(Le64(good, t + 24)));
    Rng rng(0x0C0FFEE5);
    int rawOpened = 0, indexOpened = 0;
    extracted = 0;
    for (int i = 0; i < rounds; ++i) {
        int e = 0;
        if (Probe(dir, Mutate(good, rng), rawOpened, e)) {}
        extracted += e;
        Probe(dir, WithIndex(good, Mutate(index, rng)), indexOpened, extracted);
    }
    // Hostile trailers: lengths and offsets at the edges of 64 bits.
    const std::uint64_t edges[] = {0, 1, 7, 8, 63, 64, 72, good.size(), good.size() + 1, ~0ull, ~0ull - 7, 1ull << 63};
    for (std::uint64_t a : edges)
        for (int field : {8, 16, 24}) {
            std::string b = good;
            PutLe64(b, t + std::size_t(field), a);
            int o = 0, x = 0;
            Probe(dir, b, o, x);
        }
    // An entry that claims to inflate to the largest allowed size from a few bytes of garbage, and an entry past the data.
    for (const char* bad : {"{\"format\": \"okpk\", \"version\": 1, \"entries\": [{\"name\": \"x\", \"offset\": 8, \"size\": 5, \"rawSize\": 536870912, "
                            "\"method\": \"deflate\", \"sha256\": \"0000000000000000000000000000000000000000000000000000000000000000\"}]}",
                            "{\"format\": \"okpk\", \"version\": 1, \"entries\": [{\"name\": \"x\", \"offset\": 18446744073709551615, \"size\": 1, "
                            "\"rawSize\": 1, \"method\": \"store\", \"sha256\": \"0000000000000000000000000000000000000000000000000000000000000000\"}]}"}) {
        int o = 0, x = 0;
        Probe(dir, WithIndex(good, bad), o, x);
        CHECK(x == 0);
    }
    // Two names that are one file on Windows (case of a non-ASCII letter) are refused like "A" and "a".
    {
        Put(dir / "src" / "e1", "one");
        Put(dir / "src" / "e2", "two");
        std::string werr;
        CHECK(app::WriteContainer(dir / "case.okpk", {{"\xC3\x89t\xC3\xA9.txt", dir / "src" / "e1"}, {"\xC3\xA9t\xC3\xA9.txt", dir / "src" / "e2"}}, werr) ||
              !werr.empty());
        app::Container c;
        CHECK_MSG(!fs::exists(dir / "case.okpk") || !c.Open(dir / "case.okpk", werr), "a container with \xC3\x89t\xC3\xA9.txt and \xC3\xA9t\xC3\xA9.txt was opened");
    }
    std::printf("fuzz OKPK: %d rounds, %d damaged files opened, %d with a damaged index opened, %d entries extracted\n", rounds,
                rawOpened, indexOpened, extracted);
    std::error_code ec;
    fs::remove_all(dir, ec);
}

void FuzzSdksJson(int rounds) {
    const std::string good =
        "{\"format\": \"okayspace-sdks\", \"version\": 1, \"writer\": \"mobile tools\", \"sdks\": ["
        "{\"id\": \"android-sdk\", \"name\": \"Android SDK\", \"version\": \"34.0.0\", \"path\": \"C:/Android/Sdk\", \"state\": \"found\","
        " \"licenceUrl\": \"https://developer.android.com/studio/terms\", \"getUrl\": \"https://developer.android.com/studio\"},"
        "{\"id\": \"android-ndk\", \"state\": \"missing\", \"note\": \"Install the NDK from the Android tools.\"}]}";
    const sdk::SeamRead g = sdk::ReadSdksJson(good, true);
    CHECK(g.kind == sdk::SeamRead::Kind::Good && g.sdks.size() == 2);
    Rng rng(0x5D45);
    int goodReads = 0;
    for (int i = 0; i < rounds; ++i) {
        const std::string text = Mutate(good, rng);
        const sdk::SeamRead r = sdk::ReadSdksJson(text, true);
        if (r.kind == sdk::SeamRead::Kind::Good) {
            ++goodReads;
            CHECK(r.sdks.size() <= 64 && text.size() <= 64 * 1024);
            for (const sdk::Sdk& s : r.sdks) CHECK(!s.id.empty() && s.id.size() <= 64);
        } else if (r.kind == sdk::SeamRead::Kind::Damaged) {
            CHECK(!r.problem.empty());
        }
        CHECK(!sdk::SeamSdks(r).empty() || r.kind == sdk::SeamRead::Kind::Good);
    }
    // Too many entries, too large, deeply nested.
    std::string many = "{\"format\": \"okayspace-sdks\", \"version\": 1, \"sdks\": [";
    for (int i = 0; i < 70; ++i) many += std::string(i ? "," : "") + "{\"id\": \"x" + std::to_string(i) + "\", \"state\": \"found\"}";
    many += "]}";
    CHECK(sdk::ReadSdksJson(many, true).kind != sdk::SeamRead::Kind::Good);
    CHECK(sdk::ReadSdksJson(std::string(70 * 1024, ' ') + good, true).kind != sdk::SeamRead::Kind::Good);
    (void)sdk::ReadSdksJson(std::string(100000, '[') + std::string(100000, ']'), true);
    std::printf("fuzz sdks.json: %d rounds, %d read as good\n", rounds, goodReads);
}

}  // namespace

int main() {
    const int rounds = Rounds();
    FuzzContainer(rounds);
    FuzzSdksJson(rounds * 3);
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
