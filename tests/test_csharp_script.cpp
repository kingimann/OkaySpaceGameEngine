// C# game scripts on our own interpreter (language "csharp", CSharpScriptVM): the C# a game script is
// written with parses, checks and runs against a real scene; what isn't supported yet is an error with a
// line and a column that says so; Inspector settings; coroutines; trigger events; the shipped example
// (examples/csharp); and the language's place in the engine (file extension, factory, starter script).
#include "test_framework.hpp"
#include <Okay.hpp>
#include "okay/Scripting/CSharpScriptVM.hpp"
#include "okay/Scripting/StarterScripts.hpp"
#include "okay/Scene/SceneSerializer.hpp"
#include "ScriptIde.hpp"   // the Script Editor's model: New Script templates and file languages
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
static bool Has(const std::vector<ScriptDiagnostic>& d, int sev, const std::string& text, int line = -1, int col = -1) {
    return std::any_of(d.begin(), d.end(), [&](const ScriptDiagnostic& x) {
        return x.severity == sev && x.message.find(text) != std::string::npos && (line < 0 || x.line == line) &&
               (col < 0 || x.column == col);
    });
}
static int Count(const std::vector<ScriptDiagnostic>& d, int sev) {
    return (int)std::count_if(d.begin(), d.end(), [&](const ScriptDiagnostic& x) { return x.severity == sev; });
}
static void Dump(const std::vector<ScriptDiagnostic>& d) {
    for (auto& x : d) std::printf("    %s %d:%d: %s\n", x.severity ? "warning" : "error", x.line, x.column, x.message.c_str());
}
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
static bool ErrHas(const std::string& s) {
    return std::any_of(g_errs.begin(), g_errs.end(), [&](const std::string& l) { return l.find(s) != std::string::npos; });
}
static bool LogHas(const std::string& s) {
    return std::any_of(g_logs.begin(), g_logs.end(), [&](const std::string& l) { return l.find(s) != std::string::npos; });
}
static std::string ReadFile(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

struct World {
    Scene scene{"W"};
    GameObject* go = nullptr;
    ScriptComponent* sc = nullptr;
    bool loaded = false;
    std::string error;
    explicit World(const std::string& src, const char* language = CSharpScriptVM::kLanguage) {
        go = scene.CreateGameObject("Player");
        sc = go->AddComponent<ScriptComponent>(language);
        loaded = sc->LoadSource(src, &error);
        if (!loaded) std::printf("    load failed: %s\n", error.c_str());
        scene.Start();
    }
    void Frames(int n) { for (int i = 0; i < n; ++i) scene.Update(kDt); }
    float F(const char* n) { return sc->VM()->GetGlobal(n).AsFloat(); }
    std::string S(const char* n) { return sc->VM()->GetGlobal(n).AsString(); }
    bool B(const char* n) { return sc->VM()->GetGlobal(n).AsBool(); }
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
    unsigned seed = 12345;
    int n = 0;
    for (int i = 0; i < 200 && !base.empty(); ++i) {
        std::string s = base;
        for (int k = 0; k < 4; ++k) {
            seed = seed * 1103515245u + 12345u;
            const std::size_t at = (seed >> 8) % s.size();
            const char* junk[] = {"{", "}", "yield", ";", "(", "\"", "'", "#if", "=>", "get;", "@\"", "<", "IEnumerator", "[", "]"};
            seed = seed * 1103515245u + 12345u;
            s.insert(at, junk[(seed >> 8) % 15]);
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
    Log::sink = nullptr;
    TEST_MAIN_RESULT();
}
