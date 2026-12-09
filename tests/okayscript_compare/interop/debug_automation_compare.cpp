// The automation command table's checks (engine/src/Automation/Automation.cpp: okay::automation) against the OkayScript
// port (okayscript/engine/debug/automation.okay through automation_c.okay, compiled with `okayscript build --emit obj`
// and linked here). Random registries: commands with good and bad names (case, doubled dots, names that collide as MCP
// tool names), no handler, parameters of every type with descriptions, options, defaults of every JSON kind, repeated
// or empty names, flags; aliases of commands and of aliases. Then List by prefix, Describe of every command, Validate
// and Run on random parameters (unknown names, nulls, wrong types, Vec3 in both forms and broken, options, missing
// required ones, not an object) on hosts with and without the editor, a scene and Play (the C++'s handler answers
// {"ran":true}: the port says it would run), the Call readers (Int of huge numbers through SafeInt64), and a job's
// Report, Note (the newest 200) and JSON. The scene-bound rest of Automation.cpp is left out by the linker
// (-ffunction-sections, --gc-sections in debug_automation_compare.cxxflags). Every answer: the same text. Our own code.
#include "c_abi.hpp"

#include "okay/Automation/Automation.hpp"
#include "../../../engine/src/Automation/Automation.cpp"

#include "compare_util.hpp"

#ifdef _WIN32
// MinGW's linker keeps the undefined references of the scene-bound half it leaves out (--gc-sections drops the code but
// still asks for these): stand-ins that nothing here calls.
namespace okay {
std::string GameObject::Path() const { return {}; }
std::shared_ptr<const ComponentTypeInfo> PropertyRegistry::FindFor(const Component&) { return {}; }
GameObject* Scene::FindByGuid(const std::string&) const { return nullptr; }
std::vector<GameObject*> Scene::FindGameObjectsWithName(const std::string&) const { return {}; }
std::vector<GameObject*> Scene::FindAllByPath(const std::string&) const { return {}; }
Vec3 Transform::Position() const { return {}; }
void Transform::SettleChildren() const {}
namespace automation::detail {
void RegisterEngineCommands(Registry&) {}
}  // namespace automation::detail
namespace scriptbind {
const ClassBinding* ClassOf(const Component&) { return nullptr; }
}  // namespace scriptbind
}  // namespace okay
#endif

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

extern "C" {
OKAY_C uint64_t okay_debug_auto_new();
OKAY_C void okay_debug_auto_free(uint64_t h);
OKAY_C bool okay_debug_auto_add(uint64_t h, const uint8_t* c, uint64_t nc);
OKAY_C bool okay_debug_auto_alias(uint64_t h, const uint8_t* a, uint64_t na, const uint8_t* t, uint64_t nt);
OKAY_C uint64_t okay_debug_auto_list(uint64_t h, const uint8_t* p, uint64_t np, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_auto_describe(uint64_t h, const uint8_t* n, uint64_t nn, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_auto_validate(uint64_t h, const uint8_t* n, uint64_t nn, const uint8_t* p, uint64_t np, uint8_t* out,
                                         uint64_t room);
OKAY_C uint64_t okay_debug_auto_run_check(uint64_t h, const uint8_t* n, uint64_t nn, const uint8_t* p, uint64_t np, bool editor,
                                          bool scene, bool playing, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_auto_call_get(const uint8_t* p, uint64_t np, const uint8_t* n, uint64_t nn, uint8_t* out, uint64_t room);
OKAY_C void okay_debug_auto_job_new(uint64_t h, const uint8_t* id, uint64_t nid, const uint8_t* c, uint64_t nc);
OKAY_C void okay_debug_auto_job_report(uint64_t h, double done, double outOf, const uint8_t* w, uint64_t nw);
OKAY_C void okay_debug_auto_job_note(uint64_t h, const uint8_t* l, uint64_t nl);
OKAY_C void okay_debug_auto_job_state(uint64_t h, int32_t state, const uint8_t* r, uint64_t nr);
OKAY_C uint64_t okay_debug_auto_job_json(uint64_t h, bool withResult, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_debug_auto_job_changes(uint64_t h);
}

namespace {

using namespace okay;
using namespace okay::automation;

std::string Pick(InputRandom& r, std::initializer_list<const char*> v) {
    const uint32_t i = r.Below((uint32_t)v.size());
    return *(v.begin() + i);
}

class TestHost : public Host {
public:
    bool editor = false, scenePresent = true, playing = false;
    Scene* scene() override { return scenePresent ? reinterpret_cast<Scene*>(this) : nullptr; }   // never read here
    bool hasEditor() const override { return editor; }
    bool isPlaying() const override { return playing; }
};

json::Value RandomJson(InputRandom& r, int depth) {
    switch (r.Below(depth > 1 ? 6 : 9)) {
    case 0: return json::Value();
    case 1: return json::Value::Boolean(r.Below(2) == 0);
    case 2: {
        if (r.Below(5) == 0) return json::Value::Num(1e300);
        const int k = RandInt(r, -5, 5);
        return json::Value::Num(k * (r.Below(3) == 0 ? 0.5 : 1.0));
    }
    case 3: return json::Value::Str(Pick(r, {"fast", "slow", "", "x\"y", "\xc3\xa9"}));
    case 4: {
        json::Value a = json::Value::Arr();
        const uint32_t n = r.Below(4);
        for (uint32_t i = 0; i < n; ++i) a.Push(r.Below(4) == 0 ? RandomJson(r, depth + 1) : json::Value::Num(RandInt(r, -3, 3)));
        return a;
    }
    case 5: {
        json::Value o = json::Value::Obj();
        for (const char* k : {"x", "y", "z"})
            if (r.Below(6) != 0) o.Set(k, r.Below(8) == 0 ? json::Value::Str("1") : json::Value::Num(RandInt(r, -9, 9) * 0.25));
        return o;
    }
    default: {
        json::Value o = json::Value::Obj();
        o.Set("k", RandomJson(r, depth + 1));
        return o;
    }
    }
}
const char* kParamNames[] = {"name", "position", "speed", "mode", "count", "target", "flag", ""};
Param RandomParam(InputRandom& r) {
    Param p;
    p.name = kParamNames[r.Below(r.Below(20) == 0 ? 8 : 7)];
    p.type = (ParamType)r.Below(8);
    if (r.Below(2) == 0) p.description = Pick(r, {"What to make.", "Where \"it\" goes", "\t"});
    p.required = r.Below(3) == 0;
    if (r.Below(4) == 0) {
        p.options = {"fast", "slow"};
        if (r.Below(2) == 0) p.options.push_back("");
    }
    if (r.Below(3) == 0) p.defaultValue = RandomJson(r, 1);
    return p;
}
Command RandomCommand(InputRandom& r) {
    Command c;
    c.name = Pick(r, {"scene.create", "scene.create_object", "scene.create.object", "scene_create.object", "play.start",
                      "play.step", "Scene.x", "a..b", ".a", "a.", "noprefix", "asset.import", "asset.import2", "x.y",
                      "editor.select", "scene.delete"});
    c.summary = Pick(r, {"Make an object.", "Start Play.", ""});
    c.result = Pick(r, {"{id, name}", ""});
    if (r.Below(3) == 0) c.errors = {Pick(r, {"not_found", "refused", "invalid_params", "ambiguous"}), "failed"};
    c.flags = (unsigned)r.Below(64);
    c.undoName = "u";
    if (r.Below(12) != 0) c.handler = [](Call&) { return Result::Ok(json::Value::Obj().Set("ran", json::Value::Boolean(true))); };
    const uint32_t n = r.Below(5);
    for (uint32_t i = 0; i < n; ++i) c.params.push_back(RandomParam(r));
    return c;
}
std::string CommandText(const Command& c) {
    return AutomationCommandText(c, [](const json::Value& v) { return v.IsNull() ? std::string() : json::Write(v); });
}
json::Value RandomParams(InputRandom& r, const Command* c) {
    const uint32_t k = r.Below(12);
    if (k == 0) return json::Value();
    if (k == 1) return RandomJson(r, 1);
    json::Value o = json::Value::Obj();
    const uint32_t n = r.Below(5);
    for (uint32_t i = 0; i < n; ++i) {
        std::string key = c && !c->params.empty() && r.Below(5) != 0 ? c->params[r.Below((uint32_t)c->params.size())].name
                                                                       : Pick(r, {"extra", "name", "position"});
        json::Value v = RandomJson(r, 1);
        if (r.Below(8) == 0) o.object.emplace_back(key, v);   // a repeated key
        else o.Set(key, v);
    }
    return o;
}
std::string Hex(double d) { return HexBits(d); }

}  // namespace

int main() {
    InputRandom rnd(0xa0705eed);
    int bad = 0, n = 0, added = 0, ran = 0, refused = 0;
    for (int session = 0; session < 1500; ++session) {
        Registry reg;
        const uint64_t h = okay_debug_auto_new();
        const uint32_t count = rnd.Below(12);
        for (uint32_t i = 0; i < count; ++i) {
            const Command c = RandomCommand(rnd);
            const std::string t = CommandText(c);
            const bool a = reg.Add(c);
            if (a) ++added;
            ++n;
            if (!SameIntShown(a, okay_debug_auto_add(h, CBytes(t), t.size()), "add", session)) ++bad;
            if (rnd.Below(4) == 0) {
                const std::string al = Pick(rnd, {"scene.make", "play.begin", "x.z", "scene.create", "bad name"});
                const std::string tg = Pick(rnd, {"scene.create", "play.start", "scene.make", "x.y", "none.here"});
                ++n;
                if (!SameIntShown(reg.AddAlias(al, tg), okay_debug_auto_alias(h, CBytes(al), al.size(), CBytes(tg), tg.size()),
                                  "alias", session)) ++bad;
            }
        }
        for (const std::string prefix : {"", "scene.", "play", "x", "zzz"}) {
            std::string want;
            for (const Command* c : reg.List(prefix)) want += c->name + "\n";
            ++n;
            if (!SameTextShown(want, CBufferText([&](uint8_t* o, uint64_t room) {
                    return okay_debug_auto_list(h, CBytes(prefix), prefix.size(), o, room);
                }), "list", session)) ++bad;
        }
        for (const Command* c : reg.List()) {
            ++n;
            if (!SameTextShown(json::Write(Registry::Describe(*c)), CBufferText([&](uint8_t* o, uint64_t room) {
                    return okay_debug_auto_describe(h, CBytes(c->name), c->name.size(), o, room);
                }), "describe", session)) ++bad;
        }
        const std::vector<const Command*> all = reg.List();
        for (int k = 0; k < 20; ++k) {
            const Command* c = all.empty() || rnd.Below(6) == 0 ? nullptr : all[rnd.Below((uint32_t)all.size())];
            const std::string name = c ? c->name : Pick(rnd, {"scene.nothing", "play", "nothing", "scene.", ""});
            const json::Value params = RandomParams(rnd, c);
            const std::string pj = params.IsNull() ? std::string() : json::Write(params);
            if (c) {
                ++n;
                if (!SameTextShown(Registry::Validate(*c, params), CBufferText([&](uint8_t* o, uint64_t room) {
                        return okay_debug_auto_validate(h, CBytes(name), name.size(), CBytes(pj), pj.size(), o, room);
                    }), "validate", session)) ++bad;
            }
            TestHost host;
            host.editor = rnd.Below(2) == 0;
            host.scenePresent = rnd.Below(8) != 0;
            host.playing = rnd.Below(3) == 0;
            const Result r = reg.Run(host, name, params);
            std::string want = json::Write(r.ToJson());
            if (r.ok) {
                want.clear();   // it ran: the port answers "" (it would run)
                ++ran;
            } else if (r.error.code == code::Refused) {
                ++refused;
            }
            ++n;
            if (!SameTextShown(want, CBufferText([&](uint8_t* o, uint64_t room) {
                    return okay_debug_auto_run_check(h, CBytes(name), name.size(), CBytes(pj), pj.size(), host.editor,
                                                     host.scenePresent, host.playing, o, room);
                }), "run", session)) ++bad;
            // the Call readers on the same parameters (an object only, as Run hands them on)
            if (params.IsObject()) {
                Call call(host, params);
                const std::string key = c && !c->params.empty() ? c->params[rnd.Below((uint32_t)c->params.size())].name
                                                                 : Pick(rnd, {"name", "position"});
                float v[3];
                call.Vec(key.c_str(), v, 1.0f, 2.0f, 3.0f);
                const std::string want2 = call.Str(key.c_str(), "def") + "\x1f" + Hex(call.Num(key.c_str(), -1.5)) + "\x1f" +
                                          std::to_string(call.Int(key.c_str(), -7)) + "\x1f" +
                                          (call.Bool(key.c_str(), true) ? "1" : "0") + "\x1f" + HexBits(v[0]) + "\x1f" +
                                          HexBits(v[1]) + "\x1f" + HexBits(v[2]);
                ++n;
                if (!SameTextShown(want2, CBufferText([&](uint8_t* o, uint64_t room) {
                        return okay_debug_auto_call_get(CBytes(pj), pj.size(), CBytes(key), key.size(), o, room);
                    }), "call", session)) ++bad;
            }
        }
        okay_debug_auto_free(h);
    }
    ReportCount("registries", n, bad);
    std::printf("commands added: %d, runs that would go on: %d, refused: %d\n", added, ran, refused);

    // ---- numbers that are too large for a float (the engine keeps numbers as floats): a Number and each part of a
    // Vec3 must be finite as a float too, whichever form the Vec3 has; an Integer and an Any are not checked that way.
    // Around FLT_MAX (3.4028234664e38): a double up to half a step above it still rounds to FLT_MAX, the next one is
    // infinity as a float.
    bad = 0;
    n = 0;
    int tooLarge = 0, fits = 0;
    {
        Registry reg;
        const uint64_t h = okay_debug_auto_new();
        Command c;
        c.name = "scene.place";
        c.handler = [](Call&) { return Result::Ok(); };
        struct P { const char* name; ParamType type; };
        for (const P& d : {P{"speed", ParamType::Number}, P{"count", ParamType::Integer}, P{"position", ParamType::Vec3}, P{"extra", ParamType::Any}}) {
            Param q;
            q.name = d.name;
            q.type = d.type;
            c.params.push_back(q);
        }
        reg.Add(c);
        const std::string t = CommandText(c);
        okay_debug_auto_add(h, CBytes(t), t.size());
        const double values[] = {0.0, 1.5, -2.0, 1e-50, 3.4e38, 3.4028234664e38, 3.4028235e38, 3.4028235677973362e38, 3.4028235677973366e38,
                                 3.402823568e38, 3.5e38, -3.4028235677973362e38, -3.4028235677973366e38, -3.5e38, 1e39, -1e39, 1e308,
                                 1.7976931348623157e308, -1.7976931348623157e308};
        std::vector<json::Value> all;
        for (const double v : values) {
            const json::Value num = json::Value::Num(v);
            for (const char* key : {"speed", "count", "extra"}) all.push_back(json::Value::Obj().Set(key, num));
            for (int at = 0; at < 3; ++at) {
                json::Value o = json::Value::Obj(), a = json::Value::Arr();
                const char* keys[3] = {"x", "y", "z"};
                for (int i = 0; i < 3; ++i) {
                    o.Set(keys[i], i == at ? num : json::Value::Num(i + 1));
                    a.Push(i == at ? num : json::Value::Num(i + 1));
                }
                all.push_back(json::Value::Obj().Set("position", o));
                all.push_back(json::Value::Obj().Set("position", a));
                all.push_back(json::Value::Obj().Set("position", a).Set("speed", num));
            }
        }
        for (size_t i = 0; i < all.size(); ++i) {
            const json::Value& params = all[i];
            const std::string pj = json::Write(params);
            const std::string said = Registry::Validate(c, params);
            if (said.find("finite number") != std::string::npos) ++tooLarge;
            if (said.empty()) ++fits;
            ++n;
            if (!SameTextShown(said, CBufferText([&](uint8_t* o, uint64_t room) {
                    return okay_debug_auto_validate(h, CBytes(c.name), c.name.size(), CBytes(pj), pj.size(), o, room);
                }), "validate a large number", (int)i)) ++bad;
            TestHost host;
            const Result r = reg.Run(host, c.name, params);
            ++n;
            if (!SameTextShown(r.ok ? std::string() : json::Write(r.ToJson()), CBufferText([&](uint8_t* o, uint64_t room) {
                    return okay_debug_auto_run_check(h, CBytes(c.name), c.name.size(), CBytes(pj), pj.size(), host.editor, host.scenePresent,
                                                     host.playing, o, room);
                }), "run with a large number", (int)i)) ++bad;
            Call call(host, params);
            for (const char* key : {"speed", "position"}) {
                float v[3];
                call.Vec(key, v, 1.0f, 2.0f, 3.0f);
                const std::string want = call.Str(key, "def") + "\x1f" + Hex(call.Num(key, -1.5)) + "\x1f" + std::to_string(call.Int(key, -7)) + "\x1f" +
                                         (call.Bool(key, true) ? "1" : "0") + "\x1f" + HexBits(v[0]) + "\x1f" + HexBits(v[1]) + "\x1f" + HexBits(v[2]);
                const std::string k = key;
                ++n;
                if (!SameTextShown(want, CBufferText([&](uint8_t* o, uint64_t room) {
                        return okay_debug_auto_call_get(CBytes(pj), pj.size(), CBytes(k), k.size(), o, room);
                    }), "call with a large number", (int)i)) ++bad;
            }
        }
        okay_debug_auto_free(h);
    }
    ReportCount("large numbers", n, bad);
    std::printf("parameters that fit: %d, refused as not finite: %d\n", fits, tooLarge);

    // ---- jobs
    bad = 0;
    n = 0;
    for (int i = 0; i < 300; ++i) {
        JobInfo j;
        j.id = "job-" + std::to_string(i);
        j.command = Pick(rnd, {"build.game", "play.step", "bake \"x\""});
        const uint64_t h = okay_debug_auto_new();
        okay_debug_auto_job_new(h, CBytes(j.id), j.id.size(), CBytes(j.command), j.command.size());
        const uint32_t steps = rnd.Below(400);
        for (uint32_t s = 0; s < steps; ++s) {
            if (rnd.Below(2) == 0) {
                const double done = RandInt(rnd, 0, 100) * 0.5;
                const double outOf = rnd.Below(3) == 0 ? 0.0 : RandInt(rnd, 50, 60);
                const std::string what = Pick(rnd, {"", "compiling", "linking", "compiling"});
                j.Report(done, outOf, what);
                okay_debug_auto_job_report(h, done, outOf, CBytes(what), what.size());
            } else {
                const std::string line = Pick(rnd, {"", "step", "line \xc3\xa9"}) + std::to_string(s);
                j.Note(line);
                okay_debug_auto_job_note(h, CBytes(line), line.size());
            }
        }
        j.state = (JobInfo::State)rnd.Below(4);
        if (j.state == JobInfo::State::Done) j.result = Result::Ok(json::Value::Obj().Set("files", json::Value::Num(3)));
        else j.result = Result::Fail(code::Failed, "It broke.", rnd.Below(2) ? json::Value::Str("why") : json::Value());
        const std::string rj = json::Write(j.result.ToJson());
        okay_debug_auto_job_state(h, (int)j.state, CBytes(rj), rj.size());
        for (int w = 0; w < 2; ++w) {
            ++n;
            if (!SameTextShown(json::Write(j.ToJson(w != 0)), CBufferText([&](uint8_t* o, uint64_t room) {
                    return okay_debug_auto_job_json(h, w != 0, o, room);
                }), "job", i)) ++bad;
        }
        ++n;
        if (!SameIntShown((long long)j.changes, (long long)okay_debug_auto_job_changes(h), "changes", i)) ++bad;
        okay_debug_auto_free(h);
    }
    ReportCount("jobs", n, bad);

    if (TimingWanted()) {
        Registry reg;
        const uint64_t h = okay_debug_auto_new();
        Command c;
        c.name = "scene.create_object";
        c.handler = [](Call&) { return Result::Ok(); };
        for (const char* p : {"name", "position", "parent", "mode"}) {
            Param q;
            q.name = p;
            q.type = std::string(p) == "position" ? ParamType::Vec3 : ParamType::String;
            c.params.push_back(q);
        }
        reg.Add(c);
        const std::string t = CommandText(c);
        okay_debug_auto_add(h, CBytes(t), t.size());
        const std::string pj = "{\"name\":\"Crate\",\"position\":{\"x\":1,\"y\":2,\"z\":3},\"mode\":\"a\"}";
        json::Value params;
        json::Parse(pj, params);
        std::string room(4096, '\0');
        const double cs = BestSeconds([&] { for (int k = 0; k < 2000; ++k) (void)Registry::Validate(*reg.Find(c.name), params); });
        const double os = BestSeconds([&] {
            for (int k = 0; k < 2000; ++k)
                okay_debug_auto_validate(h, CBytes(c.name), c.name.size(), CBytes(pj), pj.size(), reinterpret_cast<uint8_t*>(&room[0]),
                                         room.size());
        });
        TimingLine("validate", cs, os, 2000, "call");
        okay_debug_auto_free(h);
    }
    std::printf("%s\n", DifferTotal() == 0 ? "identical" : "DIFFERENT");
    return DifferTotal() == 0 ? 0 : 1;
}
