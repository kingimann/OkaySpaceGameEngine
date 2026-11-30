// The C# parts of the script checker (Dialect::CSharp; methods of class Checker, see CheckerInternal.hpp):
// C#'s built-in type names, the engine events with a parameter (OnTriggerEnter(Collider other)), coroutines
// (IEnumerator, yield return, StartCoroutine, the wait objects), KeyCode, properties with code, and clear
// "C# feature X isn't supported yet" errors for what scripts can't do yet.
//
// Written from the C# language specification (ECMA-334: 8 types, 13.15 the yield statement, 15.7
// properties, 15.15 iterators) and the engine's own binding table; the names a game script uses
// (MonoBehaviour, KeyCode.Space, WaitForSeconds) are API names. No code from any C# compiler or runtime.
#include "CheckerInternal.hpp"
#include <algorithm>
#include <cctype>

namespace okay::script {

const std::vector<Lifecycle>& CSharpEventMethods() {
    static const std::vector<Lifecycle> l = {
        {"OnTriggerEnter", "when another object enters this object's trigger"},
        {"OnTriggerStay", "every physics step while another object is inside this object's trigger"},
        {"OnTriggerExit", "when another object leaves this object's trigger"},
        {"OnCollisionEnter", "when this object starts touching another"},
        {"OnCollisionStay", "every physics step while this object touches another"},
        {"OnCollisionExit", "when this object stops touching another"},
        {"OnTriggerEnter2D", "when another 2D object enters this object's trigger"},
        {"OnTriggerStay2D", "while another 2D object is inside this object's trigger"},
        {"OnTriggerExit2D", "when another 2D object leaves this object's trigger"},
        {"OnCollisionEnter2D", "when this 2D object starts touching another"},
        {"OnCollisionStay2D", "while this 2D object touches another"},
        {"OnCollisionExit2D", "when this 2D object stops touching another"},
    };
    return l;
}

namespace {
// KeyCode names and the engine's key names (Input::KeyFromName). The letters, digits (Alpha0..9),
// numpad digits (Keypad0..9) and F1..F12 are worked out in CSharpKeyName.
struct KeyPair { const char* code; const char* key; };
const KeyPair kKeys[] = {
    {"Space", "space"}, {"Return", "enter"}, {"Escape", "escape"}, {"Backspace", "backspace"}, {"Tab", "tab"},
    {"LeftShift", "lshift"}, {"RightShift", "rshift"}, {"LeftControl", "lctrl"}, {"RightControl", "rctrl"},
    {"LeftAlt", "lalt"}, {"RightAlt", "ralt"}, {"LeftCommand", "cmd"}, {"RightCommand", "cmd"},
    {"UpArrow", "up"}, {"DownArrow", "down"}, {"LeftArrow", "left"}, {"RightArrow", "right"},
    {"Insert", "insert"}, {"Delete", "delete"}, {"Home", "home"}, {"End", "end"}, {"PageUp", "pageup"}, {"PageDown", "pagedown"},
    {"Minus", "minus"}, {"Equals", "equals"}, {"LeftBracket", "leftbracket"}, {"RightBracket", "rightbracket"},
    {"Backslash", "backslash"}, {"Semicolon", "semicolon"}, {"Quote", "apostrophe"}, {"BackQuote", "grave"},
    {"Comma", "comma"}, {"Period", "period"}, {"Slash", "slash"},
    {"KeypadDivide", "kpdivide"}, {"KeypadMultiply", "kpmultiply"}, {"KeypadMinus", "kpminus"}, {"KeypadPlus", "kpplus"},
    {"KeypadEnter", "kpenter"}, {"KeypadPeriod", "kpperiod"},
    {"CapsLock", "capslock"}, {"Print", "printscreen"}, {"ScrollLock", "scrolllock"}, {"Pause", "pause"}, {"Numlock", "numlock"},
    {"Menu", "menu"},
};
} // namespace

std::string CSharpKeyName(const std::string& k) {
    if (k.size() == 1 && std::isupper((unsigned char)k[0])) return std::string(1, (char)std::tolower((unsigned char)k[0]));   // KeyCode.W
    if (k.size() == 6 && k.compare(0, 5, "Alpha") == 0 && std::isdigit((unsigned char)k[5])) return k.substr(5);   // Alpha1 -> "1"
    if (k.size() == 7 && k.compare(0, 6, "Keypad") == 0 && std::isdigit((unsigned char)k[6])) return "kp" + k.substr(6);
    if (k.size() >= 2 && k.size() <= 3 && k[0] == 'F' && std::all_of(k.begin() + 1, k.end(), [](char c) { return std::isdigit((unsigned char)c); })) {
        const int n = std::stoi(k.substr(1));
        if (n >= 1 && n <= 12) return "f" + std::to_string(n);
    }
    for (const KeyPair& p : kKeys) if (k == p.code) return p.key;
    return {};
}

const std::vector<std::string>& CSharpKeyCodes() {
    static const std::vector<std::string> all = [] {
        std::vector<std::string> v;
        for (char c = 'A'; c <= 'Z'; ++c) v.push_back(std::string(1, c));
        for (int i = 0; i <= 9; ++i) v.push_back("Alpha" + std::to_string(i));
        for (int i = 0; i <= 9; ++i) v.push_back("Keypad" + std::to_string(i));
        for (int i = 1; i <= 12; ++i) v.push_back("F" + std::to_string(i));
        for (const KeyPair& p : kKeys) v.push_back(p.code);
        return v;
    }();
    return all;
}

namespace checker_detail {

namespace {
const char* const kWaitNames[] = {"WaitForSeconds", "WaitForSecondsRealtime", "WaitUntil", "WaitWhile", "WaitForEndOfFrame", "WaitForFixedUpdate"};
int WaitKindOf(const std::string& n) {
    for (int i = 0; i < 6; ++i) if (n == kWaitNames[i]) return i;
    return -1;
}
// C# and engine types scripts can't use yet, with what to use instead.
const char* UnsupportedType(const std::string& n) {
    static const std::pair<const char*, const char*> t[] = {
        {"long", "use int"}, {"ulong", "use int"}, {"uint", "use int"}, {"short", "use int"}, {"ushort", "use int"},
        {"byte", "use int"}, {"sbyte", "use int"}, {"decimal", "use float"},
        {"object", ""}, {"dynamic", ""}, {"Object", ""},
        {"Vector4", ""}, {"Vector2Int", "use Vector2"}, {"Vector3Int", "use Vector3"},
        {"Color32", "use Color (parts from 0 to 1)"}, {"Rect", ""}, {"Bounds", ""}, {"Ray", ""}, {"RaycastHit", ""},
        {"Texture", ""}, {"Texture2D", ""}, {"Sprite", ""}, {"AudioClip", ""},
        {"Camera", ""}, {"Light", ""}, {"Animation", ""}, {"Rigidbody2D", "use Rigidbody"},
        {"CharacterController", ""}, {"MonoBehaviour", "a script can't hold another script yet"},
        {"Behaviour", "a script can't hold another script yet"}, {"UnityEvent", "use an Action<...> field"},
        {"StringBuilder", "join text with + or $\"...\""}, {"HashSet", "use a List or a Dictionary"},
        {"Queue", "use a List"}, {"Stack", "use a List"}, {"Tuple", ""},
    };
    for (const auto& p : t) if (n == p.first) return p.second;
    return nullptr;
}
} // namespace

bool Checker::CSharpType(const TypeRef& t, Type& out) {
    const std::string& n = t.name;
    if (n == "double" || n == "Double" || n == "Single") { out = Type::Of(TK::Float); return true; }   // stored as float (32-bit)
    if (n == "Int32") { out = Type::Of(TK::Int); return true; }
    if (n == "String") { out = Type::Of(TK::String); return true; }
    if (n == "Boolean") { out = Type::Of(TK::Bool); return true; }
    if (n == "IEnumerator" || n == "Coroutine") { out = Type{TK::Enumerator, -1}; return true; }
    if (n == "Collider" || n == "Collider2D" || n == "Collision" || n == "Collision2D") { out = Type::Obj(api_.collider); return true; }
    if (int w = WaitKindOf(n); w >= 0) { out = Type{TK::Wait, w}; return true; }
    if (EnumIndex(n) < 0 && ClassIndex(n) < 0) {   // the C# value types and exceptions (before the table's own names)
        if (n == "Vector2") { out = Type{TK::Small, (int)SmallKind::Vector2}; return true; }
        if (n == "Quaternion") { out = Type{TK::Small, (int)SmallKind::Quaternion}; return true; }
        if (n == "Color") { out = Type{TK::Small, (int)SmallKind::Color}; return true; }
        if (n == "char" || n == "Char") { out = Type::Of(TK::String); return true; }   // a char is a one-letter string here
        if (int x = CSharpExceptionIndex(n); x >= 0) { out = Type{TK::Exception, x}; return true; }
    }
    if (EnumIndex(n) >= 0 || ClassIndex(n) >= 0 || api_.Find(n) >= 0) return false;
    if (const char* hint = UnsupportedType(n)) {
        Error(t.loc, "C# type '" + n + "' isn't supported yet" + (*hint ? std::string(": ") + hint : std::string()));
        out = Type{};
        return true;
    }
    return false;
}

bool Checker::CSharpEventSignature(MethodDecl& m) {
    const auto& ev = CSharpEventMethods();
    for (std::size_t i = 0; i < ev.size(); ++i) {
        if (m.name != ev[i].name) continue;
        m.lifecycle = (int)(LifecycleMethods().size() + i);   // the engine calls it by name: never "unused"
        m.eventArg = (int)m.params.size();
        if (m.isStatic) Error(m.loc, m.name + "() can't be static: the engine calls it on each object");
        if (m.retType.kind != TK::Void) Error(m.loc, m.name + "() must be void: the engine ignores anything it returns");
        if (m.params.size() > 1) Error(m.loc, m.name + "() takes the other object only: " + m.name + "(Collider other)");
        else if (m.params.size() == 1) {
            const Type& p = m.params[0].resolved;
            if (p.kind != TK::Error && !(p.kind == TK::Object && (p.id == api_.collider || p.id == api_.gameObject)))
                Error(m.params[0].loc, m.name + "() gets the other object: write " + m.name + "(Collider other), not " + TypeName(p));
        }
        return true;
    }
    return false;
}

bool Checker::MarkYields(Stmt& s) {
    bool y = s.kind == SK::Yield || s.kind == SK::YieldBreak;
    for (auto& c : s.body) y = MarkYields(*c) || y;
    for (auto& c : s.catches) if (c.body) y = MarkYields(*c.body) || y;
    if (s.then) y = MarkYields(*s.then) || y;
    if (s.otherwise) y = MarkYields(*s.otherwise) || y;
    if (s.loopBody) y = MarkYields(*s.loopBody) || y;
    for (SwitchSection& sec : s.sections) for (auto& c : sec.body) y = MarkYields(*c) || y;
    s.yields = y;
    return y;
}

bool Checker::CheckYield(Stmt& s) {
    if (s.expr) CheckExpr(*s.expr);
    if (lambda_) { Error(s.loc, "yield doesn't work inside a lambda: put it in the coroutine itself"); return s.kind == SK::Yield; }
    if (!method_ || !method_->isCoroutine) {
        Error(s.loc, "yield only works in a coroutine: a method that returns IEnumerator, started with StartCoroutine(Name())");
        return s.kind == SK::Yield;
    }
    if (tryDepth_ > 0) {
        Error(s.loc, "C# feature 'yield inside try / catch / finally' isn't supported yet: put the yield outside the try");
        return s.kind == SK::Yield;
    }
    if (s.kind == SK::YieldBreak) return false;
    const Type t = s.expr->type;
    switch (t.kind) {
        case TK::Error: case TK::Null: case TK::Wait: case TK::Enumerator: case TK::Int: case TK::Float: break;   // a number waits a frame, like null
        case TK::Void: Error(s.expr->loc, "This doesn't produce a value to wait for"); break;
        case TK::Lambda: Unpend(*s.expr); Error(s.expr->loc, "Wait for a condition with yield return new WaitUntil(() => ...)"); break;
        default:
            Warning(s.expr->loc, "yield return " + TypeName(t) + " waits one frame, like yield return null");
            break;
    }
    return true;
}

bool Checker::CheckCSharpCall(Expr& e) {
    if (e.object) return false;
    const std::string& n = e.name;
    auto coroutineArg = [&](const char* who) -> bool {   // the IEnumerator, or a coroutine's name as text
        if (e.args.size() != 1) { for (auto& a : e.args) CheckExpr(*a); Error(e.loc, std::string(who) + " takes one coroutine: " + who + "(Name())"); return false; }
        if (e.args[0]->kind == EK::StringLit) {
            const int mi = MethodIdx(e.args[0]->sval);
            if (mi < 0 || !cls_->methods[(std::size_t)mi].isCoroutine) {
                Error(e.args[0]->loc, "There's no coroutine called \"" + e.args[0]->sval + "\" in " + cls_->name);
                return false;
            }
            MethodDecl& m = cls_->methods[(std::size_t)mi];
            if (!m.params.empty()) { Error(e.args[0]->loc, std::string(who) + "(\"" + m.name + "\") only works for a coroutine without parameters: write " + who + "(" + m.name + "(...))"); return false; }
            m.called = true;
            e.slot = mi;
            e.type = Type{TK::Enumerator, -1};
            return true;
        }
        CheckExpr(*e.args[0]);
        const Type t = e.args[0]->type;
        if (t.kind == TK::Error) return false;
        if (t.kind != TK::Enumerator) { Error(e.args[0]->loc, std::string(who) + " needs a coroutine (a method that returns IEnumerator), not " + TypeName(t)); return false; }
        return true;
    };
    if (n == "StartCoroutine" || n == "StopCoroutine" || n == "StopAllCoroutines") {
        if (RejectOutsideComponent(n, e.loc) || RejectInStatic(n, e.loc)) { for (auto& a : e.args) CheckExpr(*a); return true; }
        if (inFieldInit_) { Error(e.loc, "A field's starting value can't start coroutines: do it in Start()"); return true; }
        UsesSelf();
        if (n == "StopAllCoroutines") {
            for (auto& a : e.args) CheckExpr(*a);
            if (!e.args.empty()) { Error(e.loc, "StopAllCoroutines() takes no values"); return true; }
            e.bind = Bind::StopAllCoroutines; e.type = Type::Of(TK::Void);
            return true;
        }
        if (!coroutineArg(n.c_str())) return true;
        const bool start = n == "StartCoroutine";
        e.bind = start ? Bind::StartCoroutine : Bind::StopCoroutine;
        e.type = start ? Type{TK::Enumerator, -1} : Type::Of(TK::Void);
        return true;
    }
    if (n == "print" && MethodIdx(n) < 0) {   // MonoBehaviour's print is Debug.Log
        auto d = std::make_unique<Expr>();
        d->kind = EK::Name; d->loc = e.loc; d->name = "Debug";
        e.object = std::move(d);
        e.name = "Log";
        return false;   // checked as Debug.Log(...)
    }
    if ((n == "typeof" || n == "sizeof" || n == "default") && MethodIdx(n) < 0) {
        for (auto& a : e.args) CheckExpr(*a);
        Error(e.loc, "C# feature '" + n + "' isn't supported yet");
        return true;
    }
    if (CheckCSharpEngineCall(e)) return true;   // Instantiate, Destroy(obj, t), Invoke..., nameof
    static const char* const kNotYet[] = {"FindObjectOfType", "FindObjectsOfType", "FindAnyObjectByType", "SendMessage", "BroadcastMessage",
                                          "GetComponentInChildren", "GetComponentInParent", "GetComponents", "GetComponentsInChildren",
                                          "DontDestroyOnLoad"};
    for (const char* x : kNotYet)
        if (n == x && MethodIdx(n) < 0) {
            for (auto& a : e.args) CheckExpr(*a);
            Error(e.loc, "'" + n + "' isn't available to C# scripts yet");
            return true;
        }
    return false;
}

bool Checker::CheckCSharpNew(Expr& e) {
    const std::string& n = e.typeArg.name;
    if (!e.typeArg.args.empty() || e.typeArg.rank > 0) return false;
    if (EnumIndex(n) < 0 && ClassIndex(n) < 0) {
        Type t;
        if ((n == "Vector2" || n == "Quaternion" || n == "Color") && CSharpType(e.typeArg, t)) {   // new Vector2(x, y)...
            if (e.hasInit) { Error(e.loc, "new " + n + " takes ( ), not { }"); return true; }
            const std::size_t k = e.args.size();
            const bool ok = t.id == (int)SmallKind::Vector2 ? (k == 0 || k == 2)
                          : t.id == (int)SmallKind::Quaternion ? (k == 0 || k == 4) : (k == 0 || k == 3 || k == 4);
            if (!ok) {
                Error(e.loc, t.id == (int)SmallKind::Vector2 ? "new Vector2 takes (x, y)"
                             : t.id == (int)SmallKind::Quaternion ? "new Quaternion takes (x, y, z, w); for a turn in degrees use Quaternion.Euler(x, y, z)"
                                                                  : "new Color takes (r, g, b) or (r, g, b, a), each from 0 to 1");
                return true;
            }
            for (auto& a : e.args) Expect(*a, Type::Of(TK::Float), "A " + n + " part");
            e.bind = Bind::NewSmall;
            e.member = t.id;
            e.type = t;
            return true;
        }
        if (const int x = CSharpExceptionIndex(n); x >= 0) {   // new InvalidOperationException("message")
            if (e.hasInit) { Error(e.loc, "new " + n + " takes ( ), not { }"); return true; }
            if (e.args.size() > 1) { Error(e.loc, "new " + n + " takes the message only: new " + n + "(\"what went wrong\")"); return true; }
            if (e.args.size() == 1) Expect(*e.args[0], Type::Of(TK::String), "The message");
            e.bind = Bind::NewException;
            e.member = x;
            e.type = Type{TK::Exception, x};
            return true;
        }
    }
    const int w = WaitKindOf(n);
    if (w < 0) {
        if (EnumIndex(n) < 0 && ClassIndex(n) < 0)
            if (const char* hint = UnsupportedType(n)) {
                Error(e.loc, "C# type '" + n + "' isn't supported yet" + (*hint ? std::string(": ") + hint : std::string()));
                return true;
            }
        return false;
    }
    if (e.hasInit) { Error(e.loc, "new " + n + " takes ( ), not { }"); return true; }
    const WaitKind kind = (WaitKind)w;
    if (kind == WaitKind::EndOfFrame || kind == WaitKind::FixedUpdate) {
        if (!e.args.empty()) { Error(e.loc, "new " + n + "() takes no values"); return true; }
    } else if (e.args.size() != 1) {
        Error(e.loc, "new " + n + (kind == WaitKind::Seconds || kind == WaitKind::Realtime ? "(seconds) takes one number" : "(() => condition) takes one condition"));
        return true;
    } else if (kind == WaitKind::Seconds || kind == WaitKind::Realtime) {
        Expect(*e.args[0], Type::Of(TK::Float), "The seconds");
    } else {
        Expect(*e.args[0], prog_.FuncOf({}, Type::Of(TK::Bool)), "The condition");
    }
    e.bind = Bind::NewWait;
    e.member = w;
    e.type = Type{TK::Wait, w};
    return true;
}

bool Checker::CheckKeyCode(Expr& e) {
    if (!e.object || e.object->kind != EK::Name || e.object->name != "KeyCode") return false;
    if (FindLocal("KeyCode") || FieldIndex("KeyCode") >= 0 || EnumIndex("KeyCode") >= 0 || ClassIndex("KeyCode") >= 0) return false;
    const std::string key = CSharpKeyName(e.name);
    if (key.empty()) {
        if (e.name.rfind("Mouse", 0) == 0) Error(e.loc, "KeyCode." + e.name + " is a mouse button: use Input.GetMouseButton(0) (0 left, 1 right, 2 middle)");
        else if (e.name.rfind("Joystick", 0) == 0) Error(e.loc, "KeyCode." + e.name + " is a controller button: use Input.GetButton(\"Jump\") or another action");
        else Error(e.loc, "KeyCode has no '" + e.name + "'" + Suggest(e.name, CSharpKeyCodes()));
        e.type = Type{};
        return true;
    }
    e.kind = EK::StringLit;   // Input.GetKey(KeyCode.Space) is Input.GetKey("space")
    e.sval = key;
    e.object.reset();
    e.type = Type::Of(TK::String);
    return true;
}

bool Checker::BindProperty(Expr& e, ClassDecl& k, bool viaObject) {
    int pi = -1;
    for (std::size_t i = 0; i < k.props.size(); ++i) if (k.props[i].name == e.name) pi = (int)i;
    if (pi < 0) return false;
    const PropertyDecl& p = k.props[(std::size_t)pi];
    MethodDecl& g = k.methods[(std::size_t)p.getter];
    const int ci = (int)(&k - prog_.classes.data());
    if (!viaObject) {
        if (!g.isStatic && RejectInStatic(e.name, e.loc)) return true;
        if (!g.isStatic) UsesSelf();
        e.object.reset();
        e.bind = Bind::Method;
    } else {
        e.bind = Bind::ObjMethod;
        e.member = ci;
    }
    e.kind = EK::Call;
    e.args.clear();
    e.slot = p.getter;
    e.type = g.retType;
    e.prop = pi;
    e.propClass = ci;
    return true;
}

void Checker::AssignProperty(Expr& e) {
    Expr& lhs = *e.lhs;
    ClassDecl& k = prog_.classes[(std::size_t)lhs.propClass];
    const PropertyDecl p = k.props[(std::size_t)lhs.prop];
    if (p.setter < 0) { CheckExpr(*e.rhs); Error(lhs.loc, "'" + p.name + "' has no set, so it can only be read"); return; }
    if (p.setterPrivate && &k != cls_) { CheckExpr(*e.rhs); Error(lhs.loc, "'" + p.name + "' has a private set: only " + k.name + " can change it"); return; }
    const Type pt = k.methods[(std::size_t)p.setter].params[0].resolved;
    ExprPtr value;
    if (e.op == T::Assign) {
        CheckExpr(*e.rhs);
        value = std::move(e.rhs);
    } else {
        T op = T::End;
        switch (e.op) {
            case T::PlusEq: op = T::Plus; break; case T::MinusEq: op = T::Minus; break; case T::StarEq: op = T::Star; break;
            case T::SlashEq: op = T::Slash; break; case T::PercentEq: op = T::Percent; break; default: break;
        }
        if (op == T::End || lhs.bind != Bind::Method) {
            CheckExpr(*e.rhs);
            Error(e.loc, "C# feature '" + [&] { std::string t = TokenName(e.op); return t.size() > 2 ? t.substr(1, t.size() - 2) : t; }() + " on " + (lhs.bind != Bind::Method ? "another object's property" : "a property") +
                         " with code' isn't supported yet: write " + p.name + " = " + p.name + " + ...");
            return;
        }
        auto get = std::make_unique<Expr>();   // read it again through the getter
        get->kind = EK::Name; get->loc = lhs.loc; get->name = p.name;
        auto bin = std::make_unique<Expr>();
        bin->kind = EK::Binary; bin->loc = e.loc; bin->op = op;
        bin->lhs = std::move(get);
        bin->rhs = std::move(e.rhs);
        CheckExpr(*bin);
        value = std::move(bin);
    }
    if (value->type.kind == TK::Error) return;
    Expect(*value, pt, "The value of '" + p.name + "'");
    ExprPtr recv = lhs.bind == Bind::ObjMethod ? std::move(lhs.object) : nullptr;
    const Bind b = lhs.bind;
    const int member = lhs.member;
    e.lhs.reset();
    e.kind = EK::Call;   // the setter's call: set_Name(value)
    e.name = p.name;
    e.object = std::move(recv);
    e.args.clear();
    e.args.push_back(std::move(value));
    e.bind = b;
    e.slot = p.setter;
    e.member = member;
    e.type = Type::Of(TK::Void);
}

} // namespace checker_detail

} // namespace okay::script
