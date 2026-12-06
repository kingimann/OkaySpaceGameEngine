// The DWARF 5 .debug_abbrev and .debug_info sections (obj/debug_info.hpp). Written from the DWARF Debugging Information
// Format, version 5 (the sections named in the header; the tag, attribute and form numbers from its tables 7.3, 7.5.4 and
// 7.6). Our own code.
#include "obj/debug_info.hpp"

#include <algorithm>
#include <cstddef>
#include <map>
#include <set>

namespace okaycodegen {

namespace {

using Bytes = std::vector<unsigned char>;

void uleb(Bytes& o, std::uint64_t v) {
    do {
        unsigned char b = v & 0x7f;
        v >>= 7;
        if (v) b |= 0x80;
        o.push_back(b);
    } while (v);
}

void sleb(Bytes& o, std::int64_t v) {
    for (;;) {
        unsigned char b = static_cast<unsigned char>(v & 0x7f);
        v >>= 7;  // arithmetic: the sign is kept
        const bool done = (v == 0 && !(b & 0x40)) || (v == -1 && (b & 0x40));
        if (!done) b |= 0x80;
        o.push_back(b);
        if (done) return;
    }
}

void put(Bytes& o, std::uint64_t v, int n) {
    for (int i = 0; i < n; ++i) o.push_back(static_cast<unsigned char>(v >> (8 * i)));
}

void patch(Bytes& o, std::size_t at, std::uint64_t v, int n) {
    for (int i = 0; i < n; ++i) o[at + static_cast<std::size_t>(i)] = static_cast<unsigned char>(v >> (8 * i));
}

void str(Bytes& o, const std::string& s) {
    o.insert(o.end(), s.begin(), s.end());
    o.push_back(0);
}

// Tags (DWARF 5 table 7.3), attributes (7.5.4), forms (7.6).
enum : unsigned {
    TagArray = 0x01, TagEnum = 0x04, TagParam = 0x05, TagMember = 0x0d, TagPointer = 0x0f, TagCompileUnit = 0x11,
    TagStruct = 0x13, TagUnion = 0x17, TagSubrange = 0x21, TagBase = 0x24, TagEnumerator = 0x28, TagSubprogram = 0x2e,
    TagVariable = 0x34
};
enum : unsigned {
    AtLocation = 0x02, AtName = 0x03, AtByteSize = 0x0b, AtStmtList = 0x10, AtLowPc = 0x11, AtHighPc = 0x12,
    AtLanguage = 0x13, AtCompDir = 0x1b, AtConstValue = 0x1c, AtProducer = 0x25, AtCount = 0x37,
    AtMemberLocation = 0x38, AtDeclFile = 0x3a, AtDeclLine = 0x3b, AtEncoding = 0x3e, AtExternal = 0x3f,
    AtFrameBase = 0x40, AtType = 0x49
};
enum : unsigned {
    FormAddr = 0x01, FormData2 = 0x05, FormData4 = 0x06, FormData8 = 0x07, FormString = 0x08, FormData1 = 0x0b,
    FormSdata = 0x0d, FormUdata = 0x0f, FormRef4 = 0x13, FormSecOffset = 0x17, FormExprloc = 0x18,
    FormFlagPresent = 0x19
};

// Our abbreviation codes, one per shape of entry.
enum : unsigned {
    AbCompileUnit = 1, AbBase, AbStruct, AbUnion, AbMember, AbPointer, AbPointerVoid, AbArray, AbSubrange, AbEnum,
    AbEnumerator, AbSubprogram, AbParam, AbParamNoLoc, AbVar, AbVarNoLoc, AbParamList, AbVarList
};

struct AbbrevDef {
    unsigned code, tag;
    bool children;
    std::vector<std::pair<unsigned, unsigned>> attrs;
};

const std::vector<AbbrevDef>& Abbrevs() {
    static const std::vector<AbbrevDef> defs = {
        {AbCompileUnit, TagCompileUnit, true,
         {{AtProducer, FormString}, {AtLanguage, FormData2}, {AtName, FormString}, {AtCompDir, FormString},
          {AtLowPc, FormAddr}, {AtHighPc, FormData8}, {AtStmtList, FormSecOffset}}},
        {AbBase, TagBase, false, {{AtName, FormString}, {AtByteSize, FormData4}, {AtEncoding, FormData1}}},
        {AbStruct, TagStruct, true, {{AtName, FormString}, {AtByteSize, FormData4}}},
        {AbUnion, TagUnion, true, {{AtName, FormString}, {AtByteSize, FormData4}}},
        {AbMember, TagMember, false, {{AtName, FormString}, {AtType, FormRef4}, {AtMemberLocation, FormData4}}},
        {AbPointer, TagPointer, false, {{AtByteSize, FormData1}, {AtType, FormRef4}}},
        {AbPointerVoid, TagPointer, false, {{AtByteSize, FormData1}}},
        {AbArray, TagArray, true, {{AtType, FormRef4}}},
        {AbSubrange, TagSubrange, false, {{AtCount, FormUdata}}},
        {AbEnum, TagEnum, true, {{AtName, FormString}, {AtByteSize, FormData4}, {AtType, FormRef4}}},
        {AbEnumerator, TagEnumerator, false, {{AtName, FormString}, {AtConstValue, FormSdata}}},
        {AbSubprogram, TagSubprogram, true,
         {{AtName, FormString}, {AtLowPc, FormAddr}, {AtHighPc, FormData8}, {AtFrameBase, FormExprloc},
          {AtDeclFile, FormUdata}, {AtDeclLine, FormUdata}, {AtExternal, FormFlagPresent}}},
        {AbParam, TagParam, false, {{AtName, FormString}, {AtType, FormRef4}, {AtLocation, FormExprloc}, {AtDeclLine, FormUdata}}},
        {AbParamNoLoc, TagParam, false, {{AtName, FormString}, {AtType, FormRef4}, {AtDeclLine, FormUdata}}},
        {AbVar, TagVariable, false, {{AtName, FormString}, {AtType, FormRef4}, {AtLocation, FormExprloc}, {AtDeclLine, FormUdata}}},
        {AbVarNoLoc, TagVariable, false, {{AtName, FormString}, {AtType, FormRef4}, {AtDeclLine, FormUdata}}},
        // a location that holds over part of the function only: an offset into .debug_loclists (section 7.29)
        {AbParamList, TagParam, false, {{AtName, FormString}, {AtType, FormRef4}, {AtLocation, FormSecOffset}, {AtDeclLine, FormUdata}}},
        {AbVarList, TagVariable, false, {{AtName, FormString}, {AtType, FormRef4}, {AtLocation, FormSecOffset}, {AtDeclLine, FormUdata}}},
    };
    return defs;
}

}  // namespace

void dwarfOpReg(std::vector<unsigned char>& e, int r) {
    if (r < 32) {
        e.push_back(static_cast<unsigned char>(0x50 + r));  // DW_OP_reg0..31
    } else {
        e.push_back(0x90);  // DW_OP_regx
        uleb(e, static_cast<std::uint64_t>(r));
    }
}

void dwarfOpBreg(std::vector<unsigned char>& e, int r, std::int64_t offset) {
    if (r < 32) {
        e.push_back(static_cast<unsigned char>(0x70 + r));  // DW_OP_breg0..31
    } else {
        e.push_back(0x92);  // DW_OP_bregx
        uleb(e, static_cast<std::uint64_t>(r));
    }
    sleb(e, offset);
}

void dwarfOpFbreg(std::vector<unsigned char>& e, std::int64_t offset) {
    e.push_back(0x91);  // DW_OP_fbreg
    sleb(e, offset);
}

void dwarfOpDeref(std::vector<unsigned char>& e) { e.push_back(0x06); }

void recordDebugFunction(Image& im, const Function& f, std::size_t start, const std::vector<int>& localOff,
                         const RegHomes& homes, const DebugFrameMap& map) {
    Image::DebugFunc df;
    df.name = f.debugName.empty() ? f.name : f.debugName;
    df.start = start;
    df.end = im.bytes.size();
    df.file = f.debugFile;
    df.line = f.debugLine;
    df.result = f.debugResult;
    dwarfOpBreg(df.frameBase, map.frameReg, 0);
    std::set<int> seen;
    std::map<int, int> localAt;  // the value a Local makes -> its place from the frame base
    std::size_t k = 0;
    auto see = [&](const Operand& o) {
        if (o.kind == Operand::Kind::Reg) seen.insert(o.reg);
    };
    for (const Block& b : f.blocks)
        for (const Inst& in : b.code) {
            if (in.dst >= 0) seen.insert(in.dst);
            see(in.a);
            see(in.b);
            for (const Operand& o : in.args) see(o);
            for (const Operand& o : in.memArgs) see(o);
            for (const Operand& o : in.fpArgs) see(o);
            if (in.op == Inst::Op::Local && k < localOff.size()) localAt[in.dst] = localOff[k++];
        }
    for (int i = 0; i < f.params; ++i) seen.insert(i);
    for (int r : f.fpParams) seen.insert(r);
    const std::vector<char> vec = vectorRegs(f);
    const auto ep = im.labels.find(f.name + "_epilogue");
    const std::size_t epilogueAt = ep != im.labels.end() ? ep->second : im.bytes.size();
    for (const DebugVar& v : f.debugVars) {
        Image::DebugVarLoc d;
        d.name = v.name;
        d.type = v.type;
        d.param = v.param;
        d.line = v.line;
        const int r = v.reg;
        const bool vector = r >= 0 && static_cast<std::size_t>(r) < vec.size() && vec[static_cast<std::size_t>(r)];
        if (r >= 0 && seen.count(r) && !vector) {
            auto local = localAt.find(r);
            const int ireg = map.intReg(r), freg = map.fpReg(r);
            if (v.indirect && local != localAt.end()) {
                dwarfOpFbreg(d.loc, local->second);
            } else if (ireg >= 0 || freg >= 0) {
                if (ireg >= 0) {
                    if (v.indirect) dwarfOpBreg(d.loc, ireg, 0);
                    else dwarfOpReg(d.loc, ireg);
                } else if (!v.indirect) {
                    dwarfOpReg(d.loc, freg);
                }
                // A home register holds the value only over its live interval (the allocator gives the register to
                // other values outside it): the location is a list with that one range, from the instruction that
                // starts the interval (the function's start for a parameter) to the end of the one that ends it.
                const std::size_t ri = static_cast<std::size_t>(r);
                const int b = ri < homes.liveBegin.size() ? homes.liveBegin[ri] : -2;
                const int e = ri < homes.liveEnd.size() ? homes.liveEnd[ri] : -2;
                if (b < -1 || e < 0 || static_cast<std::size_t>(e) >= im.instStarts.size()) {
                    d.loc.clear();
                } else {
                    const bool param = r < f.params || std::find(f.fpParams.begin(), f.fpParams.end(), r) != f.fpParams.end();
                    d.from = param || b <= 0 ? start : im.instStarts[static_cast<std::size_t>(b)];
                    d.to = static_cast<std::size_t>(e) + 1 < im.instStarts.size() ? im.instStarts[static_cast<std::size_t>(e) + 1]
                                                                              : epilogueAt;
                    if (d.to <= d.from) d.loc.clear();
                }
            } else {
                dwarfOpFbreg(d.loc, map.slot(r));
                if (v.indirect) dwarfOpDeref(d.loc);
            }
        }
        df.vars.push_back(std::move(d));
    }
    im.debugFuncs.push_back(std::move(df));
}

DebugInfoSections writeDebugInfo(const Image& im, const std::vector<std::string>& files, std::size_t codeEnd,
                                 std::uint64_t payloadAddress) {
    DebugInfoSections out;
    if (im.debugFuncs.empty()) return out;
    for (const AbbrevDef& a : Abbrevs()) {
        uleb(out.abbrev, a.code);
        uleb(out.abbrev, a.tag);
        out.abbrev.push_back(a.children ? 1 : 0);  // DW_CHILDREN_yes / no
        for (const auto& at : a.attrs) {
            uleb(out.abbrev, at.first);
            uleb(out.abbrev, at.second);
        }
        out.abbrev.push_back(0);
        out.abbrev.push_back(0);
    }
    out.abbrev.push_back(0);

    // .debug_loclists (section 7.29): unit_length, version 5, address size 8, segment selector size 0, no offset
    // array; then the lists, written as the variables need them
    Bytes& ll = out.loclists;
    put(ll, 0, 4);
    put(ll, 5, 2);
    ll.push_back(8);
    ll.push_back(0);
    put(ll, 0, 4);
    bool anyList = false;

    Bytes& o = out.info;
    // the unit header (section 7.5.1.1): unit_length, version 5, DW_UT_compile, address size 8, abbreviation offset 0
    put(o, 0, 4);
    put(o, 5, 2);
    o.push_back(0x01);
    o.push_back(8);
    put(o, 0, 4);
    // the compile unit
    uleb(o, AbCompileUnit);
    str(o, "okayscript (OkayCodegen)");
    put(o, 0x0c, 2);  // DW_LANG_C99: a debugger prints structs, arrays and enums as C does
    str(o, files.empty() ? std::string("program") : files[0]);
    str(o, ".");
    put(o, payloadAddress, 8);
    put(o, codeEnd, 8);
    put(o, 0, 4);  // .debug_line at offset 0

    // types first; a reference to a type not yet written is filled in once every type has its offset
    const std::vector<DebugType>& types = im.debugTypes;
    std::vector<std::uint32_t> typeOff(types.size(), 0);
    std::vector<std::pair<std::size_t, int>> refs;  // (place of a ref4, type index)
    auto ref = [&](int t) {
        refs.push_back({o.size(), t});
        put(o, 0, 4);
    };
    auto valid = [&](int t) { return t >= 0 && static_cast<std::size_t>(t) < types.size(); };
    for (std::size_t i = 0; i < types.size(); ++i) {
        const DebugType& t = types[i];
        typeOff[i] = static_cast<std::uint32_t>(o.size());
        switch (t.kind) {
        case DebugType::Kind::Base:
            uleb(o, AbBase);
            str(o, t.name);
            put(o, static_cast<std::uint64_t>(t.size), 4);
            o.push_back(static_cast<unsigned char>(t.encoding));
            break;
        case DebugType::Kind::Struct:
        case DebugType::Kind::Union:
            uleb(o, t.kind == DebugType::Kind::Struct ? AbStruct : AbUnion);
            str(o, t.name);
            put(o, static_cast<std::uint64_t>(t.size), 4);
            for (const DebugType::Member& m : t.members) {
                if (!valid(m.type)) continue;
                uleb(o, AbMember);
                str(o, m.name);
                ref(m.type);
                put(o, static_cast<std::uint64_t>(m.offset), 4);
            }
            o.push_back(0);
            break;
        case DebugType::Kind::Pointer:
            if (valid(t.elem)) {
                uleb(o, AbPointer);
                o.push_back(8);
                ref(t.elem);
            } else {
                uleb(o, AbPointerVoid);
                o.push_back(8);
            }
            break;
        case DebugType::Kind::Array:
            if (!valid(t.elem)) {  // an array of nothing a debugger can show: bytes
                uleb(o, AbPointerVoid);
                o.push_back(8);
                break;
            }
            uleb(o, AbArray);
            ref(t.elem);
            uleb(o, AbSubrange);
            uleb(o, static_cast<std::uint64_t>(t.count < 0 ? 0 : t.count));
            o.push_back(0);
            break;
        case DebugType::Kind::Enum:
            uleb(o, AbEnum);
            str(o, t.name);
            put(o, static_cast<std::uint64_t>(t.size), 4);
            ref(valid(t.elem) ? t.elem : 0);
            for (const auto& e : t.enumerators) {
                uleb(o, AbEnumerator);
                str(o, e.first);
                sleb(o, e.second);
            }
            o.push_back(0);
            break;
        }
    }
    for (const auto& r : refs) patch(o, r.first, valid(r.second) ? typeOff[static_cast<std::size_t>(r.second)] : 0, 4);

    for (const Image::DebugFunc& f : im.debugFuncs) {
        uleb(o, AbSubprogram);
        str(o, f.name);
        put(o, payloadAddress + f.start, 8);
        put(o, f.end - f.start, 8);
        uleb(o, f.frameBase.size());
        o.insert(o.end(), f.frameBase.begin(), f.frameBase.end());
        uleb(o, static_cast<std::uint64_t>(f.file < 0 ? 0 : f.file));
        uleb(o, static_cast<std::uint64_t>(f.line < 0 ? 0 : f.line));
        for (const Image::DebugVarLoc& v : f.vars) {
            if (!valid(v.type)) continue;
            const bool loc = !v.loc.empty();
            const bool list = loc && v.to > v.from;
            if (list) {
                uleb(o, v.param ? AbParamList : AbVarList);
                str(o, v.name);
                put(o, typeOff[static_cast<std::size_t>(v.type)], 4);
                put(o, ll.size(), 4);
                // one DW_LLE_start_length entry (address, length, the expression), then DW_LLE_end_of_list
                ll.push_back(0x08);
                put(ll, payloadAddress + v.from, 8);
                uleb(ll, v.to - v.from);
                uleb(ll, v.loc.size());
                ll.insert(ll.end(), v.loc.begin(), v.loc.end());
                ll.push_back(0x00);
                anyList = true;
                uleb(o, static_cast<std::uint64_t>(v.line < 0 ? 0 : v.line));
                continue;
            }
            uleb(o, v.param ? (loc ? AbParam : AbParamNoLoc) : (loc ? AbVar : AbVarNoLoc));
            str(o, v.name);
            put(o, typeOff[static_cast<std::size_t>(v.type)], 4);
            if (loc) {
                uleb(o, v.loc.size());
                o.insert(o.end(), v.loc.begin(), v.loc.end());
            }
            uleb(o, static_cast<std::uint64_t>(v.line < 0 ? 0 : v.line));
        }
        o.push_back(0);
    }
    o.push_back(0);  // the end of the compile unit's children
    patch(o, 0, o.size() - 4, 4);
    if (anyList) patch(ll, 0, ll.size() - 4, 4);
    else ll.clear();
    return out;
}

}  // namespace okaycodegen
