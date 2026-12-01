// OkayBackend: the move to AWS, round 1 (docs/platform/okay_backend.md section 20). Nothing here touches the network or a real
// AWS or Supabase account: every key below is AWS's documented example key or a made-up string, every answer comes from a fake.
//
//   1. Signature Version 4 against AWS's published examples: the four Amazon S3 header-signing examples (GET object with a
//      Range, PUT object, GET bucket lifecycle, GET bucket list), the S3 presigned-URL example, and three cases of AWS's
//      SigV4 test suite (get-vanilla, get-vanilla-query-order-key-case, post-vanilla). The expected signatures were typed in
//      from AWS's documentation pages.
//   2. The per-service switch: config/backend.json and backend.json parsing, the built-in text, the environment, typos ignored,
//      and StorageSwitch routing each mode ("supabase", "aws", "both" with its fallback and its mirror).
//   3. S3 request shapes through a RecordingTransport: upload, read, public read through the CDN, listing (XML to the Supabase
//      JSON shape, with paging), removal, presigned mode (the program holds no key).
//   4. AccountService::Storage() following the switch, end to end through its own test transport.
//   5. The migration copy between two fake stores: copy, SHA-256 check, resume from the journal, dry run, never touching the source.
#include "test_framework.hpp"
#include "okay/Backend/Backend.hpp"
#include "okay/Backend/Migrate.hpp"
#include "okay/Platform/Account/AccountService.hpp"
#include "okay_backend_golden.hpp"   // SaveSession, Tok, Http

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace ob = okay::backend;
namespace sv = okay::backend::aws::sigv4;
namespace acc = okay::account;

static void WriteText(const fs::path& p, const std::string& s) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << s;
}
static void SetEnv(const char* name, const char* value) {
#if defined(_WIN32)
    _putenv_s(name, value ? value : "");
#else
    if (value) setenv(name, value, 1); else unsetenv(name);
#endif
}
static bool HasHeader(const ob::Request& r, const std::string& prefix) {
    for (const auto& h : r.headers) if (h.rfind(prefix, 0) == 0) return true;
    return false;
}
static std::string HeaderValue(const ob::Request& r, const std::string& name) {
    for (const auto& h : r.headers) if (h.rfind(name + ": ", 0) == 0) return h.substr(name.size() + 2);
    return {};
}
static std::string SigOf(const ob::Request& r) {
    const std::string a = HeaderValue(r, "Authorization");
    const std::size_t p = a.find("Signature=");
    return p == std::string::npos ? std::string() : a.substr(p + 10);
}
static ob::Response Answer(long status, const std::string& body = {}) {
    ob::Response r;
    r.reached = true;
    r.status = status;
    r.ok = status >= 200 && status < 300;
    r.body = body;
    return r;
}

// ---- 1. Signature Version 4 ---------------------------------------------------------------------------------------------------

// The S3 examples' values (AWS's documented example key; not a real key).
static const char* kS3Id = "AKIAIOSFODNN7EXAMPLE";
static const char* kS3Secret = "wJalrXUtnFEMI/K7MDENG/bPxRfiCYEXAMPLEKEY";
static const long long k20130524 = 1369353600LL;   // 2013-05-24T00:00:00Z
// The SigV4 test suite's values.
static const char* kSuiteId = "AKIDEXAMPLE";
static const char* kSuiteSecret = "wJalrXUtnFEMI/K7MDENG+bPxRfiCYEXAMPLEKEY";
static const long long k20150830 = 1440938160LL;   // 2015-08-30T12:36:00Z

static void TestSigV4() {
    // Dates and encoding.
    CHECK(sv::AmzDate(k20130524) == "20130524T000000Z");
    CHECK(sv::AmzDate(k20150830) == "20150830T123600Z");
    CHECK(sv::AmzDate(951782400LL) == "20000229T000000Z");   // a leap day in a century year divisible by 400
    CHECK(sv::AmzDate(0) == "19700101T000000Z");
    CHECK(sv::UriEncode("test$file.text", false) == "test%24file.text");
    CHECK(sv::UriEncode("a b/c~d_e-f.g", false) == "a%20b/c~d_e-f.g");
    CHECK(sv::UriEncode("a/b", true) == "a%2Fb");
    CHECK(sv::UriEncode("\xC3\xA9", true) == "%C3%A9");
    CHECK(sv::PercentDecode("a%20b%2Fc%zz%4") == "a b/c%zz%4");
    CHECK(sv::CanonicalQuery("max-keys=2&prefix=J") == "max-keys=2&prefix=J");
    CHECK(sv::CanonicalQuery("lifecycle") == "lifecycle=");
    CHECK(sv::CanonicalQuery("Param2=value2&Param1=value1") == "Param1=value1&Param2=value2");
    CHECK(sv::EmptyHash() == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");

    ob::aws::Credentials s3;
    s3.accessKeyId = kS3Id;
    s3.secretAccessKey = kS3Secret;

    // S3 example: GET object (with a Range header).
    {
        ob::Request r;
        r.method = "GET";
        r.url = "https://examplebucket.s3.amazonaws.com/test.txt";
        r.headers = {"Range: bytes=0-9"};
        std::string canon;
        sv::SignRequest(r, s3, "us-east-1", "s3", k20130524, sv::EmptyHash(), true, &canon);
        CHECK(canon ==
              "GET\n/test.txt\n\nhost:examplebucket.s3.amazonaws.com\nrange:bytes=0-9\n"
              "x-amz-content-sha256:e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855\nx-amz-date:20130524T000000Z\n\n"
              "host;range;x-amz-content-sha256;x-amz-date\ne3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
        CHECK(sv::StringToSign("20130524T000000Z", "20130524/us-east-1/s3/aws4_request", canon) ==
              "AWS4-HMAC-SHA256\n20130524T000000Z\n20130524/us-east-1/s3/aws4_request\n"
              "7344ae5b7ee6c3e7e6b0fe0640412a37625d1fbfff95c48bbb2dc43964946972");
        CHECK(SigOf(r) == "f0e8bdb87c964420e857bd35b5d6ed310bd44f0170aba48dd91039c6036bdb41");
        CHECK(HeaderValue(r, "Authorization") ==
              "AWS4-HMAC-SHA256 Credential=AKIAIOSFODNN7EXAMPLE/20130524/us-east-1/s3/aws4_request, "
              "SignedHeaders=host;range;x-amz-content-sha256;x-amz-date, "
              "Signature=f0e8bdb87c964420e857bd35b5d6ed310bd44f0170aba48dd91039c6036bdb41");
    }
    // S3 example: PUT object ("Welcome to Amazon S3." as the body, a Date header and a storage class).
    {
        ob::Request r;
        r.method = "PUT";
        r.url = "https://examplebucket.s3.amazonaws.com/" + sv::UriEncode("test$file.text", false);
        r.headers = {"Date: Fri, 24 May 2013 00:00:00 GMT", "x-amz-storage-class: REDUCED_REDUNDANCY"};
        const std::string body = "Welcome to Amazon S3.";
        CHECK(sv::Sha256Hex(body) == "44ce7dd67c959e0d3524ffac1771dfbba87d2b6b4b4e99e42034a8b803f8b072");
        sv::SignRequest(r, s3, "us-east-1", "s3", k20130524, sv::Sha256Hex(body), true);
        CHECK(SigOf(r) == "98ad721746da40c64f1a55b78f14c238d841ea1380cd77a1b5971af0ece108bd");
    }
    // S3 example: GET bucket lifecycle (a sub-resource with no value).
    {
        ob::Request r;
        r.method = "GET";
        r.url = "https://examplebucket.s3.amazonaws.com/?lifecycle";
        sv::SignRequest(r, s3, "us-east-1", "s3", k20130524, sv::EmptyHash(), true);
        CHECK(SigOf(r) == "fea454ca298b7da1c68078a5d1bdbfbbe0d65c699e0f91ac7a200a0136783543");
    }
    // S3 example: GET bucket (list objects) with max-keys and prefix.
    {
        ob::Request r;
        r.method = "GET";
        r.url = "https://examplebucket.s3.amazonaws.com/?max-keys=2&prefix=J";
        sv::SignRequest(r, s3, "us-east-1", "s3", k20130524, sv::EmptyHash(), true);
        CHECK(SigOf(r) == "34b48302e7b5fa45bde8084f4b7868a86f0a534bc59db6670ed5711ef69dc6f7");
    }
    // S3 example: a presigned URL for GET /test.txt, valid 86400 seconds.
    {
        const std::string url = sv::Presign("GET", "https://examplebucket.s3.amazonaws.com/test.txt", s3, "us-east-1", "s3", k20130524, 86400);
        CHECK(url ==
              "https://examplebucket.s3.amazonaws.com/test.txt?X-Amz-Algorithm=AWS4-HMAC-SHA256"
              "&X-Amz-Credential=AKIAIOSFODNN7EXAMPLE%2F20130524%2Fus-east-1%2Fs3%2Faws4_request&X-Amz-Date=20130524T000000Z"
              "&X-Amz-Expires=86400&X-Amz-SignedHeaders=host"
              "&X-Amz-Signature=aeeed9bbccd4d02ee5c0109b86d86835f995330da4c265957d157751f604d404");
    }
    // AWS's SigV4 test suite (service "service", no x-amz-content-sha256 header).
    ob::aws::Credentials suite;
    suite.accessKeyId = kSuiteId;
    suite.secretAccessKey = kSuiteSecret;
    {
        ob::Request r;
        r.method = "GET";
        r.url = "https://example.amazonaws.com/";
        std::string canon;
        sv::SignRequest(r, suite, "us-east-1", "service", k20150830, sv::EmptyHash(), false, &canon);
        CHECK(canon == "GET\n/\n\nhost:example.amazonaws.com\nx-amz-date:20150830T123600Z\n\nhost;x-amz-date\n"
                       "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
        CHECK(HeaderValue(r, "Authorization") ==
              "AWS4-HMAC-SHA256 Credential=AKIDEXAMPLE/20150830/us-east-1/service/aws4_request, SignedHeaders=host;x-amz-date, "
              "Signature=5fa00fa31553b73ebf1942676e86291e8372ff2a2260956d9b8aae1d763fbf31");
    }
    {
        ob::Request r;
        r.method = "GET";
        r.url = "https://example.amazonaws.com/?Param2=value2&Param1=value1";
        sv::SignRequest(r, suite, "us-east-1", "service", k20150830, sv::EmptyHash(), false);
        CHECK(SigOf(r) == "b97d918cfa904a5beff61c982a1b6f458b799221646efd99d3219ec94cdf2500");
    }
    {
        ob::Request r;
        r.method = "POST";
        r.url = "https://example.amazonaws.com/";
        sv::SignRequest(r, suite, "us-east-1", "service", k20150830, sv::EmptyHash(), false);
        CHECK(SigOf(r) == "5da7c1a2acd57cee7505fc6676e4e544621c30862966e37dddb68e92efbe5d6b");
    }
    // A temporary key's token is sent and signed.
    {
        ob::aws::Credentials t = suite;
        t.sessionToken = "made-up-session-token";
        ob::Request r;
        r.method = "GET";
        r.url = "https://example.amazonaws.com/";
        sv::SignRequest(r, t, "us-east-1", "service", k20150830, sv::EmptyHash(), false);
        CHECK(HeaderValue(r, "x-amz-security-token") == "made-up-session-token");
        CHECK(HeaderValue(r, "Authorization").find("SignedHeaders=host;x-amz-date;x-amz-security-token") != std::string::npos);
    }
    // The HMAC in use agrees with the engine's own HMAC-SHA256 (RFC 4231 test case 2: key "Jefe").
    {
        const std::string key = "Jefe";
        const auto a = sv::Hmac(reinterpret_cast<const std::uint8_t*>(key.data()), key.size(), "what do ya want for nothing?");
        CHECK(sv::Hex(a.data(), a.size()) == "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
        std::cout << "  HMAC used for signing: " << sv::HmacName() << "\n";
    }
}

// ---- 2. The switch ----------------------------------------------------------------------------------------------------------

/// A Storage that records its calls and answers from a map of objects.
struct FakeStore final : ob::Storage {
    std::string name;
    std::vector<std::string> calls;
    std::map<std::string, std::string> objects;   // "<bucket>/<path>" -> bytes
    bool refuse = false;
    explicit FakeStore(std::string n) : name(std::move(n)) {}
    ob::Response Upload(const std::string& b, const std::string& p, const std::string& file, const std::string&, const ob::UploadOptions& o) override {
        calls.push_back("upload " + b + "/" + p + (o.upsert ? " upsert" : ""));
        if (refuse) return Answer(403);
        std::ifstream f(file, std::ios::binary);
        objects[b + "/" + sv::PercentDecode(p)] = std::string(std::istreambuf_iterator<char>(f), {});
        return Answer(200);
    }
    ob::Response ReadPublic(const std::string& b, const std::string& p, const std::string&) override {
        calls.push_back("readpublic " + b + "/" + p);
        auto it = objects.find(b + "/" + sv::PercentDecode(p));
        return it == objects.end() ? Answer(404) : Answer(200, it->second);
    }
    ob::Response Read(const std::string& b, const std::string& p) override {
        calls.push_back("read " + b + "/" + p);
        auto it = objects.find(b + "/" + sv::PercentDecode(p));
        return it == objects.end() ? Answer(404) : Answer(200, it->second);
    }
    /// Supabase's listing shape: the entries directly under the prefix, folders with "id": null.
    ob::Response List(const std::string& b, const ob::ListOptions& o) override {
        calls.push_back("list " + b + "/" + o.prefix);
        const std::string full = b + "/" + sv::PercentDecode(o.prefix);
        std::vector<std::string> names;
        std::vector<bool> folder;
        for (const auto& kv : objects) {
            if (kv.first.compare(0, full.size(), full) != 0) continue;
            const std::string rest = kv.first.substr(full.size());
            const std::size_t slash = rest.find('/');
            const std::string n = slash == std::string::npos ? rest : rest.substr(0, slash);
            if (!names.empty() && names.back() == n) continue;
            names.push_back(n);
            folder.push_back(slash != std::string::npos);
        }
        std::string body = "[";
        for (std::size_t i = (std::size_t)o.offset; i < names.size() && i < (std::size_t)(o.offset + o.limit); ++i) {
            body += (body.size() > 1 ? "," : "") + std::string("{\"name\":") + okay::json::Quoted(names[i]) +
                    (folder[i] ? ",\"id\":null}" : ",\"id\":\"x\",\"metadata\":{\"size\":" +
                                     std::to_string(objects[full + names[i]].size()) + ",\"mimetype\":\"text/plain\",\"cacheControl\":\"max-age=30\"}}");
        }
        return Answer(200, body + "]");
    }
    ob::Response Remove(const std::string& b, const std::vector<std::string>& ps) override {
        calls.push_back("remove " + b + " x" + std::to_string(ps.size()));
        return Answer(200, "[]");
    }
    ob::Response RemoveObject(const std::string& b, const std::string& p) override {
        calls.push_back("removeobject " + b + "/" + p);
        objects.erase(b + "/" + p);
        return Answer(200);
    }
    std::string PublicUrl(const std::string& b, const std::string& p) const override { return "https://" + name + "/" + b + "/" + p; }
};

static void TestSwitch(const fs::path& root) {
    // Parsing: words, typos, the built-in text, backend.json, the environment.
    ob::ServiceMode m = ob::ServiceMode::Supabase;
    CHECK(ob::ParseServiceMode(" Both\n", m) && m == ob::ServiceMode::Both);
    CHECK(ob::ParseServiceMode("AWS", m) && m == ob::ServiceMode::Aws);
    CHECK(!ob::ParseServiceMode("awz", m) && m == ob::ServiceMode::Aws);   // a typo leaves it as it was
    {
        ob::Services s;
        CHECK(s.storage == ob::ServiceMode::Supabase && s.functions == ob::ServiceMode::Supabase && s.database == ob::ServiceMode::Supabase &&
              s.auth == ob::ServiceMode::Supabase);
        CHECK(s.Effective("storage") == ob::ServiceMode::Supabase);
    }
    {
        // The repository's own config/backend.json: every service on Supabase, nothing on AWS (the default the programs ship).
        std::ifstream f(fs::path(OKAY_SOURCE_DIR) / "config" / "backend.json", std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(f)), {});
        ob::Services s;
        CHECK(ob::ApplyServicesJson(text, s));
        CHECK(s.storage == ob::ServiceMode::Supabase && s.functions == ob::ServiceMode::Supabase);
        CHECK(s.database == ob::ServiceMode::Supabase && s.auth == ob::ServiceMode::Supabase);
        CHECK(!s.aws.Ready());
        CHECK(text.find("secret") == std::string::npos && text.find("AKIA") == std::string::npos);   // public values only
    }
    {
        ob::Services s;
        CHECK(ob::ApplyServicesJson(R"({"storage":"both","functions":"aws","database":"nonsense","auth":7,
            "aws":{"region":"eu-west-1","publicBucket":"okay-public","privateBucket":"okay-projects","cdn":"https://d1.cloudfront.net",
                   "avatarsBucket":"bad value; with spaces"}})", s));
        CHECK(s.storage == ob::ServiceMode::Both);
        CHECK(s.functions == ob::ServiceMode::Aws);
        CHECK(s.database == ob::ServiceMode::Supabase && s.auth == ob::ServiceMode::Supabase);   // unknown word, not a string
        CHECK(s.aws.region == "eu-west-1" && s.aws.publicBucket == "okay-public" && s.aws.cdn == "https://d1.cloudfront.net");
        CHECK(s.aws.avatarsBucket.empty());   // odd characters are refused
        CHECK(s.Effective("storage") == ob::ServiceMode::Both);
        CHECK(s.Effective("functions") == ob::ServiceMode::Supabase);   // no AWS side built yet: stays on Supabase
        CHECK(!ob::ApplyServicesJson("[1,2]", s) && !ob::ApplyServicesJson("{", s));
    }
    {
        ob::Services s;
        ob::ApplyServicesText("storage=aws;region=us-east-1;publicBucket=pub;cdn=https://d2.cloudfront.net;database=both;junk", s);
        CHECK(s.storage == ob::ServiceMode::Aws && s.database == ob::ServiceMode::Both && s.aws.Ready());
    }
    {
        // Built in < backend.json < environment.
        const fs::path dir = root / "svc";
        WriteText(dir / "backend.json", R"({"storage":"both","aws":{"region":"us-west-2","publicBucket":"p2"}})");
        std::map<std::string, std::string> env = {{"OKAY_BACKEND_STORAGE", "supabase"}, {"OKAY_BACKEND_AUTH", "both"}};
        auto get = [&env](const char* n) -> const char* { auto it = env.find(n); return it == env.end() ? nullptr : it->second.c_str(); };
        ob::Services s = ob::LoadServices(dir, "storage=aws;region=us-east-1;publicBucket=p1", get);
        CHECK(s.storage == ob::ServiceMode::Supabase);   // the environment wins
        CHECK(s.auth == ob::ServiceMode::Both);
        CHECK(s.aws.region == "us-west-2" && s.aws.publicBucket == "p2");   // the file wins over the built-in text
        CHECK(s.sources.size() == 4 && s.sources[0] == "built in" && s.sources[1] == "backend.json");
        env.clear();
        s = ob::LoadServices(dir, "", get);
        CHECK(s.storage == ob::ServiceMode::Both);
        s = ob::LoadServices(root / "nothing-here", "", get);
        CHECK(s.storage == ob::ServiceMode::Supabase && s.sources.empty());
    }

    const fs::path file = root / "up.bin";
    WriteText(file, "hello");
    // "supabase": everything to the old side.
    {
        auto a = std::make_shared<FakeStore>("old"), b = std::make_shared<FakeStore>("new");
        ob::StorageSwitch sw(a, b, ob::ServiceMode::Supabase);
        sw.Upload("chat", "u/x.png", file.string(), "image/png");
        sw.Read("projects", "u/p.zip");
        CHECK(a->calls.size() == 2 && b->calls.empty());
        CHECK(sw.PublicUrl("chat", "u/x.png") == "https://old/chat/u/x.png");
    }
    // "aws": everything to the new side.
    {
        auto a = std::make_shared<FakeStore>("old"), b = std::make_shared<FakeStore>("new");
        ob::StorageSwitch sw(a, b, ob::ServiceMode::Aws);
        sw.Upload("chat", "u/x.png", file.string(), "image/png");
        sw.List("chat", ob::ListOptions{});
        sw.RemoveObject("chat", "u/x.png");
        CHECK(a->calls.empty() && b->calls.size() == 3);
        CHECK(sw.PublicUrl("chat", "u/x.png") == "https://new/chat/u/x.png");
    }
    // No AWS side (not configured): every mode is "supabase".
    {
        auto a = std::make_shared<FakeStore>("old");
        ob::StorageSwitch sw(a, nullptr, ob::ServiceMode::Aws);
        CHECK(sw.Mode() == ob::ServiceMode::Supabase);
        CHECK(sw.Upload("chat", "x", file.string(), "").ok && a->calls.size() == 1);
    }
    // "both": write to both (Supabase first and only then AWS), read AWS first with a fallback, list and public links on Supabase.
    {
        auto a = std::make_shared<FakeStore>("old"), b = std::make_shared<FakeStore>("new");
        ob::StorageSwitch sw(a, b, ob::ServiceMode::Both);
        ob::UploadOptions o;   // upsert false: Supabase decides; the copy replaces
        const ob::Response up = sw.Upload("chat", "u/x.png", file.string(), "image/png", o);
        CHECK(up.ok);
        CHECK(a->calls.size() == 1 && a->calls[0] == "upload chat/u/x.png");
        CHECK(b->calls.size() == 1 && b->calls[0] == "upload chat/u/x.png upsert");
        CHECK(sw.Mirror().copied == 1 && sw.Mirror().failed == 0);
        // Read: AWS has it -> from AWS, Supabase not asked.
        a->calls.clear(); b->calls.clear();
        CHECK(sw.Read("chat", "u/x.png").body == "hello");
        CHECK(b->calls.size() == 1 && a->calls.empty());
        // AWS lacks it -> falls back to Supabase.
        a->objects["chat/only-old.txt"] = "old bytes";
        a->calls.clear(); b->calls.clear();
        CHECK(sw.ReadPublic("chat", "only-old.txt").body == "old bytes");
        CHECK(b->calls.size() == 1 && a->calls.size() == 1);
        // List and public links stay on Supabase.
        a->calls.clear(); b->calls.clear();
        sw.List("chat", ob::ListOptions{});
        CHECK(a->calls.size() == 1 && b->calls.empty());
        CHECK(sw.PublicUrl("chat", "u/x.png") == "https://old/chat/u/x.png");
        // Removals go to both.
        a->calls.clear(); b->calls.clear();
        sw.RemoveObject("chat", "u/x.png");
        sw.Remove("chat", {"a", "b"});
        CHECK(a->calls.size() == 2 && b->calls.size() == 2);
        // Supabase refuses: nothing goes to AWS, Supabase's answer is the answer.
        a->refuse = true;
        a->calls.clear(); b->calls.clear();
        CHECK(sw.Upload("chat", "u/y.png", file.string(), "image/png").status == 403);
        CHECK(b->calls.empty());
        // AWS refuses the copy: the upload still succeeds (Supabase is the record) and the miss is counted.
        a->refuse = false;
        b->refuse = true;
        CHECK(sw.Upload("chat", "u/z.png", file.string(), "image/png").ok);
        CHECK(sw.Mirror().failed == 1 && sw.Mirror().lastError == "status 403");
        // Copies of one switch share the report.
        ob::StorageSwitch copy = sw;
        CHECK(copy.Mirror().failed == 1);
    }
}

// ---- 3. S3 request shapes ---------------------------------------------------------------------------------------------------

static ob::aws::S3Config TestConfig() {
    ob::aws::S3Config c;
    c.region = "eu-west-1";
    c.publicBucket = "okay-public";
    c.privateBucket = "okay-projects";
    c.avatarsBucket = "okay-avatars";
    c.cdn = "https://d111111abcdef8.cloudfront.net/";
    return c;
}

static void TestS3Shapes(const fs::path& root) {
    ob::aws::Credentials keys;
    keys.accessKeyId = "AKIDMADEUPFORTESTS";
    keys.secretAccessKey = "made-up-secret-for-tests";
    const ob::aws::S3Config cfg = TestConfig();
    ob::RecordingTransport t;
    t.answer = [](const ob::Request&) { return Answer(200); };
    ob::aws::Storage st(cfg, ob::aws::Signer::WithKeys(keys, cfg.region, [] { return k20130524; }), t);

    // Upload: PUT to the right bucket and key, the file's SHA-256 signed, "If-None-Match: *" without upsert, the cache time.
    const fs::path file = root / "s3" / "VERSION.txt";
    WriteText(file, "2.950.0\n");
    ob::UploadOptions o;
    o.cacheSeconds = 30;
    ob::Response r = st.Upload("releases", "dev/VERSION.txt", file.string(), "text/plain", o);
    CHECK(r.ok && r.body == "{\"Key\":\"releases/dev/VERSION.txt\"}");
    CHECK(t.sent.size() == 1);
    const ob::Request& up = t.sent[0];
    CHECK(up.method == "PUT");
    CHECK(up.url == "https://okay-public.s3.eu-west-1.amazonaws.com/releases/dev/VERSION.txt");
    CHECK(up.bodyFile == file.string() && up.body.empty());
    CHECK(HeaderValue(up, "Content-Type") == "text/plain");
    CHECK(HeaderValue(up, "Cache-Control") == "max-age=30");
    CHECK(HeaderValue(up, "If-None-Match") == "*");
    CHECK(HeaderValue(up, "x-amz-content-sha256") == sv::Sha256Hex("2.950.0\n"));
    CHECK(HeaderValue(up, "x-amz-date") == "20130524T000000Z");
    CHECK(HeaderValue(up, "Authorization").rfind("AWS4-HMAC-SHA256 Credential=AKIDMADEUPFORTESTS/20130524/eu-west-1/s3/aws4_request, "
                                                 "SignedHeaders=cache-control;content-type;host;if-none-match;x-amz-content-sha256;x-amz-date, Signature=", 0) == 0);
    for (const auto& h : up.headers) CHECK(h.find("made-up-secret-for-tests") == std::string::npos);   // the secret never goes out
    // Upsert: no If-None-Match. An encoded path is decoded once and encoded the AWS way.
    t.sent.clear();
    o.upsert = true;
    st.Upload("chat", "u1/my%20pic.png", file.string(), "", o);
    CHECK(t.sent[0].url == "https://okay-public.s3.eu-west-1.amazonaws.com/chat/u1/my%20pic.png");
    CHECK(!HasHeader(t.sent[0], "If-None-Match") && HeaderValue(t.sent[0], "Content-Type") == "application/octet-stream");
    // A file that cannot be read is refused before anything is sent.
    t.sent.clear();
    CHECK(!st.Upload("chat", "x", (root / "missing.bin").string(), "").ok && t.sent.empty());

    // Buckets: projects -> private, avatars -> avatars.
    t.sent.clear();
    st.Read("projects", "u1/game.zip");
    st.RemoveObject("avatars", "u1/a.png");
    CHECK(t.sent[0].method == "GET" && t.sent[0].url == "https://okay-projects.s3.eu-west-1.amazonaws.com/projects/u1/game.zip");
    CHECK(HeaderValue(t.sent[0], "x-amz-content-sha256") == sv::EmptyHash() && HasHeader(t.sent[0], "Authorization: "));
    CHECK(t.sent[1].method == "DELETE" && t.sent[1].url == "https://okay-avatars.s3.eu-west-1.amazonaws.com/avatars/u1/a.png");

    // Public reads and addresses: through the CDN, unsigned.
    t.sent.clear();
    st.ReadPublic("releases", "versions.json", "cb=5");
    CHECK(t.sent[0].url == "https://d111111abcdef8.cloudfront.net/releases/versions.json?cb=5" && t.sent[0].headers.empty());
    CHECK(st.PublicUrl("avatars", "u1/a.png") == "https://d111111abcdef8.cloudfront.net/avatars/u1/a.png");
    {
        ob::aws::S3Config noCdn = cfg;
        noCdn.cdn.clear();
        ob::aws::Storage plain(noCdn, ob::aws::Signer(), t);
        CHECK(plain.PublicUrl("releases", "VERSION.txt") == "https://okay-public.s3.eu-west-1.amazonaws.com/releases/VERSION.txt");
        noCdn.endpoint = "http://127.0.0.1:9/";
        CHECK(noCdn.ObjectUrl("chat", "a b") == "http://127.0.0.1:9/okay-public/chat/a%20b");
        // No key and no presigner: a write is refused without sending anything.
        t.sent.clear();
        const ob::Response nope = plain.RemoveObject("chat", "x");
        CHECK(!nope.ok && !nope.reached && nope.error.find("not set up for writing") != std::string::npos && t.sent.empty());
    }

    // Listing: ListObjectsV2 with "/" folders, two pages joined, answered in Supabase's JSON shape.
    t.sent.clear();
    int page = 0;
    t.answer = [&page](const ob::Request&) {
        if (page++ == 0)
            return Answer(200, "<?xml version=\"1.0\"?><ListBucketResult><IsTruncated>true</IsTruncated>"
                               "<Contents><Key>releases/dev/DEV.txt</Key><LastModified>2026-12-01T10:00:00.000Z</LastModified>"
                               "<ETag>&quot;abc&quot;</ETag><Size>8</Size></Contents>"
                               "<CommonPrefixes><Prefix>releases/dev/v1/</Prefix></CommonPrefixes>"
                               "<NextContinuationToken>tok/en+1=</NextContinuationToken></ListBucketResult>");
        return Answer(200, "<ListBucketResult><IsTruncated>false</IsTruncated>"
                           "<Contents><Key>releases/dev/a&amp;b.txt</Key><Size>3</Size><ETag>\"e2\"</ETag></Contents>"
                           "<CommonPrefixes><Prefix>releases/dev/v2/</Prefix></CommonPrefixes></ListBucketResult>");
    };
    ob::ListOptions lo;
    lo.prefix = "dev/";
    lo.limit = 100;
    r = st.List("releases", lo);
    CHECK(r.ok);
    CHECK(t.sent.size() == 2);
    CHECK(t.sent[0].url == "https://okay-public.s3.eu-west-1.amazonaws.com/?list-type=2&delimiter=%2F&max-keys=1000&prefix=releases%2Fdev%2F");
    CHECK(t.sent[1].url.find("&continuation-token=tok%2Fen%2B1%3D") != std::string::npos);
    okay::json::Value v;
    CHECK(okay::json::Parse(r.body, v) && v.IsArray() && v.array.size() == 4);
    if (v.array.size() == 4) {
        CHECK(v.array[0].Get("name")->string == "DEV.txt" && v.array[0].Get("id")->string == "abc");
        CHECK(v.array[0].Get("metadata")->Get("size")->number == 8);
        CHECK(v.array[1].Get("name")->string == "v1" && v.array[1].Get("id")->IsNull());
        CHECK(v.array[2].Get("name")->string == "a&b.txt");
        CHECK(v.array[3].Get("name")->string == "v2" && v.array[3].Get("id")->IsNull());
    }
    // offset and limit.
    page = 0;
    t.sent.clear();
    lo.offset = 1;
    lo.limit = 2;
    r = st.List("releases", lo);
    CHECK(okay::json::Parse(r.body, v) && v.array.size() == 2 && v.array[0].Get("name")->string == "v1");
    // Several removals: one DeleteObject each, the removed ones listed.
    t.sent.clear();
    t.answer = [](const ob::Request& q) { return Answer(q.url.find("bad") == std::string::npos ? 204 : 403); };
    r = st.Remove("chat", {"u1/a.png", "u1/bad.png", "u1/c.png"});
    CHECK(t.sent.size() == 3 && !r.ok && r.status == 403);
    CHECK(r.body == "[{\"name\":\"chat/u1/a.png\"},{\"name\":\"chat/u1/c.png\"}]");

    // Presigned mode (what a program uses: no key on the computer). The URL comes from the presigner; nothing is signed here.
    t.sent.clear();
    std::vector<ob::aws::PresignAsk> asked;
    t.answer = [](const ob::Request&) { return Answer(200); };
    ob::aws::Storage pre(cfg, ob::aws::Signer::WithPresigner([&asked](const ob::aws::PresignAsk& a, std::string&) {
        asked.push_back(a);
        return std::string("https://okay-public.s3.eu-west-1.amazonaws.com/chat/u1/x.png?X-Amz-Signature=made-up");
    }), t);
    CHECK(pre.Upload("chat", "u1/x.png", file.string(), "image/png").ok);
    CHECK(asked.size() == 1 && asked[0].method == "PUT" && asked[0].bucket == "chat" && asked[0].path == "u1/x.png" && asked[0].contentType == "image/png");
    CHECK(t.sent[0].url == "https://okay-public.s3.eu-west-1.amazonaws.com/chat/u1/x.png?X-Amz-Signature=made-up");
    CHECK(!HasHeader(t.sent[0], "Authorization") && !HasHeader(t.sent[0], "x-amz-content-sha256"));
    // The function presigner: its request body, and the plain reason when the function is missing.
    std::string sentJson;
    auto fp = ob::aws::FunctionPresigner([&sentJson](const std::string& json) { sentJson = json; return Answer(200, "{\"url\":\"https://s3.example/x?sig\"}"); });
    std::string why;
    ob::aws::PresignAsk ask{"GET", "projects", "u1/a b.zip", "", ""};
    CHECK(fp(ask, why) == "https://s3.example/x?sig");
    CHECK(sentJson == "{\"method\":\"GET\",\"bucket\":\"projects\",\"path\":\"u1/a b.zip\",\"query\":\"\",\"contentType\":\"\"}");
    auto missing = ob::aws::FunctionPresigner([](const std::string&) { return Answer(404, "{}"); });
    CHECK(missing(ask, why).empty() && why == "the storage-presign function is not deployed yet");
    auto bad = ob::aws::FunctionPresigner([](const std::string&) { return Answer(200, "{\"url\":\"file:///etc/passwd\"}"); });
    ob::aws::Storage badStore(cfg, ob::aws::Signer::WithPresigner(bad), t);
    t.sent.clear();
    CHECK(!badStore.Read("projects", "x").ok && t.sent.empty());   // only http(s) addresses are followed
}

// ---- 4. AccountService following the switch --------------------------------------------------------------------------------

static void TestAccountService(const fs::path& root) {
    const fs::path dir = root / "acct";
    golden::SaveSession(dir, "u1", golden::Tok(1), "refresh-1");
    WriteText(dir / "backend.json", R"({"storage":"both","aws":{"region":"eu-west-1","publicBucket":"okay-public","cdn":"https://cdn.example.test"}})");
    acc::AccountService svc(dir, golden::kUrl, golden::kKey, acc::Provider::Supabase);
    std::vector<std::string> log;
    svc.SetTransportForTest([&log](const std::string& method, const std::string& url, const std::vector<std::string>&, const std::string& body) {
        log.push_back(method + " " + url);
        if (url.find("/functions/v1/storage-presign") != std::string::npos) {
            CHECK(body.find("\"bucket\":\"chat\"") != std::string::npos);
            return golden::Http(200, "{\"url\":\"https://okay-public.s3.eu-west-1.amazonaws.com/chat/u1/f.png?X-Amz-Signature=made-up\"}");
        }
        if (url.find("cdn.example.test") != std::string::npos) return golden::Http(404, "");
        return golden::Http(200, "{\"Key\":\"chat/u1/f.png\"}");
    });
    CHECK(svc.BackendServices().storage == ob::ServiceMode::Both);
    const fs::path file = root / "acct-up.png";
    WriteText(file, "png");
    auto storage = svc.Storage();
    CHECK(storage.Mode() == ob::ServiceMode::Both);
    CHECK(storage.Upload("chat", "u1/f.png", file.string(), "image/png").ok);
    CHECK(log.size() == 3);
    if (log.size() == 3) {
        CHECK(log[0] == "POST https://backend.example.test/storage/v1/object/chat/u1/f.png");        // Supabase first
        CHECK(log[1] == "POST https://backend.example.test/functions/v1/storage-presign");         // then the presign, signed in
        CHECK(log[2].rfind("PUT https://okay-public.s3.eu-west-1.amazonaws.com/chat/u1/f.png?", 0) == 0);   // then S3
    }
    CHECK(storage.Mirror().copied == 1);
    // The public link stays Supabase's in "both"; a read tries the CDN, then falls back.
    CHECK(storage.PublicUrl("chat", "u1/f.png") == "https://backend.example.test/storage/v1/object/public/chat/u1/f.png");
    log.clear();
    CHECK(storage.ReadPublic("chat", "u1/f.png").ok);
    CHECK(log.size() == 2 && log[0] == "GET https://cdn.example.test/chat/u1/f.png" &&
          log[1] == "GET https://backend.example.test/storage/v1/object/public/chat/u1/f.png");

    // With no backend.json (the shipped default), Storage() sends exactly what it always sent: Supabase only.
    const fs::path plain = root / "acct-plain";
    golden::SaveSession(plain, "u1", golden::Tok(1), "refresh-1");
    acc::AccountService svc2(plain, golden::kUrl, golden::kKey, acc::Provider::Supabase);
    log.clear();
    svc2.SetTransportForTest([&log](const std::string& method, const std::string& url, const std::vector<std::string>&, const std::string&) {
        log.push_back(method + " " + url);
        return golden::Http(200, "{}");
    });
    CHECK(svc2.Storage().Mode() == ob::ServiceMode::Supabase);
    svc2.Storage().Upload("chat", "u1/f.png", file.string(), "image/png");
    CHECK(log.size() == 1 && log[0] == "POST https://backend.example.test/storage/v1/object/chat/u1/f.png");
}

// ---- 5. Migration --------------------------------------------------------------------------------------------------------------

static void TestMigrate(const fs::path& root) {
    FakeStore from("supabase"), to("aws");
    from.objects["releases/VERSION.txt"] = "2.950.0\n";
    from.objects["releases/v2.950.0/OkaySpace.exe"] = std::string("MZ\0\x01binary", 10);
    from.objects["releases/v2.950.0/notes/a b.txt"] = "spaces in the name";
    from.objects["avatars/u1/a.png"] = "png";
    const auto sourceBefore = from.objects;
    std::vector<std::string> said;
    auto say = [&said](const std::string& s) { said.push_back(s); };

    // Dry run: lists and counts, writes nothing anywhere.
    ob::migrate::Options o;
    o.buckets = {"releases", "avatars"};
    o.dryRun = true;
    o.journal = (root / "mig" / "j.journal").string();
    fs::create_directories(root / "mig");
    ob::migrate::Report rep = ob::migrate::CopyStorage(from, to, o, say);
    CHECK(rep.listed == 4 && rep.copied == 0 && rep.failed == 0 && rep.bytes == 8 + 10 + 18 + 3);
    CHECK(to.objects.empty() && to.calls.empty() && !fs::exists(o.journal));

    // A copy, with the destination refusing one file: three copied and checked, one failed, nothing deleted.
    o.dryRun = false;
    said.clear();
    struct RefuseOne final : ob::Storage {
        FakeStore& s;
        explicit RefuseOne(FakeStore& f) : s(f) {}
        ob::Response Upload(const std::string& b, const std::string& p, const std::string& f, const std::string& t, const ob::UploadOptions& o) override {
            if (p.find("OkaySpace.exe") != std::string::npos) return Answer(500);
            return s.Upload(b, p, f, t, o);
        }
        ob::Response ReadPublic(const std::string& b, const std::string& p, const std::string& q) override { return s.ReadPublic(b, p, q); }
        ob::Response Read(const std::string& b, const std::string& p) override { return s.Read(b, p); }
        ob::Response List(const std::string& b, const ob::ListOptions& o) override { return s.List(b, o); }
        ob::Response Remove(const std::string& b, const std::vector<std::string>& p) override { return s.Remove(b, p); }
        ob::Response RemoveObject(const std::string& b, const std::string& p) override { return s.RemoveObject(b, p); }
        std::string PublicUrl(const std::string& b, const std::string& p) const override { return s.PublicUrl(b, p); }
    } refusing(to);
    rep = ob::migrate::CopyStorage(from, refusing, o, say);
    CHECK(rep.listed == 4 && rep.copied == 3 && rep.failed == 1 && rep.skipped == 0);
    CHECK(to.objects.size() == 3 && to.objects["releases/v2.950.0/notes/a b.txt"] == "spaces in the name");
    CHECK(to.calls.end() != std::find(to.calls.begin(), to.calls.end(), "upload releases/v2.950.0/notes/a%20b.txt upsert"));
    // Run again (resume): what the journal lists is skipped, only the failed one is copied.
    to.calls.clear();
    rep = ob::migrate::CopyStorage(from, to, o, say);
    CHECK(rep.skipped == 3 && rep.copied == 1 && rep.failed == 0);
    CHECK(to.objects.size() == 4 && to.objects["releases/v2.950.0/OkaySpace.exe"] == from.objects["releases/v2.950.0/OkaySpace.exe"]);
    {
        std::ifstream j(o.journal);
        std::string line;
        int n = 0;
        while (std::getline(j, line)) {
            ++n;
            CHECK(line.size() > 65 && line[64] == ' ');
        }
        CHECK(n == 4);
    }
    // A third run copies nothing.
    rep = ob::migrate::CopyStorage(from, to, o, say);
    CHECK(rep.skipped == 4 && rep.copied == 0);
    // The source was only listed and read: never written or deleted.
    CHECK(from.objects == sourceBefore);
    for (const std::string& c : from.calls) CHECK(c.rfind("list ", 0) == 0 || c.rfind("read ", 0) == 0);

    // A destination that gives back different bytes: the copy is not trusted (not in the journal, counted as failed).
    struct Corrupt final : ob::Storage {
        FakeStore& s;
        explicit Corrupt(FakeStore& f) : s(f) {}
        ob::Response Upload(const std::string& b, const std::string& p, const std::string& f, const std::string& t, const ob::UploadOptions& o) override { return s.Upload(b, p, f, t, o); }
        ob::Response ReadPublic(const std::string& b, const std::string& p, const std::string& q) override { return s.ReadPublic(b, p, q); }
        ob::Response Read(const std::string& b, const std::string& p) override { ob::Response r = s.Read(b, p); r.body += "!"; return r; }
        ob::Response List(const std::string& b, const ob::ListOptions& o) override { return s.List(b, o); }
        ob::Response Remove(const std::string& b, const std::vector<std::string>& p) override { return s.Remove(b, p); }
        ob::Response RemoveObject(const std::string& b, const std::string& p) override { return s.RemoveObject(b, p); }
        std::string PublicUrl(const std::string& b, const std::string& p) const override { return s.PublicUrl(b, p); }
    };
    FakeStore to2("aws2");
    Corrupt corrupt(to2);
    ob::migrate::Options o2 = o;
    o2.journal = (root / "mig" / "j2.journal").string();
    rep = ob::migrate::CopyStorage(from, corrupt, o2, say);
    CHECK(rep.copied == 0 && rep.failed == 4);
    CHECK(!rep.problems.empty() && rep.problems[0].find("SHA-256 differs") != std::string::npos);
    CHECK(ob::migrate::ReadJournal(o2.journal).empty());
}

int main() {
    RUN_SUITE("okay_backend_aws");
    for (const char* n : {"OKAY_BACKEND", "OKAY_BACKEND_STORAGE", "OKAY_BACKEND_FUNCTIONS", "OKAY_BACKEND_DATABASE", "OKAY_BACKEND_AUTH"})
        SetEnv(n, nullptr);   // the developer's own settings must not decide these results
    const fs::path root = fs::temp_directory_path() / ("okay_backend_aws_test_" + acc::detail::RandomHex(8));
    fs::create_directories(root);
    TestSigV4();
    TestSwitch(root);
    TestS3Shapes(root);
    TestAccountService(root);
    TestMigrate(root);
    std::error_code ec;
    fs::remove_all(root, ec);
    TEST_MAIN_RESULT();
}
