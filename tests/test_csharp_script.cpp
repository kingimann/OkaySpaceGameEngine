// C# game scripts on our own interpreter (language "csharp", CSharpScriptVM): the C# a game script is
// written with parses, checks and runs against a real scene; what isn't supported yet is an error with a
// line and a column that says so; Inspector settings; coroutines; trigger events; the shipped example
// (examples/csharp); and the language's place in the engine (file extension, factory, starter script).
#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Scripting/CSharpScriptVM.hpp"
#include "okay/Scripting/StarterScripts.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include "ScriptIde.hpp"
#include "typed_script_test_kit.hpp"   // the Script Editor's model: New Script templates and file languages
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace okay;

static std::vector<std::string> g_errs, g_logs;
static const float kDt = 1.0f / 60.0f;

static std::vector<ScriptDiagnostic> Diags(const std::string& src) { CSharpScriptVM vm; return vm.ValidateAll(src); }
using typedtest::Has;
using typedtest::Count;
using typedtest::Dump;
static bool Clean(const std::string& src) {
    auto d = Diags(src);
    if (Count(d, 0) != 0) { Dump(d); return false; }
    return true;
}
// One error that contains `text`, at line:col.
static bool ErrorAt(const std::string& src, const std::string& text, int line, int col = -1) {
    auto d = Diags(src);
    if (Has(d, 0, text, line, col)) return true;
    std::printf("    wanted error '%s' at %d:%d, got:\n", text.c_str(), line, col);
    Dump(d);
    return false;
}
static std::string Mono(const std::string& body) {
    return "using UnityEngine;\nusing System.Collections;\nusing System.Collections.Generic;\n\npublic class T : MonoBehaviour\n{\n" + body + "\n}\n";
}
static bool ErrHas(const std::string& s) { return typedtest::AnyHas(g_errs, s); }
static bool LogHas(const std::string& s) { return typedtest::AnyHas(g_logs, s); }
static std::string ReadFile(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

struct World : typedtest::World {
    GameObject* go;
    explicit World(const std::string& src, const char* language = CSharpScriptVM::kLanguage) : typedtest::World(src, language), go(player) {}
    NextScriptVM* Vm() { return static_cast<NextScriptVM*>(sc->VM()); }
};

// ---- the language's place in the engine ----
static void Registry() {
    auto langs = AvailableScriptLanguages();
    CHECK(std::find(langs.begin(), langs.end(), "csharp") != langs.end());
    CHECK(std::string(ScriptLanguageForExtension(".cs")) == "csharp");
    CHECK(std::string(ScriptLanguageForExtension("CS")) == "csharp");
    auto vm = CreateScriptVM("csharp");
    CHECK(vm && std::string(vm->Language()) == "csharp");
    auto old = CreateScriptVM("cs");   // old scenes named the removed Mono backend "cs": they run here now
    CHECK(old && std::string(old->Language()) == "csharp");
    CHECK(RemovedScriptLanguageMessage("csharp").empty());
    CHECK(RemovedScriptLanguageMessage("cs").empty());
    // the starter script a New C# Script begins with compiles clean and runs
    CHECK(Clean(StarterScriptSource("csharp")));
    World w(StarterScriptSource("csharp"));
    CHECK(w.loaded);
    w.Frames(2);
    CHECK_NEAR(w.F("speed"), 1.0f, 1e-6f);
}

// ---- C# that game scripts are written with ----
static void Language() {
    {   // using lines, a namespace, MonoBehaviour, private / protected / [SerializeField] fields, double, var, casts
        const std::string src =
            "using UnityEngine;\n"
            "using System.Collections.Generic;\n"
            "namespace Game.Scripts\n"
            "{\n"
            "    public class Mover : MonoBehaviour\n"
            "    {\n"
            "        public float speed = 2.5f;\n"
            "        [SerializeField] private int lives = 3;\n"
            "        protected double scale = 2.0d;\n"
            "        internal string title = @\"say \"\"hi\"\"\";\n"
            "        private readonly int max = 10;\n"
            "        public int Count { get; set; } = 4;\n"
            "        public int Kills { get; private set; }\n"
            "        public float Doubled => speed * 2;\n"
            "        private int hp = 5;\n"
            "        public int Hp { get { return hp; } set { hp = Mathf.Clamp(value, 0, max) > 0 ? value : 0; } }\n"
            "        public string result;\n"
            "        #region helpers\n"
            "        static int Twice(int x) => x * 2;\n"
            "        void Bump() => Kills++;\n"
            "        #endregion\n"
            "        void Start()\n"
            "        {\n"
            "            var list = new List<int> { 1, 2, 3 };\n"
            "            var d = new Dictionary<string, int>();\n"
            "            int sum = 0;\n"
            "            foreach (var x in list) sum += x;\n"
            "            for (int i = 0; i < 3; i++) { if (i == 1) continue; sum += i; }\n"
            "            d[\"a\"] = sum;\n"
            "            switch (lives) { case 3: sum += 100; break; default: break; }\n"
            "            Bump(); Bump();\n"
            "            Hp = 7;\n"
            "            Hp += 1;\n"
            "            Count += Twice(1);\n"
            "            int whole = (int)(speed * scale);\n"
            "            result = $\"{sum} {d[\"a\"]} {Kills} {Hp} {Count} {whole} {Doubled:F1} {title} {max}\";\n"
            "            print(result);\n"
            "        }\n"
            "    }\n"
            "}\n";
        CHECK(Clean(src));
        World w(src);
        CHECK(w.loaded);
        w.Frames(1);
        // sum: 6 + (0 + 2) = 8 when d["a"] is set, then + 100 = 108
        CHECK(w.S("result") == "108 8 2 8 6 5 5.0 say \"hi\" 10");
        CHECK(LogHas("108 8 2 8 6 5 5.0"));
    }
    {   // classes inside the script class, constructors, lambdas and LINQ-style calls, null checks, enums
        const std::string src = Mono(
            "    public enum Mode { Idle, Run }\n"
            "    [System.Serializable]\n"
            "    public class Item\n"
            "    {\n"
            "        public string name;\n"
            "        public int count;\n"
            "        public Item(string n, int c) { name = n; count = c; }\n"
            "        public int Twice => count * 2;\n"
            "    }\n"
            "    public Mode mode = Mode.Run;\n"
            "    public string text;\n"
            "    public bool found;\n"
            "    void Start()\n"
            "    {\n"
            "        var items = new List<Item>();\n"
            "        items.Add(new Item(\"gem\", 2));\n"
            "        items.Add(new Item(\"key\", 5));\n"
            "        Item big = items.Find(i => i.count > 3);\n"
            "        Item none = items.Find(i => i.count > 99);\n"
            "        found = none == null;\n"
            "        text = big.name + \" \" + big.Twice + \" \" + mode;\n"
            "    }\n");
        World w(src);
        CHECK(w.loaded);
        w.Frames(1);
        CHECK(w.S("text") == "key 10 Run");
        CHECK(w.B("found"));
    }
    {   // the C# engine names: Random, KeyCode, GameObject.SetActive / CompareTag, Mathf.Deg2Rad, GetComponent<T>
        const std::string src = Mono(
            "    public int roll;\n"
            "    public float angle;\n"
            "    public bool tagged, pressed, active;\n"
            "    void Start()\n"
            "    {\n"
            "        roll = Random.Range(1, 7);\n"
            "        float r = Random.Range(0f, 1f) + Random.value;\n"
            "        angle = 180 * Mathf.Deg2Rad;\n"
            "        gameObject.tag = \"Player\";\n"
            "        tagged = gameObject.CompareTag(\"Player\");\n"
            "        pressed = Input.GetKey(KeyCode.Space) || Input.GetKeyDown(KeyCode.W) || Input.GetKeyUp(KeyCode.LeftShift) || r > 9;\n"
            "        Rigidbody body = GetComponent<Rigidbody>();\n"
            "        active = gameObject.activeSelf && body == null;\n"
            "    }\n");
        World w(src);
        CHECK(w.loaded);
        w.Frames(1);
        CHECK(w.F("roll") >= 1.0f && w.F("roll") <= 6.0f);
        CHECK_NEAR(w.F("angle"), 3.14159265f, 1e-4f);
        CHECK(w.B("tagged"));
        CHECK(!w.B("pressed"));
        CHECK(w.B("active"));
    }
    {   // KeyCode names map to the engine's key names
        CHECK(CSharpScriptVM::KeyName("Space") == "space");
        CHECK(CSharpScriptVM::KeyName("W") == "w");
        CHECK(CSharpScriptVM::KeyName("Alpha1") == "1");
        CHECK(CSharpScriptVM::KeyName("LeftShift") == "lshift");
        CHECK(CSharpScriptVM::KeyName("UpArrow") == "up");
        CHECK(CSharpScriptVM::KeyName("F5") == "f5");
        CHECK(CSharpScriptVM::KeyName("Keypad7") == "kp7");
        CHECK(CSharpScriptVM::KeyName("Return") == "enter");
        CHECK(CSharpScriptVM::KeyName("Nope").empty());
        for (const std::string& k : CSharpScriptVM::KeyCodes()) CHECK(Input::IsKnownKeyName(CSharpScriptVM::KeyName(k)));
    }
    {   // the script moves its object with transform.position and Time.deltaTime; SetActive switches it off
        World w(Mono(
            "    public float speed = 3f;\n"
            "    public int frames;\n"
            "    void Update()\n"
            "    {\n"
            "        transform.position += Vector3.right * speed * Time.deltaTime;\n"
            "        frames++;\n"
            "        if (frames == 30) gameObject.SetActive(false);\n"
            "    }\n"));
        CHECK(w.loaded);
        w.Frames(60);
        CHECK_NEAR(w.go->transform->Position().x, 3.0f * 30 * kDt, 1e-3f);
        CHECK(!w.go->active);
    }
}

// ---- what isn't supported yet says so, with line and column ----
static void Errors() {
    CHECK(ErrorAt(Mono("    void Start() { try { } catch { } }"), "C# feature 'try / catch / finally' isn't supported yet", 7, 20));
    CHECK(ErrorAt(Mono("    void Start() { throw null; }"), "C# feature 'throw'", 7, 20));
    CHECK(ErrorAt(Mono("    Quaternion q;"), "C# type 'Quaternion' isn't supported yet", 7, 5));
    CHECK(ErrorAt(Mono("    long big;"), "C# type 'long' isn't supported yet: use int", 7, 5));
    CHECK(ErrorAt(Mono("    string c = 'a';"), "C# feature 'char' isn't supported yet", 7, 16));
    CHECK(ErrorAt("#if UNITY_EDITOR\n" + Mono(""), "C# feature '#if' isn't supported yet", 1, 1));
    CHECK(ErrorAt(Mono("    public override void Start() { }"), "C# feature 'override' isn't supported yet", 7, 12));
    CHECK(ErrorAt(Mono("    void Start() { object o = null; bool b = o is string; }"), "C# type 'object' isn't supported yet", 7, 20));
    CHECK(ErrorAt(Mono("    void Start() { int x = 1; bool b = x is int; }"), "C# feature 'is'", 7, 42));
    CHECK(ErrorAt(Mono("    void Start() { Input.GetMouseButton(0); bool b = Input.GetKey(KeyCode.Mouse0); }"), "KeyCode.Mouse0 is a mouse button", 7, 75));
    CHECK(ErrorAt(Mono("    void Start() { bool b = Input.GetKey(KeyCode.Spase); }"), "Did you mean 'Space'?", 7));
    CHECK(ErrorAt(Mono("    void Start() { Instantiate(gameObject); }"), "'Instantiate' isn't available to C# scripts yet", 7, 20));
    CHECK(ErrorAt(Mono("    void Start() { Destroy(gameObject, 2f); }"), "C# feature 'Destroy(object, delay)'", 7, 20));
    CHECK(ErrorAt(Mono("    void Start() { yield return null; }"), "yield only works in a coroutine", 7, 20));
    CHECK(ErrorAt(Mono("    IEnumerator Go() { yield return null; return; }\n    void Start() { StartCoroutine(Go()); }"), "A coroutine can't use return", 7, 43));
    CHECK(ErrorAt(Mono("    IEnumerator Go() { yield return null; }\n    void Start() { Go(); }"), "doesn't run the coroutine: write StartCoroutine(Go())", 8, 20));
    CHECK(ErrorAt(Mono("    IEnumerator Go() { int x = 1; }"), "has no yield, so it isn't a coroutine", 7, 17));
    CHECK(ErrorAt(Mono("    void Start() { StartCoroutine(\"Nope\"); }"), "There's no coroutine called \"Nope\"", 7, 35));
    CHECK(ErrorAt(Mono("    void Foo<TT>() { }"), "C# feature 'generic methods'", 7, 13));
    CHECK(ErrorAt(Mono("    [Foo] public int x;"), "C# attribute [Foo] isn't supported yet", 7, 6));
    CHECK(ErrorAt(Mono("    void OnTriggerEnter(int other) { }"), "OnTriggerEnter() gets the other object", 7, 29));
    CHECK(ErrorAt(Mono("    readonly int r = 1;\n    void Start() { r = 2; }"), "'r' is readonly", 8, 20));
    CHECK(ErrorAt(Mono("    public int P { get; }\n    void Start() { P = 2; }"), "'P' is a property without set", 8, 20));
    CHECK(ErrorAt(Mono("    public int P => 1;\n    void Start() { P = 2; }"), "'P' has no set, so it can only be read", 8, 20));
    CHECK(ErrorAt(Mono("    int h; public int P { get { return h; } set { h = value; } }\n    void Start() { P++; }"),
                  "C# feature '++ on a property with code' isn't supported yet: write P += 1", 8, 21));
    CHECK(ErrorAt("using UnityEngine;\npublic class A : MonoBehaviour, IPointerClickHandler { }\n", "C# feature 'interfaces'", 2, 31));
    CHECK(ErrorAt("using UnityEngine;\npublic class A : ScriptableObject { }\n", "C# feature 'inheriting from ScriptableObject'", 2, 18));
    CHECK(ErrorAt("using UnityEngine;\npublic class A : MonoBehaviour { async void Start() { } }\n", "C# feature 'async'", 2, 34));
    {   // `using` of a namespace the engine doesn't have is a warning, not an error; a private set from outside is an error
        auto d = Diags("using UnityEngine.AI;\n" + Mono(""));
        CHECK(Has(d, 1, "Namespace 'UnityEngine.AI' isn't known here", 1, 7));
        CHECK(Count(d, 0) == 0);
        CHECK(ErrorAt(Mono("    class Box { public int N { get; private set; } }\n    void Start() { var b = new Box(); b.N = 3; }"),
                      "'N' has a private set: only Box can change it", 8, 41));
    }
    {   // several errors at once, each with its own line
        auto d = Diags(Mono("    Quaternion a;\n    Vector2 b;\n    void Start() { lock (this) { } }"));
        CHECK(Has(d, 0, "Quaternion", 7));
        CHECK(Has(d, 0, "Vector2", 8));
        CHECK(Has(d, 0, "C# feature 'lock'", 9));
    }
    {   // a runtime error names the line, and the script keeps running next frame
        g_errs.clear();
        World w(Mono("    public int n;\n    void Update() { n++; int[] a = new int[2]; if (n == 2) a[5] = 1; }"));
        CHECK(w.loaded);
        w.Frames(4);
        CHECK_NEAR(w.F("n"), 4.0f, 1e-6f);
        CHECK(ErrHas("line 8"));
        CHECK(w.Vm()->ErrorCount() == 1);
    }
}

// ---- Inspector settings ----
static void Settings() {
    const std::string src = Mono(
        "    [Header(\"Movement\")]\n"
        "    [Range(0, 10)] public float speed = 2.5f;\n"
        "    [Tooltip(\"How many\")] [SerializeField] private int lives = 3;\n"
        "    public string title = \"Hero\";\n"
        "    public bool flying;\n"
        "    public Vector3 offset = new Vector3(1, 2, 3);\n"
        "    [HideInInspector] public int hidden = 1;\n"
        "    private float secret = 9;\n"
        "    public int Score { get; set; }\n"
        "    public const int Max = 3;\n"
        "    public GameObject target;\n"
        "    void Update() { secret += lives + hidden; }\n");
    auto s = CSharpScriptVM::Settings(src);
    std::vector<std::string> names;
    for (auto& x : s) names.push_back(x.name);
    CHECK((names == std::vector<std::string>{"speed", "lives", "title", "flying", "offset", "target"}));
    if (s.size() == 6) {
        CHECK(s[0].type == "float" && s[0].defaultText == "2.5" && s[0].header == "Movement" && s[0].hasRange && s[0].rangeMax == 10.0f);
        CHECK(s[1].type == "int" && s[1].defaultText == "3" && s[1].tooltip == "How many");
        CHECK(s[2].defaultText == "\"Hero\"");
        CHECK(s[3].defaultText == "false");
        CHECK(s[4].type == "Vector3" && s[4].defaultText == "new Vector3(1, 2, 3)");
        CHECK(s[5].type == "GameObject");
    }
    // the Inspector's values (the component's field overrides) replace the starting values, private serialized ones too
    World w(src);
    CHECK(w.loaded);
    w.sc->fields["speed"] = "7";
    w.sc->fields["lives"] = "5";
    w.sc->fields["offset"] = "new Vector3(4, 5, 6)";
    w.sc->ApplyFieldOverrides();
    CHECK_NEAR(w.F("speed"), 7.0f, 1e-6f);
    CHECK_NEAR(w.F("lives"), 5.0f, 1e-6f);
    CHECK_NEAR(w.sc->VM()->GetGlobal("offset").AsVec3().y, 5.0f, 1e-6f);
    // a script that doesn't compile has no settings (the Inspector shows its error instead)
    CHECK(CSharpScriptVM::Settings("public class A : MonoBehaviour { Quaternion q; }").empty());
}

// ---- coroutines ----
static void Coroutines() {
    {   // yield return null waits a frame; WaitForSeconds waits game time; yield break ends; StartCoroutine("Name")
        World w(Mono(
            "    public int ticks, after, phase;\n"
            "    IEnumerator Count()\n"
            "    {\n"
            "        for (int i = 0; i < 3; i++) { ticks++; yield return null; }\n"
            "        phase = 1;\n"
            "        yield return new WaitForSeconds(0.5f);\n"
            "        phase = 2;\n"
            "        yield break;\n"
            "        phase = 99;\n"
            "    }\n"
            "    IEnumerator Later() { yield return new WaitForSeconds(1f); after = 1; }\n"
            "    void Start() { StartCoroutine(Count()); StartCoroutine(\"Later\"); }\n"));
        CHECK(w.loaded);
        CHECK_NEAR(w.F("ticks"), 1.0f, 1e-6f);   // runs at once up to its first yield
        w.Frames(1);
        CHECK_NEAR(w.F("ticks"), 1.0f, 1e-6f);   // a yield waits for the next frame
        w.Frames(2);
        CHECK_NEAR(w.F("ticks"), 3.0f, 1e-6f);
        w.Frames(1);
        CHECK_NEAR(w.F("phase"), 1.0f, 1e-6f);
        w.Frames(20);
        CHECK_NEAR(w.F("phase"), 1.0f, 1e-6f);   // 20 frames are a third of a second
        w.Frames(15);
        CHECK_NEAR(w.F("phase"), 2.0f, 1e-6f);
        CHECK_NEAR(w.F("after"), 0.0f, 1e-6f);
        w.Frames(30);
        CHECK_NEAR(w.F("after"), 1.0f, 1e-6f);
        CHECK(w.Vm()->RunningCoroutines() == 0);
    }
    {   // IEnumerator Start(), WaitUntil with a lambda, waiting for another coroutine, foreach and while with break / continue
        World w(Mono(
            "    public bool go;\n"
            "    public string log = \"\";\n"
            "    IEnumerator Inner() { log += \"i\"; yield return null; log += \"j\"; }\n"
            "    IEnumerator Start()\n"
            "    {\n"
            "        log += \"s\";\n"
            "        yield return new WaitUntil(() => go);\n"
            "        log += \"u\";\n"
            "        yield return StartCoroutine(Inner());\n"
            "        log += \"k\";\n"
            "        foreach (var n in new List<int> { 1, 2, 3, 4 })\n"
            "        {\n"
            "            if (n == 2) continue;\n"
            "            if (n == 4) break;\n"
            "            log += n;\n"
            "            yield return null;\n"
            "        }\n"
            "        int w = 0;\n"
            "        while (true) { w++; if (w > 2) break; yield return null; }\n"
            "        log += \"e\" + w;\n"
            "    }\n"));
        CHECK(w.loaded);
        w.Frames(5);
        CHECK(w.S("log") == "s");
        w.sc->VM()->SetGlobal("go", vs::VsValue(true));
        w.Frames(1);
        CHECK(w.S("log") == "sui");
        w.Frames(20);
        CHECK(w.S("log") == "suijk13e3");
        CHECK(w.Vm()->RunningCoroutines() == 0);
    }
    {   // StopCoroutine, StopAllCoroutines, a Coroutine variable; switching the object off stops them
        World w(Mono(
            "    public int a, b;\n"
            "    Coroutine first;\n"
            "    IEnumerator CountA() { while (true) { a++; yield return null; } }\n"
            "    IEnumerator CountB() { while (true) { b++; yield return new WaitForFixedUpdate(); } }\n"
            "    void Start() { first = StartCoroutine(CountA()); StartCoroutine(CountB()); }\n"
            "    public void StopA() { StopCoroutine(first); }\n"
            "    public void StopAll() { StopAllCoroutines(); }\n"));
        CHECK(w.loaded);
        w.Frames(10);
        CHECK(w.F("a") >= 9.0f && w.F("b") >= 5.0f);
        CHECK(w.Vm()->RunningCoroutines() == 2);
        w.sc->VM()->CallEvent("StopA");
        const float a = w.F("a");
        w.Frames(5);
        CHECK_NEAR(w.F("a"), a, 1e-6f);
        CHECK(w.Vm()->RunningCoroutines() == 1);
        w.sc->VM()->CallEvent("StopAll");
        CHECK(w.Vm()->RunningCoroutines() == 0);
    }
    {   // an error inside a coroutine stops it and names the line; the rest of the script goes on
        g_errs.clear();
        World w(Mono(
            "    public int n;\n"
            "    IEnumerator Bad() { yield return null; GameObject g = null; g.name = \"x\"; }\n"
            "    void Start() { StartCoroutine(Bad()); }\n"
            "    void Update() { n++; }\n"));
        CHECK(w.loaded);
        w.Frames(3);
        CHECK(ErrHas("coroutine Bad() line 8"));
        CHECK_NEAR(w.F("n"), 3.0f, 1e-6f);
        CHECK(w.Vm()->RunningCoroutines() == 0);
    }
}

// ---- engine events: OnTriggerEnter(Collider other) and the others ----
static void Events() {
    World w(Mono(
        "    public string seen = \"\";\n"
        "    public int hits;\n"
        "    void OnTriggerEnter(Collider other) { seen = other.gameObject.name + \":\" + other.CompareTag(\"Coin\"); }\n"
        "    void OnTriggerExit(Collider other) { seen += \" left \" + other.name; }\n"
        "    void OnCollisionEnter2D(Collision2D c) { hits++; }\n"
        "    void OnTriggerStay() { hits += 10; }\n"));
    CHECK(w.loaded);
    GameObject* coin = w.scene.CreateGameObject("Coin1");
    coin->tag = "Coin";
    const vs::VsValue other = vs::VsValue::Object(coin->InstanceId());
    w.sc->VM()->CallEventWith("on_trigger_enter", other);
    CHECK(w.S("seen") == "Coin1:True");
    w.sc->VM()->CallEventWith("on_trigger_exit", other);
    CHECK(w.S("seen") == "Coin1:True left Coin1");
    w.sc->VM()->CallEventWith("on_collision_enter", other);   // only a 2D handler: it gets the 3D event's name too
    w.sc->VM()->CallEventWith("on_trigger_stay", other);
    CHECK_NEAR(w.F("hits"), 11.0f, 1e-6f);
}

// ---- the shipped example (examples/csharp), as the release carries it ----
static void Example() {
    const std::string dir = std::string(OKAY_SOURCE_DIR) + "/examples/csharp/";
    for (const char* f : {"Spinner.cs", "PlayerMover.cs", "Pulser.cs"}) {
        const std::string src = ReadFile(dir + f);
        CHECK(!src.empty());
        auto d = Diags(src);
        if (Count(d, 0) || Count(d, 1)) { std::printf("    %s:\n", f); Dump(d); }
        CHECK(Count(d, 0) == 0 && Count(d, 1) == 0);
    }
    auto settings = CSharpScriptVM::Settings(ReadFile(dir + "Spinner.cs"));
    CHECK(settings.size() == 3);
    if (settings.size() == 3)
        CHECK(settings[0].name == "degreesPerSecond" && settings[0].header == "Turning" && settings[0].hasRange &&
              settings[1].name == "bobHeight" && settings[2].name == "bobSpeed");
    // the scene: open it, play two seconds; the spinner turns and bobs, the pulser grows and logs
    Scene s("example");
    std::string err;
    CHECK(SceneSerializer::LoadFromFile(s, dir + "csharp_scripts.okayscene", &err));
    GameObject* spinner = s.Find("Spinner");
    GameObject* pulser = s.Find("Pulser");
    GameObject* player = s.Find("Player");
    CHECK(spinner && pulser && player);
    if (!spinner || !pulser || !player) return;
    for (auto* go : {spinner, pulser, player}) {
        auto* sc = go->GetComponent<ScriptComponent>();
        CHECK(sc && sc->Language() == "csharp" && sc->VM());
    }
    g_errs.clear();
    g_logs.clear();
    s.Start();
    const Vec3 spin0 = spinner->transform->Rotation().ToEuler();
    const float y0 = spinner->transform->Position().y;
    for (int i = 0; i < 30; ++i) s.Update(kDt);   // half a second: about 45 degrees
    const Vec3 spin1 = spinner->transform->Rotation().ToEuler();
    CHECK(std::fabs(spin1.y - spin0.y) > 30.0f && std::fabs(spin1.y - spin0.y) < 60.0f);
    CHECK(std::fabs(spinner->transform->Position().y - y0) > 0.1f);   // it bobs
    for (int i = 0; i < 130; ++i) s.Update(kDt);   // past two seconds: the pulser's third step
    CHECK(LogHas("Spinner starts spinning at 90 degrees a second"));
    CHECK(LogHas("Pulser step 0: small (1.0), 1 times so far"));
    CHECK(LogHas("Pulser step 1: middle (1.5)"));
    CHECK(LogHas("Pulser step 2: big (2.0)"));
    CHECK(g_errs.empty());
    for (auto& e : g_errs) std::printf("    %s\n", e.c_str());
    // a scene with a C# script saves and loads again
    const std::string text = SceneSerializer::Serialize(s);
    CHECK(text.find("script \"csharp\"") != std::string::npos);
    Scene back("back");
    CHECK(SceneSerializer::Deserialize(back, text));
    GameObject* again = back.Find("Pulser");
    CHECK(again && again->GetComponent<ScriptComponent>() && again->GetComponent<ScriptComponent>()->VM());
}

// ---- the Script Editor's language data ----
static void EditorData() {
    auto names = CSharpScriptVM::CompletionNames();
    for (const char* n : {"StartCoroutine", "WaitForSeconds", "MonoBehaviour", "Debug", "Random", "foreach", "yield", "OnTriggerEnter"})
        CHECK(std::find(names.begin(), names.end(), n) != names.end());
    CHECK(CSharpScriptVM::CompletionDoc("Random.Range").find("int Random.Range(int min, int max)") != std::string::npos);
    CHECK(CSharpScriptVM::CompletionDoc("WaitForSeconds").find("yield return new WaitForSeconds") != std::string::npos);
    CHECK(CSharpScriptVM::CompletionDoc("KeyCode.Space").find("\"space\"") != std::string::npos);
    auto members = CSharpScriptVM::CompletionMembers("transform");
    CHECK(std::find(members.begin(), members.end(), "position") != members.end());
    members = CSharpScriptVM::CompletionMembers("KeyCode");
    CHECK(std::find(members.begin(), members.end(), "Space") != members.end());
    members = CSharpScriptVM::CompletionMembers("other");
    CHECK(std::find(members.begin(), members.end(), "CompareTag") != members.end());
    const auto& kw = CSharpScriptVM::Keywords();
    CHECK(std::find(kw.begin(), kw.end(), "foreach") != kw.end());
}

// ---- the Script Editor's New Script templates for C# compile and run in the engine ----
static void NewScriptTemplates() {
    const auto ts = scriptide::TemplatesFor("csharp");
    CHECK(ts.size() == 5);
    for (const auto& t : ts) {
        const std::string src = scriptide::FillTemplate(t.body, "Door");
        auto d = Diags(src);
        if (Count(d, 0) || Count(d, 1)) { std::printf("    template %s:\n", t.id.c_str()); Dump(d); }
        CHECK(Count(d, 0) == 0 && Count(d, 1) == 0);
        World w(src);
        CHECK(w.loaded);
        w.Frames(3);
    }
    CHECK(Clean(scriptide::StarterScriptNamed("csharp", "My Door")));
    CHECK(scriptide::LanguageForPath("Assets/Scripts/Door.cs") == std::string(ScriptLanguageForExtension(".cs")));
    // the C# snippets of Insert > Snippets compile inside a MonoBehaviour (the ones that are members) or a method (the rest)
    for (const auto& sn : scriptide::BuiltinSnippets()) {
        if (sn.language != "csharp") continue;
        const bool member = sn.body.find("void ") != std::string::npos || sn.body.find("public ") != std::string::npos ||
                            sn.body.find("IEnumerator") != std::string::npos;
        const std::string src = member ? Mono("    List<int> items = new List<int>();\n" + sn.body)
                                       : Mono("    List<int> items = new List<int>();\n    void Use()\n    {\n" + sn.body + "\n    }\n    void Start() { Use(); }");
        auto d = Diags(src);
        if (Count(d, 0)) { std::printf("    snippet %s:\n", sn.title.c_str()); Dump(d); }
        CHECK(Count(d, 0) == 0);
    }
}

// ---- hostile input: never crashes, always ends ----
static void Fuzz() {
    const std::string base = ReadFile(std::string(OKAY_SOURCE_DIR) + "/examples/csharp/Pulser.cs");
    Random rng(12345);
    int n = 0;
    for (int i = 0; i < 200 && !base.empty(); ++i) {
        std::string s = base;
        for (int k = 0; k < 4; ++k) {
            const std::size_t at = (std::size_t)rng.Range(0, (int)s.size());
            const char* junk[] = {"{", "}", "yield", ";", "(", "\"", "'", "#if", "=>", "get;", "@\"", "<", "IEnumerator", "[", "]"};
            s.insert(at, junk[rng.Range(0, 15)]);
        }
        auto d = Diags(s);
        if (Count(d, 0) == 0) {
            World w(s);
            w.Frames(3);
        }
        ++n;
    }
    CHECK(n == 200);
}


// ---- the C# language (ECMA-334): classes and inheritance, interfaces, structs, static classes, generics ----
// Each script keeps its results in public fields; the test plays a frame and reads them.
static std::string Lang(const std::string& classes, const std::string& start, const std::string& fields) {
    return classes + "\n" + Mono(fields + "\n    void Start()\n    {\n" + start + "\n    }\n");
}
static bool RunsTo(const std::string& src, const char* field, const std::string& want) {
    if (!Clean(src)) return false;
    World w(src);
    if (!w.loaded) return false;
    w.Frames(1);
    const std::string got = w.S(field);
    if (got != want) { std::printf("    %s = '%s', wanted '%s'\n", field, got.c_str(), want.c_str()); return false; }
    return true;
}

static void Inheritance() {
    const std::string shapes =
        "public interface INamed { string Label { get; } }\n"
        "public abstract class Shape : INamed\n"
        "{\n"
        "    protected int sides;\n"
        "    public Shape(int s) { sides = s; }\n"
        "    public abstract float Area();\n"
        "    public virtual string Describe() => Label + \" with \" + sides + \" sides\";\n"
        "    public string Label { get { return GetType().Name; } }\n"
        "}\n"
        "public class Square : Shape\n"
        "{\n"
        "    public float size;\n"
        "    public Square(float s) : base(4) { size = s; }\n"
        "    public override float Area() => size * size;\n"
        "}\n"
        "public class Triangle : Shape\n"
        "{\n"
        "    float b, h;\n"
        "    public Triangle(float b, float h) : base(3) { this.b = b; this.h = h; }\n"
        "    public override float Area() => b * h / 2;\n"
        "    public override string Describe() => \"pointy \" + base.Describe();\n"
        "}\n";
    // virtual calls through the base type, base calls, protected fields, an interface property, GetType().Name
    CHECK(RunsTo(Lang(shapes,
        "        var all = new List<Shape> { new Square(2), new Triangle(4, 3) };\n"
        "        float total = 0;\n"
        "        foreach (Shape s in all) total += s.Area();\n"
        "        INamed n = all[1];\n"
        "        result = total + \"|\" + all[0].Describe() + \"|\" + all[1].Describe() + \"|\" + n.Label;\n",
        "    public string result;"), "result", "10|Square with 4 sides|pointy Triangle with 3 sides|Triangle"));
    // is / as / casts, is with a new variable, is null
    CHECK(RunsTo(Lang(shapes,
        "        Shape s = new Triangle(1, 1);\n"
        "        Square q = s as Square;\n"
        "        string a = q == null ? \"not square\" : \"square\";\n"
        "        if (s is Triangle t) a += \" tri \" + t.Area();\n"
        "        Shape none = null;\n"
        "        if (none is null) a += \" none\";\n"
        "        if (s is not Square) a += \" notsq\";\n"
        "        Triangle back = (Triangle)s;\n"
        "        a += \" \" + (back == s);\n"
        "        result = a;\n",
        "    public string result;"), "result", "not square tri 0.5 none notsq True"));
    // a wrong cast is an InvalidCastException that a catch gets
    CHECK(RunsTo(Lang(shapes,
        "        Shape s = new Triangle(1, 1);\n"
        "        try { Square q = (Square)s; result = \"no\"; }\n"
        "        catch (InvalidCastException e) { result = \"caught: \" + e.Message; }\n",
        "    public string result;"), "result", "caught: Can't turn this Triangle into Square"));
    // errors: making an abstract class, a missing override, override of nothing, a sealed base
    CHECK(ErrorAt(Lang(shapes, "        var s = new Shape(3);\n", ""), "Shape is abstract", 31, 17));
    CHECK(ErrorAt("public abstract class A { public abstract int F(); }\npublic class B : A { }\n" + Mono("void Start() { }"),
                  "B must override the abstract A.F()", 2, 14));
    CHECK(ErrorAt("public class A { }\npublic class B : A { public override int F() => 1; }\n" + Mono("void Start() { }"),
                  "F() overrides nothing", 2, 42));
    CHECK(ErrorAt("public sealed class A { }\npublic class B : A { }\n" + Mono("void Start() { }"), "A is sealed", 2, 18));
    CHECK(ErrorAt("public class A { int secret; }\npublic class B : A { public int F() => secret; }\n" + Mono("void Start() { }"),
                  "'secret' is private to A", 2, 40));
    CHECK(ErrorAt("public interface I { void Go(); }\npublic class C : I { }\n" + Mono("void Start() { }"),
                  "C must have a public Go() to implement I", 2, 14));
}

static void Structs() {
    // a struct is copied when it is stored; a class is shared
    CHECK(RunsTo(Lang(
        "public struct Point { public int x, y; public Point(int x, int y) { this.x = x; this.y = y; } public int Sum() => x + y; }\n"
        "public class Box { public int x; }\n",
        "        Point a = new Point(1, 2);\n"
        "        Point b = a;\n"
        "        b.x = 10;\n"
        "        Box c = new Box(); Box d = c; d.x = 10;\n"
        "        Point[] ps = new Point[2];\n"
        "        ps[1].y = 5;\n"
        "        Point z = default;\n"
        "        result = a.x + \" \" + b.x + \" \" + c.x + \" \" + ps[0].y + ps[1].y + \" \" + a.Sum() + \" \" + z.x;\n",
        "    public string result;"), "result", "1 10 10 05 3 0"));
    CHECK(ErrorAt("public struct P { public int x = 3; }\n" + Mono("void Start() { }"), "A struct's field can't have a starting value", 1, 34));
}

static void StaticClasses() {
    CHECK(RunsTo(Lang(
        "public static class Score\n"
        "{\n"
        "    public const int Bonus = 5;\n"
        "    static int total;\n"
        "    public static void Add(int n) { total += n * 2; }\n"
        "    public static int Total => total + Bonus;\n"
        "}\n",
        "        Score.Add(3);\n"
        "        Score.Add(1);\n"
        "        result = \"\" + Score.Total + \" \" + Score.Bonus;\n",
        "    public string result;"), "result", "13 5"));
    CHECK(ErrorAt("public static class U { public int x; }\n" + Mono("void Start() { }"), "U is a static class, so 'x' must be static too", 1, 36));
    CHECK(ErrorAt("public static class U { }\n" + Mono("void Start() { var u = new U(); }"), "U is a static class", 6, 33));
}

static void Generics() {
    const std::string box =
        "public class Box<T>\n"
        "{\n"
        "    public T value;\n"
        "    List<T> history = new List<T>();\n"
        "    public Box(T v) { value = v; history.Add(v); }\n"
        "    public void Set(T v) { value = v; history.Add(v); }\n"
        "    public int Changes => history.Count;\n"
        "    public T Empty() => default(T);\n"
        "}\n"
        "public class Pair<A, B> { public A first; public B second; public Pair(A a, B b) { first = a; second = b; } }\n";
    CHECK(RunsTo(Lang(box,
        "        var b = new Box<int>(3);\n"
        "        b.Set(b.value + 4);\n"
        "        Box<string> s = new Box<string>(\"hi\");\n"
        "        var p = new Pair<string, float>(\"pi\", 3.5f);\n"
        "        int doubled = b.value * 2;\n"
        "        result = doubled + \" \" + b.Changes + \" \" + s.value.ToUpper() + \" \" + p.first + p.second + \" [\" + b.Empty() + s.Empty() + \"]\" + Pick(1, 2) + Pick(\"x\", \"y\");\n",
        "    public string result;\n"
        "    static T Pick<T>(T a, T b) => b;"), "result", "14 2 HI pi3.5 [0]2y"));
    // a generic method with a lambda: the result type comes from the lambda
    CHECK(RunsTo(Lang("",
        "        var names = Map(new List<int> { 1, 2, 3 }, n => \"#\" + n);\n"
        "        result = string.Join(\",\", names.ToArray());\n",
        "    public string result;\n"
        "    static List<R> Map<T, R>(List<T> xs, Func<T, R> f) { var o = new List<R>(); foreach (var x in xs) o.Add(f(x)); return o; }"),
        "result", "#1,#2,#3"));
    // constraints: members of the constraint's interface
    CHECK(RunsTo(Lang(
        "public interface IScore { int Points(); }\n"
        "public class Coin : IScore { public int Points() => 5; }\n"
        "public class Gem : IScore { public int Points() => 50; }\n"
        "public class Bag<T> where T : IScore { List<T> items = new List<T>(); public void Put(T x) { items.Add(x); } public int Sum() { int s = 0; foreach (var x in items) s += x.Points(); return s; } }\n",
        "        var bag = new Bag<IScore>();\n"
        "        bag.Put(new Coin()); bag.Put(new Gem()); bag.Put(new Coin());\n"
        "        result = \"\" + bag.Sum();\n",
        "    public string result;"), "result", "60"));
    CHECK(ErrorAt(box + Mono("void Start() { var b = new Box<int, int>(1); }"), "Box takes 1 type argument", 15, 37));
    CHECK(ErrorAt(Mono("static T Pick<T>(T a) => a;\nvoid Start() { var x = Pick(null); }"), "Can't tell what T is", 7, 24));
}

static void DelegatesAndEvents() {
    CHECK(RunsTo(Lang(
        "public delegate int Op(int a, int b);\n"
        "public class Door\n"
        "{\n"
        "    public event Action<string> Opened;\n"
        "    public void Open(string who) { Opened?.Invoke(who); }\n"
        "}\n",
        "        Op add = Add;\n"
        "        Op mul = (a, b) => a * b;\n"
        "        var door = new Door();\n"
        "        door.Opened += Note;\n"
        "        door.Opened += w => log += \"!\";\n"
        "        door.Open(\"Ann\");\n"
        "        door.Opened -= Note;\n"
        "        door.Open(\"Bob\");\n"
        "        result = add(2, 3) + \" \" + mul(2, 3) + \" \" + log;\n",
        "    public string result;\n"
        "    string log = \"\";\n"
        "    int Add(int a, int b) => a + b;\n"
        "    void Note(string who) { log += who; }"), "result", "5 6 Ann!!"));
    CHECK(ErrorAt("public class D { public event Action Went; }\n" + Mono("void Start() { var d = new D(); d.Went(); }"),
                  "only D can raise it", 6, 34));
    CHECK(ErrorAt(Mono("void Start() { Action<int> a = Jump; }\nvoid Jump() { }"), "Jump() doesn't fit Action<int>", 6, 32));
}

static void Parameters() {
    CHECK(RunsTo(Lang("",
        "        int q, r;\n"
        "        Divide(17, 5, out q, out r);\n"
        "        int n = 1;\n"
        "        Twice(ref n); Twice(ref n);\n"
        "        bool ok = int.TryParse(\"42\", out int parsed);\n"
        "        bool bad = int.TryParse(\"4x\", out var nope);\n"
        "        result = q + \" \" + r + \" \" + n + \" \" + Sum(1, 2, 3) + \" \" + Sum() + \" \" + Greet(\"Ann\") + \" \" + Greet(\"Bo\", punct: \"?\") + \" \" +\n"
        "                 Greet(punct: \".\", who: \"Cy\") + \" \" + ok + parsed + bad + nope;\n",
        "    public string result;\n"
        "    static void Divide(int a, int b, out int q, out int r) { q = a / b; r = a % b; }\n"
        "    static void Twice(ref int x) { x *= 2; }\n"
        "    static int Sum(params int[] xs) { int s = 0; foreach (int x in xs) s += x; return s; }\n"
        "    static string Greet(string who, string greeting = \"hi\", string punct = \"!\") => greeting + \" \" + who + punct;"),
        "result", "3 2 4 6 0 hi Ann! hi Bo? hi Cy. True42False0"));
    CHECK(ErrorAt(Mono("static void F(out int x) { x = 1; }\nvoid Start() { int y = 0; F(y); }"), "'x' is an out parameter", 6, 30));
    CHECK(ErrorAt(Mono("static void F(int a, int b = 2) { }\nvoid Start() { F(b: 1); }"), "F() needs a value for 'a'", 6, 16));
    CHECK(ErrorAt(Mono("static void F(int a) { }\nvoid Start() { F(c: 1); }"), "F() has no parameter called 'c'", 6, 18));
}

static void Exceptions() {
    const std::string err = "public class OutOfAmmo : Exception { public int needed; public OutOfAmmo(int n) : base(\"need \" + n) { needed = n; } }\n";
    CHECK(RunsTo(Lang(err,
        "        string s = \"\";\n"
        "        try { Fire(0); s += \"fired\"; }\n"
        "        catch (OutOfAmmo e) { s += \"ammo:\" + e.Message + \":\" + e.needed; }\n"
        "        catch (Exception e) { s += \"other\"; }\n"
        "        finally { s += \" done\"; }\n"
        "        try { int z = 0; int x = 5 / z; } catch (DivideByZeroException) { s += \" div\"; }\n"
        "        try { List<int> l = null; l.Add(1); } catch (NullReferenceException e) { s += \" null\"; }\n"
        "        try { var l = new List<int>(); int y = l[3]; } catch (Exception e) { s += \" \" + e.GetType().Name; }\n"
        "        try { int.Parse(\"zz\"); } catch (FormatException e) { s += \" format\"; }\n"
        "        try { try { throw new InvalidOperationException(\"inner\"); } catch (Exception e) { s += \" again\"; throw; } }\n"
        "        catch (InvalidOperationException e) { s += \" \" + e.Message; }\n"
        "        s += \" \" + Early();\n"
        "        result = s + \" \" + log;\n",
        "    public string result;\n"
        "    string log = \"\";\n"
        "    void Fire(int ammo) { if (ammo == 0) throw new OutOfAmmo(3); }\n"
        "    int Early() { try { return 1; } finally { log += \"fin\"; } }"),
        "result", "ammo:need 3:3 done div null ArgumentOutOfRangeException format again inner 1 fin"));
    // an exception nobody catches stops that call with an error naming the line and the calls it went through
    {
        g_errs.clear();
        const std::string src = err + Mono("void Start() { Outer(); }\nvoid Outer() { Inner(); }\nvoid Inner() { throw new OutOfAmmo(2); }");
        World w(src);
        CHECK(w.loaded);
        w.Frames(1);
        CHECK(ErrHas("OutOfAmmo: need 2"));
        CHECK(ErrHas("at T.Inner() line 9"));
        CHECK(ErrHas("at T.Outer() line 8"));
    }
    CHECK(ErrorAt(Mono("void Start() { throw; }"), "only works inside a catch", 6, 16));
    CHECK(ErrorAt(Mono("void Start() { throw 5; }"), "throw needs an exception", 6, 22));
    CHECK(ErrorAt(Mono("void Start() { try { } catch (Exception) { } catch (FormatException) { } }"), "This catch can never run", 6, 46));
    CHECK(ErrorAt(Mono("int F() { try { return 1; } finally { return 2; } }\nvoid Start() { F(); }"), "A finally block can't return", 6, 39));
}

static void TextAndChars() {
    CHECK(RunsTo(Lang("",
        "        string s = \"  Hello, World  \".Trim();\n"
        "        string[] parts = s.Split(',');\n"
        "        char c = s[0];\n"
        "        int letters = 0;\n"
        "        foreach (char ch in s) if (char.IsLetter(ch)) letters++;\n"
        "        char next = (char)(c + 1);\n"
        "        result = s.Length + \" \" + s.ToUpper() + \" \" + parts[1].Trim() + \" \" + s.Substring(7, 5) + \" \" + s.IndexOf(\"World\") + \" \" +\n"
        "                 s.Contains(\"lo\") + \" \" + s.Replace(\"l\", \"L\") + \" \" + c + next + \" \" + (int)'A' + \" \" + letters + \" \" +\n"
        "                 string.Join(\"-\", parts) + \" \" + string.Format(\"{0}={1:F1}\", \"x\", 2.25f) + \" \" + string.IsNullOrEmpty(\"\");\n",
        "    public string result;"),
        "result", "12 HELLO, WORLD World World 7 True HeLLo, WorLd HI 65 10 Hello- World x=2.3 True"));
    CHECK(RunsTo(Lang("",
        "        float f = 1234.5678f;\n"
        "        int n = 7;\n"
        "        result = $\"{f:F2} {f:N1} {n:D3} {0.25f:P0} {255:X} {f:0.0} {n.ToString(\"D2\")} {f.ToString(\"F0\")} {int.Parse(\" 12 \") + 1} {float.Parse(\"2.5\") * 2}\";\n",
        "    public string result;"),
        "result", "1234.57 1,234.6 007 25% FF 1234.6 07 1235 13 5"));
    CHECK(ErrorAt(Mono("void Start() { char c = 'ab'; }"), "A char holds one letter", 6, 25));
    CHECK(ErrorAt(Mono("void Start() { float f = 1; string s = $\"{f:Q4}\"; }"), "isn't a number format", 6, 44));
    CHECK(ErrorAt(Mono("void Start() { string s = \"x\"; int n = s.Lenght; }"), "Did you mean 'Length'", 6, 42));
}

static void MoreLanguageErrors() {
    // what still isn't supported is an error at its line and column, never silently skipped
    CHECK(ErrorAt(Mono("async void Start() { }"), "C# feature 'async' isn't supported yet", 6, 1));
    CHECK(ErrorAt(Mono("public static int operator +(int a, int b) => a;"), "operator", 6, 19));
    CHECK(ErrorAt(Mono("void Start() { int x = 5; x = x << 1; }"), "C# feature '<<'", 6, 33));
    CHECK(ErrorAt("public class B<T> { public T Make() => new T(); }\n" + Mono("void Start() { }"), "C# feature 'new T()'", 1, 40));
    CHECK(ErrorAt(Mono("void Start() { object o = 1; }"), "C# type 'object' isn't supported yet", 6, 16));
}

int main() {
    RUN_SUITE("csharp_script");
    Log::sink = [](Log::Level l, const std::string& m) {
        if (l >= Log::Level::Error) g_errs.push_back(m); else g_logs.push_back(m);
    };
    Registry();
    Language();
    Errors();
    Settings();
    Coroutines();
    Events();
    Example();
    EditorData();
    NewScriptTemplates();
    Fuzz();
    Inheritance();
    Structs();
    StaticClasses();
    Generics();
    DelegatesAndEvents();
    Parameters();
    Exceptions();
    TextAndChars();
    MoreLanguageErrors();
    Log::sink = nullptr;
    TEST_MAIN_RESULT();
}
