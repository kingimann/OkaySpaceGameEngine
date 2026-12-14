// The standalone OkayScript value. Written for this project.
// dup-allow-begin: the conversion rules of the engine's vs::VsValue (engine/include/okay/VisualScript/VsValue.hpp), repeated so the standalone value behaves the same; one value type for both is open (docs/status/UNFINISHED.md "OkayScript standalone core")
#include "okayscript/Value.hpp"
#include "okayscript/Dynamic.hpp"
#include "okayscript/detail/Text.hpp"   // Utf8Encode
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace okayscript {

namespace {
HandleNameFn g_handleName = nullptr;
HandleAliveFn g_handleAlive = nullptr;
} // namespace
void SetHandleHooks(HandleNameFn name, HandleAliveFn alive) { g_handleName = name; g_handleAlive = alive; }
std::string HandleName(std::uint64_t id) { return g_handleName ? g_handleName(id) : std::string(); }
bool HandleAlive(std::uint64_t id) { return g_handleAlive ? g_handleAlive(id) : id != 0; }

bool Value::ParseFinite(const std::string& s, float& out) {
    std::size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    if (b >= e) return false;
    char* end = nullptr;
    const float v = std::strtof(s.c_str() + b, &end);
    if (end != s.c_str() + e || !std::isfinite(v)) return false;
    out = v;
    return true;
}

Value::ArrayRef Value::AsArray() const {
    if (auto* a = std::get_if<ArrayRef>(&m_data)) return *a;
    return nullptr;
}
Value::MapRef Value::AsMap() const {
    if (auto* m = std::get_if<MapRef>(&m_data)) return *m;
    return nullptr;
}
std::uint64_t Value::AsObjectId() const {
    if (auto* o = std::get_if<Handle>(&m_data)) return o->id;
    return 0;
}
Color4 Value::AsColor() const {
    if (auto* c = std::get_if<Color4>(&m_data)) return *c;
    if (auto* v = std::get_if<Vec3>(&m_data)) return Color4{v->x, v->y, v->z, 1.0f};
    return Color4{};
}

float Value::AsFloat() const {
    if (auto* f = std::get_if<Number>(&m_data)) return *f;
    if (auto* i = std::get_if<Int64>(&m_data)) return i->kind == IntKind::U64 ? (float)(std::uint64_t)i->v : (float)i->v;
    if (auto* r = std::get_if<Real>(&m_data)) return (float)r->v;
    if (auto* b = std::get_if<bool>(&m_data)) return *b ? 1.0f : 0.0f;
    if (auto* v = std::get_if<Vec3>(&m_data)) return v->Magnitude();
    if (auto* c = std::get_if<Color4>(&m_data)) return c->a;
    if (auto* a = std::get_if<ArrayRef>(&m_data)) return *a ? (float)(*a)->size() : 0.0f;
    if (auto* m = std::get_if<MapRef>(&m_data)) {
        if (*m) {   // an enum's case (design note 142): its number
            auto e = (*m)->find("__enum");
            if (e != (*m)->end()) { auto n = (*m)->find("value"); return n != (*m)->end() ? n->second.AsFloat() : 0.0f; }
        }
        return *m ? (float)(*m)->size() : 0.0f;
    }
    if (auto* s = std::get_if<std::string>(&m_data)) {
        float n = 0.0f;
        if (ParseFinite(*s, n)) return n;
    }
    return 0.0f;
}

double Value::AsNumber() const {
    if (auto* r = std::get_if<Real>(&m_data)) return r->v;
    if (auto* i = std::get_if<Int64>(&m_data)) return i->kind == IntKind::U64 ? (double)(std::uint64_t)i->v : (double)i->v;
    return AsFloat();
}

bool Value::AsBool() const {
    if (auto* b = std::get_if<bool>(&m_data)) return *b;
    if (auto* f = std::get_if<Number>(&m_data)) return !std::isnan(*f) && *f != 0.0f;
    if (auto* i = std::get_if<Int64>(&m_data)) return i->v != 0;
    if (auto* r = std::get_if<Real>(&m_data)) return !std::isnan(r->v) && r->v != 0.0;
    if (auto* s = std::get_if<std::string>(&m_data)) {
        std::string t;
        t.reserve(s->size());
        for (char c : *s) {
            if (std::isspace(static_cast<unsigned char>(c))) continue;
            t.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
        if (t.empty() || t == "false" || t == "no") return false;
        if (t == "true" || t == "yes") return true;
        float n = 0.0f;
        if (ParseFinite(*s, n)) return n != 0.0f;
        return true;   // any other text is on
    }
    if (auto* c = std::get_if<Color4>(&m_data)) return c->a > 0.0f;
    if (auto* a = std::get_if<ArrayRef>(&m_data)) return *a && !(*a)->empty();
    if (auto* m = std::get_if<MapRef>(&m_data)) return *m && !(*m)->empty();
    if (auto* o = std::get_if<Handle>(&m_data)) return o->id != 0 && HandleAlive(o->id);
    return false;
}

Vec3 Value::AsVec3() const {
    if (auto* v = std::get_if<Vec3>(&m_data)) return *v;
    if (auto* f = std::get_if<Number>(&m_data)) return Vec3{*f};
    if (std::holds_alternative<Int64>(m_data) || std::holds_alternative<Real>(m_data)) return Vec3{AsFloat()};
    if (auto* c = std::get_if<Color4>(&m_data)) return Vec3{c->r, c->g, c->b};
    return Vec3::Zero;
}

namespace {
// The lists and maps being printed now (outermost first): one that contains itself prints as [...] / {...}, and
// nesting deeper than kMaxPrintDepth stops there, so printing never overflows the stack.
thread_local std::vector<const void*> t_printing;
constexpr std::size_t kMaxPrintDepth = 200;
struct Printing {
    bool cycle = false;
    explicit Printing(const void* p) {
        cycle = t_printing.size() >= kMaxPrintDepth;
        for (const void* q : t_printing) if (q == p) cycle = true;
        if (!cycle) t_printing.push_back(p);
    }
    ~Printing() { if (!cycle) t_printing.pop_back(); }
};
} // namespace

std::string Value::AsString() const {
    if (auto* s = std::get_if<std::string>(&m_data)) return *s;
    if (auto* b = std::get_if<bool>(&m_data)) return *b ? "true" : "false";
    if (auto* f = std::get_if<Number>(&m_data)) return FormatNumber(*f);
    if (auto* i = std::get_if<Int64>(&m_data)) return i->kind == IntKind::Legacy ? std::to_string(i->v) : FormatInt(*i);
    if (auto* r = std::get_if<Real>(&m_data)) return FormatReal(r->v, r->kind == RealKind::F32);
    if (auto* v = std::get_if<Vec3>(&m_data))
        return "(" + FormatNumber(v->x) + ", " + FormatNumber(v->y) + ", " + FormatNumber(v->z) + ")";
    if (auto* c = std::get_if<Color4>(&m_data)) return HexColor(*c);
    if (auto* a = std::get_if<ArrayRef>(&m_data)) {
        if (!*a) return "[]";
        Printing guard(a->get());
        if (guard.cycle) return "[...]";
        const bool tuple = (*a)->tuple;   // `(a, b)` (design note 217)
        std::string s = tuple ? "(" : "[";
        for (std::size_t i = 0; i < (*a)->size(); ++i) {
            if (i) s += ", ";
            s += (**a)[i].AsString();
        }
        return s + (tuple ? ")" : "]");
    }
    if (auto* m = std::get_if<MapRef>(&m_data)) {
        if (!*m) return "{}";
        if (auto o = (*m)->find("__optional"); o != (*m)->end()) {   // a `T?` (design note 135), printed as natively
            auto item = (*m)->find("value");
            return o->second.AsBool() && item != (*m)->end() ? "Has(" + item->second.AsString() + ")" : "None";
        }
        if ((*m)->count("__dynamic")) {   // a dynamic prints its JSON text, as natively (design note 236)
            std::string json;
            dyn::AppendJson(*this, json);
            return json;
        }
        if (auto e = (*m)->find("__enum"); e != (*m)->end()) {   // an enum's case prints its name (design note 142)
            auto name = (*m)->find("name");
            std::string s = name != (*m)->end() ? name->second.AsString() : std::string();
            auto items = (*m)->find("items");   // and its values, `Rect(2, 3)`, as natively (design note 154)
            if (items != (*m)->end() && items->second.AsArray()) {
                s += "(";
                bool first = true;
                for (const Value& v : *items->second.AsArray()) {
                    s += (first ? "" : ", ") + v.AsString();
                    first = false;
                }
                s += ")";
            }
            return s;
        }
        Printing guard(m->get());
        if (guard.cycle) return "{...}";
        std::string s = "{";
        bool first = true;
        for (auto& kv : **m) {
            if (!first) s += ", ";
            first = false;
            s += kv.first + ": " + kv.second.AsString();
        }
        return s + "}";
    }
    if (auto* o = std::get_if<Handle>(&m_data)) return o->id ? HandleName(o->id) : std::string();
    return {};
}

const char* Value::TypeName() const {
    if (auto* i = std::get_if<Int64>(&m_data)) {
        switch (i->kind) {
            case IntKind::I8: return "signed char"; case IntKind::I16: return "short"; case IntKind::I64: return "long";
            case IntKind::U8: return "unsigned char"; case IntKind::U16: return "unsigned short";
            case IntKind::U32: return "unsigned int"; case IntKind::U64: return "unsigned long"; case IntKind::Char: return "char";
            default: return "int";
        }
    }
    if (auto* r = std::get_if<Real>(&m_data)) return r->kind == RealKind::F32 ? "float" : "double";
    if (IsNumber()) return "number";
    if (IsBool()) return "bool";
    if (IsString()) return "string";
    if (IsVec3()) return "vector";
    if (IsColor()) return "colour";
    if (IsObject()) return "object";
    if (IsArray()) return "list";
    if (auto m = AsMap(); m && (m->count("__lambda") || m->count("__fn"))) return "function";
    return "map";
}

std::string Value::HexColor(const Color4& c) {
    auto byte = [](float f) { return (unsigned)(std::lround(std::fmin(std::fmax(std::isnan(f) ? 0.0f : f, 0.0f), 1.0f) * 255.0f)); };
    static const char* hex = "0123456789abcdef";
    std::string s = "#";
    for (unsigned b : {byte(c.r), byte(c.g), byte(c.b), byte(c.a)}) { s += hex[b >> 4]; s += hex[b & 15]; }
    return s;
}

std::string Value::FormatInt(const Int64& i) {
    if (i.kind == IntKind::Char) return detail::Utf8Encode((std::uint32_t)i.v);
    if (i.kind == IntKind::U64) return std::to_string((std::uint64_t)i.v);
    return std::to_string(i.v);
}

// The shortest digits that read back to the same number (written for this project from the definition: the fewest
// significant digits whose decimal value rounds back to v, and of those the closest to v; when two are as close, the
// larger, as the native library's ShortestDigits in okayscript/okay/core.okay). printf's %.*e gives the correctly
// rounded digits at each length; the length goes up until they read back. Then the layout of core.okay's
// FormatFloatText: positional for a decimal exponent from -5 to 15 (with ".0" on a whole number), else d.ddde<exp>.
std::string Value::FormatReal(double d, bool f32) {
    if (std::isnan(d)) return "nan";
    if (std::isinf(d)) return d < 0 ? "-inf" : "inf";
    if (d == 0.0) return std::signbit(d) ? "-0.0" : "0.0";
    const bool negative = d < 0;
    const double a = std::fabs(d);
    auto readsBack = [&](const char* text) {
        return f32 ? std::strtof(text, nullptr) == (float)a : std::strtod(text, nullptr) == a;
    };
    char buf[64];
    std::string digits;
    int exp10 = 0;
    const int most = f32 ? 9 : 17;
    for (int p = 1; p <= most; ++p) {
        std::snprintf(buf, sizeof buf, "%.*e", p - 1, a);
        if (!readsBack(buf) && p < most) continue;
        // buf is d[.ddd]e±XX: its digits and exponent
        digits.clear();
        const char* e = std::strchr(buf, 'e');
        for (const char* q = buf; q < e; ++q) if (*q != '.') digits += *q;
        exp10 = std::atoi(e + 1);
        // Exactly halfway between two texts of this length: the native rule takes the larger one. (A double's exact
        // decimal expansion has at most 767 significant digits; the first 20 after the cut rule most out cheaply.)
        auto expansion = [&](int extra, char* to, std::size_t size, std::string& all) {
            std::snprintf(to, size, "%.*e", p - 1 + extra, a);
            all.clear();
            const char* x = std::strchr(to, 'e');
            for (const char* q = to; q < x; ++q) if (*q != '.') all += *q;
            return x;
        };
        auto halfway = [&](const std::string& all) {
            const std::string rest = all.substr((std::size_t)p);
            return !rest.empty() && rest[0] == '5' && rest.find_first_not_of('0', 1) == std::string::npos &&
                   all.compare(0, (std::size_t)p, digits) == 0;
        };
        std::string all;
        char near[96];
        const char* we = expansion(20, near, sizeof near, all);
        static thread_local char wide[1100];
        if (halfway(all)) we = expansion(1000, wide, sizeof wide, all);
        if (halfway(all)) {
            std::string up = digits;   // the digits rounded up (printf rounded this tie down, to even)
            int k = (int)up.size() - 1;
            while (k >= 0 && up[(std::size_t)k] == '9') up[(std::size_t)k--] = '0';
            int upExp = std::atoi(we + 1);
            if (k < 0) { up.insert(up.begin(), '1'); up.pop_back(); ++upExp; } else ++up[(std::size_t)k];
            std::string text = up.substr(0, 1) + "." + up.substr(1) + "e" + std::to_string(upExp);
            if (readsBack(text.c_str())) { digits = up; exp10 = upExp; }
        }
        break;
    }
    while (digits.size() > 1 && digits.back() == '0') digits.pop_back();
    std::string out = negative ? "-" : "";
    const int n = (int)digits.size();
    if (exp10 >= -5 && exp10 <= 15) {
        if (exp10 >= 0) {
            for (int i = 0; i <= exp10; ++i) out += i < n ? digits[(std::size_t)i] : '0';
            out += '.';
            if (n > exp10 + 1) out += digits.substr((std::size_t)exp10 + 1);
            else out += '0';
        } else {
            out += "0.";
            out += std::string((std::size_t)(-exp10 - 1), '0');
            out += digits;
        }
    } else {
        out += digits[0];
        if (n > 1) out += "." + digits.substr(1);
        out += "e" + std::to_string(exp10);
    }
    return out;
}

std::string Value::FormatNumber(float f) {
    if (std::isnan(f)) return "nan";
    if (std::isinf(f)) return f < 0 ? "-inf" : "inf";
    if (std::fabs(f) < 9.0e18f && f == static_cast<float>(static_cast<long long>(f)))
        return std::to_string(static_cast<long long>(f));
    std::string s = std::to_string(f);
    const std::size_t dot = s.find('.');
    if (dot != std::string::npos) {
        const std::size_t last = s.find_last_not_of('0');
        if (last > dot) s.erase(last + 1); else s.erase(dot);
    }
    return s;
}

} // namespace okayscript
// dup-allow-end
