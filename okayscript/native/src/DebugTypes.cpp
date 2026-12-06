// The program's types for debuggers (DebugTypes.hpp). Our own code.
#include "DebugTypes.hpp"

namespace okayscript {
namespace native {

namespace {
// DW_ATE_ encodings (DWARF 5 table 7.11)
const int kBoolean = 0x02, kFloat = 0x04, kSigned = 0x05, kSignedChar = 0x06, kUnsigned = 0x07, kUnsignedChar = 0x08,
          kUtf = 0x10;
using DT = okaycodegen::DebugType;
}  // namespace

int DebugTypeTable::Add(const DT& t) {
    out_.push_back(t);
    return static_cast<int>(out_.size() - 1);
}

int DebugTypeTable::Base(const std::string& name, int size, int encoding) {
    auto it = bases_.find(name);
    if (it != bases_.end()) return it->second;
    DT t;
    t.kind = DT::Kind::Base;
    t.name = name;
    t.size = size;
    t.encoding = encoding;
    return bases_[name] = Add(t);
}

int DebugTypeTable::PointerTo(int elem) {
    DT t;
    t.kind = DT::Kind::Pointer;
    t.size = 8;
    t.elem = elem;
    return Add(t);
}

int DebugTypeTable::Pair(const std::string& name, int first, const std::string& firstName, int second,
                         const std::string& secondName) {
    DT t;
    t.kind = DT::Kind::Struct;
    t.name = name;
    t.size = 16;
    t.members.push_back({firstName, first, 0});
    t.members.push_back({secondName, second, 8});
    return Add(t);
}

int DebugTypeTable::Of(const Type* t) {
    if (!t) return -1;
    auto it = memo_.find(t);
    if (it != memo_.end()) return it->second;
    int idx = -1;
    switch (t->kind) {
    case Type::Kind::Int:
        idx = Base(t->name, t->size,
                   t->size == 1 ? (t->isSigned ? kSignedChar : kUnsignedChar) : (t->isSigned ? kSigned : kUnsigned));
        break;
    case Type::Kind::Bool: idx = Base("bool", 1, kBoolean); break;
    case Type::Kind::Char: idx = Base("char", 4, kUtf); break;
    case Type::Kind::Float: idx = Base(t->name, t->size, kFloat); break;
    case Type::Kind::Ptr: {
        // reserved first: a struct that points at itself refers back to this entry
        idx = PointerTo(-1);
        memo_[t] = idx;
        const int elem = t->elem && t->elem->kind != Type::Kind::Void ? Of(t->elem) : -1;
        out_[static_cast<std::size_t>(idx)].elem = elem;
        break;
    }
    case Type::Kind::CFunc: idx = PointerTo(-1); break;
    case Type::Kind::Array: {
        DT a;
        a.kind = DT::Kind::Array;
        a.count = t->count;
        a.size = t->size;
        idx = Add(a);
        memo_[t] = idx;
        const int elem = Of(t->elem);
        out_[static_cast<std::size_t>(idx)].elem = elem;
        break;
    }
    case Type::Kind::Str:
    case Type::Kind::Slice: {
        const int byte = Base("unsigned char", 1, kUnsignedChar);
        const int elem = t->kind == Type::Kind::Str ? byte : Of(t->elem);
        idx = Pair(t->name, PointerTo(elem), "data", Base("long", 8, kSigned), "length");
        break;
    }
    case Type::Kind::Func: idx = Pair(t->name, PointerTo(-1), "code", PointerTo(-1), "env"); break;
    case Type::Kind::Iface: idx = Pair(t->name, PointerTo(-1), "data", PointerTo(-1), "vtable"); break;
    case Type::Kind::Weak: idx = Of(t->elem); break;
    case Type::Kind::Struct: {
        if (t->structId < 0) break;
        const StructInfo& s = P.structs[static_cast<std::size_t>(t->structId)];
        DT st;
        st.kind = DT::Kind::Struct;
        st.name = s.name;
        st.size = s.isClass ? s.objSize : t->size;
        int sidx = Add(st);
        int ptr = -1;
        if (s.isClass) {  // the value is the object's address
            ptr = PointerTo(sidx);
            memo_[t] = ptr;
        } else {
            memo_[t] = sidx;
        }
        std::vector<DT::Member> members;
        if (s.isClass) {
            const int word = Base("long", 8, kSigned);
            members.push_back({"$strong", Base("int", 4, kSigned), 0});
            members.push_back({"$weak", Base("int", 4, kSigned), 4});
            members.push_back({"$busy", word, 8});
        }
        for (const FieldInfo& f : s.fields) members.push_back({f.name, Of(f.type), f.offset});
        out_[static_cast<std::size_t>(sidx)].members = std::move(members);
        idx = s.isClass ? ptr : sidx;
        break;
    }
    case Type::Kind::Enum: {
        if (t->enumId < 0) break;
        const EnumInfo& e = P.enums[static_cast<std::size_t>(t->enumId)];
        DT en;
        en.kind = DT::Kind::Enum;
        en.name = e.name;
        en.size = e.tagType ? e.tagType->size : t->size;
        for (const VariantInfo& v : e.variants) en.enumerators.push_back({v.name, static_cast<std::int64_t>(v.value)});
        if (!t->payload) {
            idx = Add(en);
            memo_[t] = idx;
            out_[static_cast<std::size_t>(idx)].elem = Of(e.tagType);
            break;
        }
        // with data: a union of the tag and one struct per case that has data (offsets from the enum's start)
        DT u;
        u.kind = DT::Kind::Union;
        u.name = e.name;
        u.size = t->size;
        idx = Add(u);
        memo_[t] = idx;
        en.name = e.name + ".Case";
        const int tag = Add(en);
        out_[static_cast<std::size_t>(tag)].elem = Of(e.tagType);
        std::vector<DT::Member> members;
        members.push_back({"tag", tag, 0});
        for (const VariantInfo& v : e.variants) {
            if (v.fields.empty()) continue;
            DT c;
            c.kind = DT::Kind::Struct;
            c.name = e.name + "." + v.name;
            c.size = t->size;
            const int cidx = Add(c);
            std::vector<DT::Member> fields;
            for (const FieldInfo& f : v.fields) fields.push_back({f.name, Of(f.type), f.offset});
            out_[static_cast<std::size_t>(cidx)].members = std::move(fields);
            members.push_back({v.name, cidx, 0});
        }
        out_[static_cast<std::size_t>(idx)].members = std::move(members);
        break;
    }
    default: break;  // void, a type parameter
    }
    memo_[t] = idx;
    return idx;
}

}  // namespace native
}  // namespace okayscript
