// Behavior-tree values and the blackboard (okay::BtValue, okay::Blackboard): what a value reads as in each type, its text,
// conversions and comparisons. Kept apart from BehaviorTree.cpp so it needs no scene: the live object behind an object
// value comes from BtLiveObjectName and BtLiveObjectPosition, which BehaviorTree.cpp defines with the scene's instance
// table (and tests/okayscript_compare/interop/bt_value_compare.cpp with its own). The OkayScript port is
// okayscript/engine/ai/bt_value.okay. Our own code.
#include "okay/AI/BehaviorTree.hpp"
#include "okay/Core/NumberParse.hpp"
#include "okay/Core/StringUtil.hpp"

#include "BtText.hpp"

#include <algorithm>
#include <cctype>

namespace okay {

namespace btdetail {

bool ParseNumber(const std::string& s, float& out) {
    const std::string t = str::Trim(s);
    if (t.empty()) return false;
    // strtof on t.c_str(): the number, then what follows must be the end of the C string.
    float v = 0.0f;
    const std::size_t end = numparse::ReadFloat(t, v);
    if (end < t.size() && t[end] != '\0') return false;
    out = v;
    return true;
}
bool ParseVector(const std::string& s, Vec3& out) {
    std::string t = s;
    for (char& c : t) if (c == ',' || c == '(' || c == ')') c = ' ';
    numparse::StreamReader in(t);
    Vec3 v;
    in.Float(v.x); in.Float(v.y); in.Float(v.z);
    if (in.failed) return false;
    out = v;
    return true;
}
std::string NumText(float f) { return vs::VsValue::FormatNumber(f); }
std::string VecText(const Vec3& v) { return NumText(v.x) + " " + NumText(v.y) + " " + NumText(v.z); }

} // namespace btdetail

using btdetail::NumText;
using btdetail::ParseNumber;
using btdetail::ParseVector;
using str::Trim;
using btdetail::VecText;


float BtValue::AsNumber() const {
    switch (type) {
        case Type::Number: return number;
        case Type::Bool:   return boolean ? 1.0f : 0.0f;
        case Type::String: { float f = 0.0f; return ParseNumber(text, f) ? f : 0.0f; }
        case Type::Vector: return vector.Magnitude();
        case Type::Object: return IsSet() ? 1.0f : 0.0f;
    }
    return 0.0f;
}
bool BtValue::AsBool() const {
    switch (type) {
        case Type::Number: return number != 0.0f;
        case Type::Bool:   return boolean;
        case Type::String: { const std::string l = str::LowerAscii(Trim(text)); return !l.empty() && l != "0" && l != "false"; }
        case Type::Vector: return vector.x != 0.0f || vector.y != 0.0f || vector.z != 0.0f;
        case Type::Object: return IsSet();
    }
    return false;
}
std::string BtValue::AsString() const {
    switch (type) {
        case Type::Number: return NumText(number);
        case Type::Bool:   return boolean ? "true" : "false";
        case Type::String: return text;
        case Type::Vector: return VecText(vector);
        case Type::Object: {
            std::string name;
            if (objectId != 0 && BtLiveObjectName(objectId, name)) return name;
            return text;
        }
    }
    return {};
}
Vec3 BtValue::AsVector() const {
    switch (type) {
        case Type::Vector: return vector;
        case Type::Number: return Vec3{number, number, number};
        case Type::String: { Vec3 v; return ParseVector(text, v) ? v : Vec3{0, 0, 0}; }
        case Type::Object: {
            Vec3 p{0, 0, 0};
            return objectId != 0 && BtLiveObjectPosition(objectId, p) ? p : Vec3{0, 0, 0};
        }
        default: return Vec3{0, 0, 0};
    }
}
bool BtValue::operator==(const BtValue& o) const {
    if (type != o.type) return AsString() == o.AsString();
    switch (type) {
        case Type::Number: return number == o.number;
        case Type::Bool:   return boolean == o.boolean;
        case Type::String: return text == o.text;
        case Type::Vector: return vector.x == o.vector.x && vector.y == o.vector.y && vector.z == o.vector.z;
        case Type::Object: return (objectId != 0 && o.objectId != 0) ? objectId == o.objectId : AsString() == o.AsString();
    }
    return false;
}
std::string BtValue::ToText() const {
    switch (type) {
        case Type::Bool: return boolean ? "1" : "0";
        case Type::Object: return text;
        default: return AsString();
    }
}
BtValue BtValue::FromText(Type type, const std::string& s) {
    switch (type) {
        case Type::Number: { float f = 0.0f; ParseNumber(s, f); return Number(f); }
        case Type::Bool: { const std::string l = str::LowerAscii(Trim(s)); return Bool(l == "1" || l == "true" || l == "yes" || l == "on"); }
        case Type::String: return String(s);
        case Type::Vector: { Vec3 v{0, 0, 0}; ParseVector(s, v); return Vector(v); }
        case Type::Object: return Object(Trim(s));
    }
    return {};
}
BtValue BtValue::Infer(const std::string& s) {
    const std::string t = Trim(s);
    float f = 0.0f;
    if (ParseNumber(t, f)) return Number(f);
    const std::string l = str::LowerAscii(t);
    if (l == "true" || l == "false") return Bool(l == "true");
    Vec3 v;
    if (t.find(' ') != std::string::npos && ParseVector(t, v)) return Vector(v);
    return String(s);
}
BtValue BtValue::Converted(const BtValue& v) const {
    if (v.type == type) return v;
    switch (type) {
        case Type::Number: return Number(v.AsNumber());
        case Type::Bool:   return Bool(v.AsBool());
        case Type::String: return String(v.AsString());
        case Type::Vector: return Vector(v.AsVector());
        case Type::Object: return Object(v.AsString(), v.type == Type::Object ? v.objectId : 0);
    }
    return v;
}
const char* BtValue::TypeName(Type t) {
    switch (t) {
        case Type::Number: return "number";
        case Type::Bool:   return "bool";
        case Type::String: return "string";
        case Type::Vector: return "vector";
        case Type::Object: return "object";
    }
    return "number";
}
bool BtValue::TypeFromName(const std::string& n, Type& out) {
    const std::string l = str::LowerAscii(Trim(n));
    if (l == "number" || l == "float" || l == "int") { out = Type::Number; return true; }
    if (l == "bool" || l == "boolean") { out = Type::Bool; return true; }
    if (l == "string" || l == "text") { out = Type::String; return true; }
    if (l == "vector" || l == "vec3" || l == "position") { out = Type::Vector; return true; }
    if (l == "object" || l == "gameobject") { out = Type::Object; return true; }
    return false;
}

// ---------------------------------------------------------------------------
// Blackboard
// ---------------------------------------------------------------------------
const BtValue* Blackboard::Find(const std::string& name) const {
    for (const Entry& e : m_entries) if (e.name == name) return &e.value;
    return nullptr;
}
BtValue* Blackboard::Find(const std::string& name) {
    for (Entry& e : m_entries) if (e.name == name) return &e.value;
    return nullptr;
}
void Blackboard::Set(const std::string& name, const BtValue& v) {
    if (name.empty()) return;
    ++m_version;
    if (BtValue* cur = Find(name)) { *cur = cur->Converted(v); return; }
    m_entries.push_back({name, v});
}
void Blackboard::Declare(const std::string& name, const BtValue& def) {
    if (name.empty()) return;
    ++m_version;
    if (BtValue* cur = Find(name)) { *cur = def; return; }
    m_entries.push_back({name, def});
}
void Blackboard::Remove(const std::string& name) {
    ++m_version;
    m_entries.erase(std::remove_if(m_entries.begin(), m_entries.end(), [&](const Entry& e) { return e.name == name; }), m_entries.end());
}
float Blackboard::GetNumber(const std::string& name, float fallback) const { const BtValue* v = Find(name); return v ? v->AsNumber() : fallback; }
bool Blackboard::GetBool(const std::string& name, bool fallback) const { const BtValue* v = Find(name); return v ? v->AsBool() : fallback; }
std::string Blackboard::GetString(const std::string& name, const std::string& fallback) const { const BtValue* v = Find(name); return v ? v->AsString() : fallback; }
Vec3 Blackboard::GetVector(const std::string& name, const Vec3& fallback) const { const BtValue* v = Find(name); return v ? v->AsVector() : fallback; }

} // namespace okay
