// The PDB writer (obj/pdb.hpp). Written from Microsoft's published descriptions of the format and the LLVM project's
// documentation pages about it (named in pdb.hpp); our own code.
#include "obj/pdb.hpp"

#include <algorithm>
#include <cstring>
#include <map>

namespace okaycodegen {

namespace {

using Bytes = std::vector<unsigned char>;

void put8(Bytes& o, unsigned v) { o.push_back(static_cast<unsigned char>(v)); }
void put16(Bytes& o, std::uint32_t v) {
    o.push_back(static_cast<unsigned char>(v));
    o.push_back(static_cast<unsigned char>(v >> 8));
}
void put32(Bytes& o, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) o.push_back(static_cast<unsigned char>(v >> (8 * i)));
}
void put64(Bytes& o, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) o.push_back(static_cast<unsigned char>(v >> (8 * i)));
}
void set32(Bytes& o, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) o[at + static_cast<std::size_t>(i)] = static_cast<unsigned char>(v >> (8 * i));
}
void set16(Bytes& o, std::size_t at, std::uint32_t v) {
    o[at] = static_cast<unsigned char>(v);
    o[at + 1] = static_cast<unsigned char>(v >> 8);
}
void putStr(Bytes& o, const std::string& s) {
    o.insert(o.end(), s.begin(), s.end());
    o.push_back(0);
}
void pad4(Bytes& o) {
    while (o.size() % 4) o.push_back(0);
}
std::uint32_t get32(const Bytes& b, std::size_t at) {
    std::uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(b[at + static_cast<std::size_t>(i)]) << (8 * i);
    return v;
}

// ---- Streams. The fixed ones first (0 to 4 are fixed by the format); the rest are ours, named in DBI and the PDB info
// stream.
enum : std::uint16_t {
    kStreamOldDirectory = 0, kStreamPdb = 1, kStreamTpi = 2, kStreamDbi = 3, kStreamIpi = 4, kStreamNames = 5,
    kStreamTpiHash = 6, kStreamSectionHeaders = 7, kStreamGlobals = 8, kStreamPublics = 9, kStreamSymbols = 10,
    kStreamModule = 11, kStreamCount = 12
};
constexpr std::uint16_t kNoStream = 0xFFFF;
constexpr std::uint32_t kBlock = 4096;

// ---- CodeView numbers (the record kinds and simple type indexes of the format).
enum : std::uint16_t {
    S_END = 0x0006, S_FRAMEPROC = 0x1012, S_OBJNAME = 0x1101, S_PUB32 = 0x110E, S_GPROC32 = 0x1110,
    S_PROCREF = 0x1125, S_COMPILE3 = 0x113C, S_LOCAL = 0x113E, S_DEFRANGE_REGISTER = 0x1141,
    S_DEFRANGE_REGISTER_REL = 0x1145
};
enum : std::uint16_t {
    LF_POINTER = 0x1002, LF_PROCEDURE = 0x1008, LF_ARGLIST = 0x1201, LF_FIELDLIST = 0x1203, LF_ENUMERATE = 0x1502,
    LF_ARRAY = 0x1503, LF_STRUCTURE = 0x1505, LF_UNION = 0x1506, LF_ENUM = 0x1507, LF_MEMBER = 0x150D,
    LF_CHAR = 0x8000, LF_SHORT = 0x8001, LF_USHORT = 0x8002, LF_LONG = 0x8003, LF_ULONG = 0x8004,
    LF_QUADWORD = 0x8009, LF_UQUADWORD = 0x800A
};
enum : std::uint32_t {
    T_NOTYPE = 0x0000, T_VOID = 0x0003, T_CHAR = 0x0010, T_UCHAR = 0x0020, T_BOOL08 = 0x0030, T_REAL32 = 0x0040,
    T_REAL64 = 0x0041, T_INT1 = 0x0068, T_UINT1 = 0x0069, T_INT2 = 0x0072, T_UINT2 = 0x0073, T_INT4 = 0x0074,
    T_UINT4 = 0x0075, T_INT8 = 0x0076, T_UINT8 = 0x0077, T_CHAR16 = 0x007A, T_CHAR32 = 0x007B, T_UQUAD = 0x0023,
    T_64PVOID = 0x0603
};
constexpr std::uint32_t kFirstType = 0x1000;
constexpr std::uint16_t kPropForwardRef = 0x0080;
constexpr std::uint16_t kCvAmd64Rbp = 334;
constexpr std::uint32_t kTpiBuckets = 0x3FFFF;

// The AMD64 CodeView register of a DWARF register number (System V psABI numbering: rax 0, rdx 1, rcx 2, rbx 3, rsi 4,
// rdi 5, rbp 6, rsp 7, r8-r15 8-15, xmm0-xmm15 17-32), or 0 when there is none. CodeView numbers xmm8-xmm15 apart from
// xmm0-xmm7 (XMM0 154, XMM8 252). A float in an xmm register is named by the whole register, as clang-cl's PDBs do (the
// low part, XMMnL, is not known to every reader: LLVM's tools print it as unknown).
std::uint16_t cvRegOfDwarf(int d) {
    static const std::uint16_t gp[8] = {328, 331, 330, 329, 332, 333, 334, 335};  // RAX RDX RCX RBX RSI RDI RBP RSP
    if (d >= 0 && d < 8) return gp[d];
    if (d >= 8 && d < 16) return static_cast<std::uint16_t>(336 + (d - 8));  // R8-R15
    if (d >= 17 && d <= 24) return static_cast<std::uint16_t>(154 + (d - 17));  // XMM0-XMM7
    if (d >= 25 && d <= 32) return static_cast<std::uint16_t>(252 + (d - 25));  // XMM8-XMM15
    return 0;
}

// A location expression of the selector's (obj/debug_info.hpp: DW_OP_reg*, DW_OP_regx, DW_OP_breg*, DW_OP_bregx,
// DW_OP_fbreg, then maybe DW_OP_deref) read back: a register, or memory at a register plus an offset; `deref` when the
// address itself is in memory there (CodeView has no record for that).
struct Place {
    enum Kind { None, Reg, Mem } kind = None;
    int dwarfReg = -1;
    std::int64_t offset = 0;
    bool deref = false;
};

Place readPlace(const std::vector<unsigned char>& e, int frameDwarfReg) {
    Place p;
    std::size_t i = 0;
    auto uleb = [&]() {
        std::uint64_t v = 0;
        int shift = 0;
        while (i < e.size()) {
            const unsigned char b = e[i++];
            v |= static_cast<std::uint64_t>(b & 0x7f) << shift;
            shift += 7;
            if (!(b & 0x80)) break;
        }
        return v;
    };
    auto sleb = [&]() {
        std::int64_t v = 0;
        int shift = 0;
        unsigned char b = 0;
        while (i < e.size()) {
            b = e[i++];
            v |= static_cast<std::int64_t>(b & 0x7f) << shift;
            shift += 7;
            if (!(b & 0x80)) break;
        }
        if (shift < 64 && (b & 0x40)) v |= -(static_cast<std::int64_t>(1) << shift);
        return v;
    };
    if (e.empty()) return p;
    const unsigned char op = e[i++];
    if (op >= 0x50 && op <= 0x6f) {
        p.kind = Place::Reg;
        p.dwarfReg = op - 0x50;
    } else if (op == 0x90) {
        p.kind = Place::Reg;
        p.dwarfReg = static_cast<int>(uleb());
    } else if (op >= 0x70 && op <= 0x8f) {
        p.kind = Place::Mem;
        p.dwarfReg = op - 0x70;
        p.offset = sleb();
    } else if (op == 0x92) {
        p.kind = Place::Mem;
        p.dwarfReg = static_cast<int>(uleb());
        p.offset = sleb();
    } else if (op == 0x91) {
        p.kind = Place::Mem;
        p.dwarfReg = frameDwarfReg;
        p.offset = sleb();
    } else {
        return Place();
    }
    if (i < e.size() && e[i] == 0x06) {
        p.deref = true;
        ++i;
    }
    if (i != e.size()) return Place();
    return p;
}

// A CodeView record: a 16-bit length (of what follows it), the kind, the fields, then padding to 4 bytes (zeros in
// symbol streams; LF_PAD bytes, 0xF0 plus the bytes left, in type records).
Bytes record(std::uint16_t kind, const Bytes& fields, bool typePad) {
    Bytes r;
    put16(r, 0);
    put16(r, kind);
    r.insert(r.end(), fields.begin(), fields.end());
    while (r.size() % 4) {
        if (typePad) put8(r, 0xF0u + static_cast<unsigned>(4 - r.size() % 4));
        else put8(r, 0);
    }
    set16(r, 0, static_cast<std::uint32_t>(r.size() - 2));
    return r;
}

// A numeric leaf: a value below 0x8000 as itself, else a kind and the value.
void numericUnsigned(Bytes& o, std::uint64_t v) {
    if (v < 0x8000) {
        put16(o, static_cast<std::uint32_t>(v));
    } else if (v <= 0xFFFFFFFFull) {
        put16(o, LF_ULONG);
        put32(o, static_cast<std::uint32_t>(v));
    } else {
        put16(o, LF_UQUADWORD);
        put64(o, v);
    }
}
void numericSigned(Bytes& o, std::int64_t v) {
    if (v >= 0 && v < 0x8000) {
        put16(o, static_cast<std::uint32_t>(v));
    } else if (v >= -128 && v < 128) {
        put16(o, LF_CHAR);
        put8(o, static_cast<unsigned>(v) & 0xFFu);
    } else if (v >= -32768 && v < 32768) {
        put16(o, LF_SHORT);
        put16(o, static_cast<std::uint32_t>(v) & 0xFFFFu);
    } else if (v >= 0 && v < 65536) {
        put16(o, LF_USHORT);
        put16(o, static_cast<std::uint32_t>(v));
    } else if (v >= INT32_MIN && v <= INT32_MAX) {
        put16(o, LF_LONG);
        put32(o, static_cast<std::uint32_t>(v));
    } else if (v >= 0 && v <= 0xFFFFFFFFll) {
        put16(o, LF_ULONG);
        put32(o, static_cast<std::uint32_t>(v));
    } else {
        put16(o, LF_QUADWORD);
        put64(o, static_cast<std::uint64_t>(v));
    }
}

// ---- Types (TPI)
struct TypeTable {
    std::vector<Bytes> records;
    std::vector<std::uint32_t> hashes;
    std::uint32_t add(const Bytes& rec, std::uint32_t hash) {
        records.push_back(rec);
        hashes.push_back(hash % kTpiBuckets);
        return kFirstType + static_cast<std::uint32_t>(records.size() - 1);
    }
    std::uint32_t addCrc(std::uint16_t kind, const Bytes& fields) {
        Bytes r = record(kind, fields, true);
        return add(r, pdbCrc32NoFinal(r.data(), r.size()));
    }
};

std::uint32_t simpleBase(const DebugType& t) {
    switch (t.encoding) {
    case 0x02: return T_BOOL08;                                   // DW_ATE_boolean
    case 0x04: return t.size == 4 ? T_REAL32 : T_REAL64;          // DW_ATE_float
    case 0x06: return T_CHAR;                                     // DW_ATE_signed_char
    case 0x08: return T_UCHAR;                                    // DW_ATE_unsigned_char
    case 0x10: return t.size == 1 ? T_UCHAR : t.size == 2 ? T_CHAR16 : T_CHAR32;  // DW_ATE_UTF
    case 0x05:                                                    // DW_ATE_signed
        return t.size == 1 ? T_INT1 : t.size == 2 ? T_INT2 : t.size == 4 ? T_INT4 : T_INT8;
    default:                                                      // DW_ATE_unsigned and the rest
        return t.size == 1 ? T_UINT1 : t.size == 2 ? T_UINT2 : t.size == 4 ? T_UINT4 : T_UINT8;
    }
}

bool aggregate(const DebugType& t) {
    return t.kind == DebugType::Kind::Struct || t.kind == DebugType::Kind::Union || t.kind == DebugType::Kind::Enum;
}

// The CodeView types of Image::debugTypes. A structure, union or enum is named by others through a forward reference
// (a debugger finds the full record by name, through the hash stream), so records only ever name earlier records,
// as the format asks, even for a structure that points at itself. A variable names the full record.
struct TypeMap {
    const std::vector<DebugType>& types;
    TypeTable& tt;
    std::vector<std::uint32_t> forward, full, other;
    std::vector<char> busy;

    TypeMap(const std::vector<DebugType>& t, TypeTable& table)
        : types(t), tt(table), forward(t.size(), 0), full(t.size(), 0), other(t.size(), 0), busy(t.size(), 0) {}

    bool valid(int i) const { return i >= 0 && static_cast<std::size_t>(i) < types.size(); }

    std::uint16_t udtKind(const DebugType& t) const {
        return t.kind == DebugType::Kind::Struct ? LF_STRUCTURE : t.kind == DebugType::Kind::Union ? LF_UNION : LF_ENUM;
    }

    // The record of a structure, union or enum, `fieldList` 0 and `props` kPropForwardRef for a forward reference.
    Bytes udt(const DebugType& t, std::uint32_t fieldList, std::uint16_t count, std::uint16_t props,
              std::uint32_t underlying) const {
        Bytes f;
        put16(f, count);
        put16(f, props);
        if (t.kind == DebugType::Kind::Enum) {
            put32(f, underlying);
            put32(f, fieldList);
        } else if (t.kind == DebugType::Kind::Struct) {
            put32(f, fieldList);
            put32(f, 0);  // derived-from list
            put32(f, 0);  // virtual function table shape
            numericUnsigned(f, props & kPropForwardRef ? 0 : static_cast<std::uint64_t>(t.size));
        } else {
            put32(f, fieldList);
            numericUnsigned(f, props & kPropForwardRef ? 0 : static_cast<std::uint64_t>(t.size));
        }
        putStr(f, t.name);
        return f;
    }

    void forwards() {
        for (std::size_t i = 0; i < types.size(); ++i) {
            const DebugType& t = types[i];
            if (!aggregate(t)) continue;
            const std::uint32_t under = t.kind == DebugType::Kind::Enum ? enumBase(t) : 0;
            forward[i] = tt.addCrc(udtKind(t), udt(t, 0, 0, kPropForwardRef, under));
        }
    }

    std::uint32_t enumBase(const DebugType& t) const {
        if (valid(t.elem) && types[static_cast<std::size_t>(t.elem)].kind == DebugType::Kind::Base)
            return simpleBase(types[static_cast<std::size_t>(t.elem)]);
        return t.size == 1 ? T_UINT1 : t.size == 2 ? T_UINT2 : t.size == 8 ? T_INT8 : T_INT4;
    }

    // The index others use to name type i: a simple type, a forward reference, or the pointer or array record.
    std::uint32_t ref(int i) {
        if (!valid(i)) return T_NOTYPE;
        const std::size_t k = static_cast<std::size_t>(i);
        const DebugType& t = types[k];
        if (t.kind == DebugType::Kind::Base) return simpleBase(t);
        if (aggregate(t)) return forward[k];
        if (other[k]) return other[k];
        if (busy[k]) return T_64PVOID;  // a pointer or array made only of itself: cannot be described
        busy[k] = 1;
        Bytes f;
        if (t.kind == DebugType::Kind::Pointer) {
            if (!valid(t.elem)) {
                busy[k] = 0;
                return other[k] = T_64PVOID;
            }
            put32(f, ref(t.elem));
            put32(f, 0x0Cu | (8u << 13));  // a 64-bit near pointer (kind 0x0C) of 8 bytes, plain mode
            other[k] = tt.addCrc(LF_POINTER, f);
        } else {  // Array
            if (!valid(t.elem)) {
                busy[k] = 0;
                return other[k] = T_64PVOID;
            }
            put32(f, ref(t.elem));
            put32(f, T_UQUAD);  // the index type
            const DebugType& e = types[static_cast<std::size_t>(t.elem)];
            std::uint64_t bytes = static_cast<std::uint64_t>(t.size > 0 ? t.size : 0);
            if (bytes == 0 && t.count > 0 && e.size > 0) bytes = static_cast<std::uint64_t>(t.count) * static_cast<std::uint64_t>(e.size);
            numericUnsigned(f, bytes);
            putStr(f, "");
            other[k] = tt.addCrc(LF_ARRAY, f);
        }
        busy[k] = 0;
        return other[k];
    }

    // The full records of every structure, union and enum, each after its field list.
    void definitions() {
        for (std::size_t i = 0; i < types.size(); ++i) {
            const DebugType& t = types[i];
            if (!aggregate(t)) continue;
            Bytes fl;
            std::uint16_t count = 0;
            if (t.kind == DebugType::Kind::Enum) {
                for (const auto& e : t.enumerators) {
                    Bytes m;
                    put16(m, LF_ENUMERATE);
                    put16(m, 3);  // public
                    numericSigned(m, e.second);
                    putStr(m, e.first);
                    while (m.size() % 4) put8(m, 0xF0u + static_cast<unsigned>(4 - m.size() % 4));
                    if (fl.size() + m.size() > 0xFF00) break;  // one record holds at most 64 KiB
                    fl.insert(fl.end(), m.begin(), m.end());
                    ++count;
                }
            } else {
                for (const DebugType::Member& mem : t.members) {
                    if (!valid(mem.type)) continue;
                    Bytes m;
                    put16(m, LF_MEMBER);
                    put16(m, 3);  // public
                    put32(m, ref(mem.type));
                    numericUnsigned(m, static_cast<std::uint64_t>(mem.offset < 0 ? 0 : mem.offset));
                    putStr(m, mem.name);
                    while (m.size() % 4) put8(m, 0xF0u + static_cast<unsigned>(4 - m.size() % 4));
                    if (fl.size() + m.size() > 0xFF00) break;
                    fl.insert(fl.end(), m.begin(), m.end());
                    ++count;
                }
            }
            const std::uint32_t list = tt.addCrc(LF_FIELDLIST, fl);
            const std::uint32_t under = t.kind == DebugType::Kind::Enum ? enumBase(t) : 0;
            Bytes r = record(udtKind(t), udt(t, list, count, 0, under), true);
            full[i] = tt.add(r, pdbHashString(reinterpret_cast<const unsigned char*>(t.name.data()), t.name.size()));
        }
    }

    // The index a variable uses: the full record of a structure, union or enum.
    std::uint32_t var(int i) {
        if (!valid(i)) return T_NOTYPE;
        const std::size_t k = static_cast<std::size_t>(i);
        if (aggregate(types[k]) && full[k]) return full[k];
        return ref(i);
    }
};

// ---- The string table (/names): the signature, version 1, the bytes (offset 0 is the empty name), a hash table of
// offsets (each name at hash % buckets, the next free bucket after a collision), then the count of names.
struct StringTable {
    Bytes bytes{0};
    std::map<std::string, std::uint32_t> at;
    std::uint32_t add(const std::string& s) {
        auto it = at.find(s);
        if (it != at.end()) return it->second;
        const std::uint32_t off = static_cast<std::uint32_t>(bytes.size());
        putStr(bytes, s);
        at[s] = off;
        return off;
    }
    Bytes stream() const {
        Bytes o;
        put32(o, 0xEFFEEFFEu);
        put32(o, 1);
        put32(o, static_cast<std::uint32_t>(bytes.size()));
        o.insert(o.end(), bytes.begin(), bytes.end());
        const std::uint32_t n = static_cast<std::uint32_t>(at.size());
        const std::uint32_t buckets = n * 2 + 1;
        std::vector<std::uint32_t> table(buckets, 0);
        for (const auto& kv : at) {
            std::uint32_t b = pdbHashString(reinterpret_cast<const unsigned char*>(kv.first.data()), kv.first.size()) % buckets;
            while (table[b]) b = (b + 1) % buckets;
            table[b] = kv.second;
        }
        put32(o, buckets);
        for (std::uint32_t v : table) put32(o, v);
        put32(o, n);
        return o;
    }
};

// ---- A global or public symbol hash table (GSI): a header, one record per symbol (its offset in the symbol record
// stream plus one, a reference count of 1) in bucket order, a bitmap of the 4096 buckets plus one that are used, and for
// each used bucket where its records start (counted in the 12-byte units of the format's in-memory records).
Bytes gsiHash(const std::vector<std::pair<std::string, std::uint32_t>>& syms) {
    constexpr std::uint32_t kBuckets = 4096;
    struct Entry {
        std::uint32_t bucket;
        std::string name;
        std::uint32_t off;
    };
    std::vector<Entry> es;
    for (const auto& s : syms)
        es.push_back({pdbHashString(reinterpret_cast<const unsigned char*>(s.first.data()), s.first.size()) % kBuckets,
                      s.first, s.second});
    // within a bucket: shorter names first, then without regard to ASCII case
    auto lower = [](const std::string& s) {
        std::string r = s;
        for (char& c : r)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        return r;
    };
    std::stable_sort(es.begin(), es.end(), [&](const Entry& a, const Entry& b) {
        if (a.bucket != b.bucket) return a.bucket < b.bucket;
        if (a.name.size() != b.name.size()) return a.name.size() < b.name.size();
        return lower(a.name) < lower(b.name);
    });
    Bytes body;
    for (const Entry& e : es) {
        put32(body, e.off + 1);
        put32(body, 1);
    }
    std::vector<std::uint32_t> bitmap((kBuckets + 1 + 31) / 32, 0);
    Bytes starts;
    for (std::size_t i = 0; i < es.size(); ++i) {
        if (i > 0 && es[i].bucket == es[i - 1].bucket) continue;
        bitmap[es[i].bucket / 32] |= 1u << (es[i].bucket % 32);
        put32(starts, static_cast<std::uint32_t>(i * 12));
    }
    Bytes o;
    put32(o, 0xFFFFFFFFu);                // signature
    put32(o, 0xEFFE0000u + 19990810u);    // version
    put32(o, static_cast<std::uint32_t>(body.size()));
    put32(o, static_cast<std::uint32_t>(bitmap.size() * 4 + starts.size()));
    o.insert(o.end(), body.begin(), body.end());
    for (std::uint32_t w : bitmap) put32(o, w);
    o.insert(o.end(), starts.begin(), starts.end());
    return o;
}

// ---- The MSF container: block 0 the superblock, blocks 1 and 2 the free block maps (and again every 4096 blocks),
// then each stream's blocks, the directory's blocks and the block that lists them.
Bytes writeMsf(const std::vector<Bytes>& streams, std::string& error) {
    std::uint32_t next = 3;
    auto take = [&]() {
        while (next % kBlock == 1 || next % kBlock == 2) ++next;
        return next++;
    };
    std::vector<std::vector<std::uint32_t>> blocks(streams.size());
    for (std::size_t s = 0; s < streams.size(); ++s)
        for (std::size_t n = 0; n < streams[s].size(); n += kBlock) blocks[s].push_back(take());
    Bytes dir;
    put32(dir, static_cast<std::uint32_t>(streams.size()));
    for (const Bytes& s : streams) put32(dir, static_cast<std::uint32_t>(s.size()));
    for (const auto& list : blocks)
        for (std::uint32_t b : list) put32(dir, b);
    std::vector<std::uint32_t> dirBlocks;
    for (std::size_t n = 0; n < dir.size(); n += kBlock) dirBlocks.push_back(take());
    if (dirBlocks.size() > kBlock / 4) {
        error = "the PDB's stream directory is too big";
        return {};
    }
    const std::uint32_t mapBlock = take();
    const std::uint32_t count = next;
    if (count > kBlock * 8) {
        error = "the PDB would need more than 32768 blocks";
        return {};
    }
    Bytes out(static_cast<std::size_t>(count) * kBlock, 0);
    auto blockAt = [&](std::uint32_t b) { return out.data() + static_cast<std::size_t>(b) * kBlock; };
    static const char magic[32] = "Microsoft C/C++ MSF 7.00\r\n\x1a" "DS\0\0";
    std::memcpy(out.data(), magic, 32);
    Bytes sb;
    put32(sb, kBlock);
    put32(sb, 1);  // the free block map in use
    put32(sb, count);
    put32(sb, static_cast<std::uint32_t>(dir.size()));
    put32(sb, 0);
    put32(sb, mapBlock);
    std::memcpy(out.data() + 32, sb.data(), sb.size());
    // free block maps: a bit per block, 1 = free; every block of the file is used, the bits past it free
    for (std::uint32_t k = 1; k < count; k += kBlock) {
        for (int which = 0; which < 2 && k + which < count; ++which) {
            unsigned char* m = blockAt(k + static_cast<std::uint32_t>(which));
            std::memset(m, 0xFF, kBlock);
            if (k != 1) continue;  // the map's later blocks hold bits past 32768 blocks: all free
            for (std::uint32_t b = 0; b < count; ++b) m[b / 8] &= static_cast<unsigned char>(~(1u << (b % 8)));
        }
    }
    for (std::size_t s = 0; s < streams.size(); ++s)
        for (std::size_t i = 0; i < blocks[s].size(); ++i) {
            const std::size_t from = i * kBlock;
            const std::size_t n = std::min<std::size_t>(kBlock, streams[s].size() - from);
            std::memcpy(blockAt(blocks[s][i]), streams[s].data() + from, n);
        }
    for (std::size_t i = 0; i < dirBlocks.size(); ++i) {
        const std::size_t from = i * kBlock;
        const std::size_t n = std::min<std::size_t>(kBlock, dir.size() - from);
        std::memcpy(blockAt(dirBlocks[i]), dir.data() + from, n);
    }
    Bytes list;
    for (std::uint32_t b : dirBlocks) put32(list, b);
    std::memcpy(blockAt(mapBlock), list.data(), list.size());
    return out;
}

struct Section {
    std::uint32_t rva = 0, size = 0, characteristics = 0;
};

}  // namespace

std::uint32_t pdbHashString(const unsigned char* p, std::size_t n) {
    std::uint32_t h = 0;
    std::size_t i = 0;
    for (; i + 4 <= n; i += 4)
        h ^= static_cast<std::uint32_t>(p[i]) | static_cast<std::uint32_t>(p[i + 1]) << 8 |
             static_cast<std::uint32_t>(p[i + 2]) << 16 | static_cast<std::uint32_t>(p[i + 3]) << 24;
    if (i + 2 <= n) {
        h ^= static_cast<std::uint32_t>(p[i]) | static_cast<std::uint32_t>(p[i + 1]) << 8;
        i += 2;
    }
    if (i < n) h ^= p[i];
    h |= 0x20202020u;
    h ^= h >> 11;
    return h ^ (h >> 16);
}

std::uint32_t pdbCrc32NoFinal(const unsigned char* p, std::size_t n) {
    std::uint32_t c = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < n; ++i) {
        c ^= p[i];
        for (int k = 0; k < 8; ++k) c = (c & 1) ? (c >> 1) ^ 0xEDB88320u : c >> 1;  // dup-allow: no final XOR (TPI hash); OkayCodegen is built without Core
    }
    return c;
}

void pdbGuidOf(const std::vector<unsigned char>& bytes, unsigned char guid[16]) {
    // two 64-bit FNV-1a hashes with different starting values
    std::uint64_t a = 0xcbf29ce484222325ull, b = 0x84222325cbf29ce4ull;  // dup-allow: OkayCodegen is built without Core
    for (unsigned char c : bytes) {
        a = (a ^ c) * 0x100000001b3ull;  // dup-allow: as above
        b = (b ^ static_cast<unsigned char>(c + 0x5a)) * 0x100000001b3ull;  // dup-allow: as above
    }
    for (int i = 0; i < 8; ++i) {
        guid[i] = static_cast<unsigned char>(a >> (8 * i));
        guid[8 + i] = static_cast<unsigned char>(b >> (8 * i));
    }
    guid[7] = static_cast<unsigned char>((guid[7] & 0x0F) | 0x40);  // version 4 (the top of Data3, stored little-endian)
    guid[8] = static_cast<unsigned char>((guid[8] & 0x3F) | 0x80);  // the RFC 4122 variant
}

std::vector<unsigned char> writePdb(const PdbInput& in, std::string& error) {
    const Image& im = *in.image;
    // The PE's sections (1-based numbers in CodeView addresses).
    std::vector<Section> sections;
    for (std::size_t at = 0; at + 40 <= in.sectionHeaders.size(); at += 40) {
        Section s;
        s.size = get32(in.sectionHeaders, at + 8);
        s.rva = get32(in.sectionHeaders, at + 12);
        if (s.size == 0) s.size = get32(in.sectionHeaders, at + 16);
        s.characteristics = get32(in.sectionHeaders, at + 36);
        sections.push_back(s);
    }
    // the section and offset of a code offset
    auto where = [&](std::size_t off, std::uint16_t& sec, std::uint32_t& secOff) {
        const std::uint32_t rva = in.codeRva + static_cast<std::uint32_t>(off);
        for (std::size_t i = 0; i < sections.size(); ++i)
            if (rva >= sections[i].rva && rva < sections[i].rva + sections[i].size) {
                sec = static_cast<std::uint16_t>(i + 1);
                secOff = rva - sections[i].rva;
                return true;
            }
        return false;
    };
    std::uint16_t codeSec = 0;
    std::uint32_t codeSecOff = 0;
    if (in.codeEnd == 0 || !where(0, codeSec, codeSecOff)) {
        error = "the code is in no section of the PE file";
        return {};
    }

    // The functions: every function symbol of the code, with its debug view (name, variables) where it has one.
    struct Proc {
        std::string name, linkName;
        std::size_t start = 0, end = 0;
        const Image::DebugFunc* debug = nullptr;
        const Image::Frame* frame = nullptr;
    };
    std::vector<Proc> procs;
    std::map<std::size_t, const Image::DebugFunc*> debugAt;
    for (const Image::DebugFunc& f : im.debugFuncs) debugAt[f.start] = &f;
    std::map<std::size_t, const Image::Frame*> frameAt;
    for (const Image::Frame& f : im.frames) frameAt[f.start] = &f;
    for (const Image::Pub& p : im.pubs) {
        if (!p.func || p.sec != 1 || p.size <= 0 || p.off + static_cast<std::size_t>(p.size) > in.codeEnd) continue;
        Proc pr;
        pr.linkName = p.name;
        pr.start = p.off;
        pr.end = p.off + static_cast<std::size_t>(p.size);
        auto d = debugAt.find(p.off);
        if (d != debugAt.end()) pr.debug = d->second;
        auto fr = frameAt.find(p.off);
        if (fr != frameAt.end()) pr.frame = fr->second;
        pr.name = pr.debug && !pr.debug->name.empty() ? pr.debug->name : p.name;
        procs.push_back(pr);
    }
    std::sort(procs.begin(), procs.end(), [](const Proc& a, const Proc& b) { return a.start < b.start; });

    // Types: forward references, pointers and arrays as needed, then the full structures, unions and enums; then one
    // argument list and procedure type per distinct list of parameter types.
    TypeTable tt;
    TypeMap tm(im.debugTypes, tt);
    tm.forwards();
    for (std::size_t i = 0; i < im.debugTypes.size(); ++i) tm.ref(static_cast<int>(i));
    tm.definitions();
    std::map<std::vector<std::uint32_t>, std::uint32_t> procTypes;
    std::vector<std::uint32_t> procType(procs.size(), 0);
    for (std::size_t i = 0; i < procs.size(); ++i) {
        // the key: the result's type, then the parameters'. A function with no debug view (start code, adapters) or
        // no result is `void` (a procedure type needs a result type: LLDB, for one, drops a function without it).
        std::vector<std::uint32_t> args;
        args.push_back(procs[i].debug && tm.valid(procs[i].debug->result) ? tm.var(procs[i].debug->result) : T_VOID);
        if (procs[i].debug)
            for (const Image::DebugVarLoc& v : procs[i].debug->vars)
                if (v.param && tm.valid(v.type)) args.push_back(tm.var(v.type));
        auto it = procTypes.find(args);
        if (it == procTypes.end()) {
            Bytes al;
            put32(al, static_cast<std::uint32_t>(args.size() - 1));
            for (std::size_t a = 1; a < args.size(); ++a) put32(al, args[a]);
            const std::uint32_t list = tt.addCrc(LF_ARGLIST, al);
            Bytes pr;
            put32(pr, args[0]);
            put8(pr, 0);  // near C call
            put8(pr, 0);
            put16(pr, static_cast<std::uint32_t>(args.size() - 1));
            put32(pr, list);
            it = procTypes.emplace(args, tt.addCrc(LF_PROCEDURE, pr)).first;
        }
        procType[i] = it->second;
    }

    // Source files: each used file once, in the string table and the checksum subsection (no checksum: kind 0).
    StringTable names;
    std::map<int, std::uint32_t> fileEntry;  // file index -> offset of its entry in DEBUG_S_FILECHKSMS
    std::vector<int> fileOrder;
    Bytes checks;
    auto fileOf = [&](int file) {
        auto it = fileEntry.find(file);
        if (it != fileEntry.end()) return it->second;
        const std::string path = file >= 0 && static_cast<std::size_t>(file) < in.files.size() ? in.files[static_cast<std::size_t>(file)]
                                                                                              : std::string("<unknown>");
        const std::uint32_t at = static_cast<std::uint32_t>(checks.size());
        put32(checks, names.add(path));
        put8(checks, 0);  // checksum size
        put8(checks, 0);  // checksum kind: none
        pad4(checks);
        fileEntry[file] = at;
        fileOrder.push_back(file);
        return at;
    };

    // The module's symbols.
    Bytes mod;
    put32(mod, 4);  // C13 symbols
    {
        Bytes f;
        put32(f, 0);
        putStr(f, in.moduleName);
        Bytes r = record(S_OBJNAME, f, false);
        mod.insert(mod.end(), r.begin(), r.end());
        Bytes c;
        put32(c, 0x00);  // language C (a debugger shows structures, arrays and enums as C does); no flags
        put16(c, 0xD0);  // x64
        for (int i = 0; i < 8; ++i) put16(c, i == 0 || i == 4 ? 1 : 0);  // front end and back end version 1.0.0.0
        putStr(c, "okayscript (OkayCodegen)");
        r = record(S_COMPILE3, c, false);
        mod.insert(mod.end(), r.begin(), r.end());
    }
    std::vector<std::uint32_t> procOffset(procs.size(), 0);
    Bytes lines;  // the C13 DEBUG_S_LINES subsections
    for (std::size_t pi = 0; pi < procs.size(); ++pi) {
        const Proc& p = procs[pi];
        std::uint16_t sec = 0;
        std::uint32_t off = 0;
        if (!where(p.start, sec, off)) {
            error = "function " + p.linkName + " is in no section of the PE file";
            return {};
        }
        const std::uint32_t size = static_cast<std::uint32_t>(p.end - p.start);
        procOffset[pi] = static_cast<std::uint32_t>(mod.size());
        Bytes f;
        put32(f, 0);  // parent
        const std::size_t endField = f.size();
        put32(f, 0);  // end: the offset of its S_END, filled in below
        put32(f, 0);  // next
        put32(f, size);
        std::uint32_t dbgStart = 0, dbgEnd = size;
        if (p.frame && p.frame->prologEnd > p.start && p.frame->prologEnd <= p.end)
            dbgStart = static_cast<std::uint32_t>(p.frame->prologEnd - p.start);
        if (p.frame && p.frame->epilog > p.start && p.frame->epilog <= p.end)
            dbgEnd = static_cast<std::uint32_t>(p.frame->epilog - p.start);
        put32(f, dbgStart);
        put32(f, dbgEnd);
        put32(f, procType[pi]);
        put32(f, off);
        put16(f, sec);
        put8(f, 0);  // flags
        putStr(f, p.name);
        Bytes r = record(S_GPROC32, f, false);
        const std::size_t procAt = mod.size();
        mod.insert(mod.end(), r.begin(), r.end());
        // the frame: its size from the prologue's allocations; locals and parameters both counted from rbp
        std::uint32_t frameBytes = 0, savedBytes = 0;
        if (p.frame)
            for (const Image::FrameStep& s : p.frame->prolog) {
                if (s.kind == Image::FrameStep::Alloc) frameBytes += static_cast<std::uint32_t>(s.bytes);
                if (s.kind == Image::FrameStep::Push) savedBytes += 8;
            }
        Bytes fp;
        put32(fp, frameBytes);
        put32(fp, 0);
        put32(fp, 0);
        put32(fp, savedBytes);
        put32(fp, 0);
        put16(fp, 0);
        put32(fp, (2u << 14) | (2u << 16));  // the local and the parameter base pointer: rbp
        r = record(S_FRAMEPROC, fp, false);
        mod.insert(mod.end(), r.begin(), r.end());
        if (p.debug) {
            const int frameReg = 6;  // rbp: the frame base the x86-64 selector records
            for (const Image::DebugVarLoc& v : p.debug->vars) {
                if (!tm.valid(v.type)) continue;  // as in .debug_info: a variable of no known type is left out
                const Place place = readPlace(v.loc, frameReg);
                const std::uint16_t cvReg = place.kind == Place::None ? 0 : cvRegOfDwarf(place.dwarfReg);
                const bool located = place.kind != Place::None && !place.deref && cvReg != 0;
                Bytes l;
                put32(l, tm.var(v.type));
                put16(l, (v.param ? 0x0001u : 0u) | (located ? 0u : 0x0100u));  // parameter; optimized out
                putStr(l, v.name);
                r = record(S_LOCAL, l, false);
                mod.insert(mod.end(), r.begin(), r.end());
                if (!located) continue;
                // where it holds: its range, or the whole function; a range is at most 0xFFFF bytes per record
                std::size_t from = v.to > v.from ? v.from : p.start, to = v.to > v.from ? v.to : p.end;
                if (from < p.start) from = p.start;
                if (to > p.end) to = p.end;
                while (from < to) {
                    const std::size_t n = std::min<std::size_t>(to - from, 0xFFFF);
                    std::uint16_t rsec = 0;
                    std::uint32_t roff = 0;
                    where(from, rsec, roff);
                    Bytes d;
                    if (place.kind == Place::Reg) {
                        put16(d, cvReg);
                        put16(d, 0);
                    } else {
                        put16(d, cvReg);
                        put16(d, 0);
                        put32(d, static_cast<std::uint32_t>(static_cast<std::int32_t>(place.offset)));
                    }
                    put32(d, roff);
                    put16(d, rsec);
                    put16(d, static_cast<std::uint32_t>(n));
                    r = record(place.kind == Place::Reg ? S_DEFRANGE_REGISTER : S_DEFRANGE_REGISTER_REL, d, false);
                    mod.insert(mod.end(), r.begin(), r.end());
                    from += n;
                }
            }
        }
        set32(mod, procAt + 4 + endField, static_cast<std::uint32_t>(mod.size()));
        r = record(S_END, {}, false);
        mod.insert(mod.end(), r.begin(), r.end());

        // its line rows: one block per run of rows in one file; a row at the same address as the next is dropped, and
        // so is one that repeats the line before it. A
        // function whose first row comes after its start gets one at the start, at the function's own line (as compilers
        // do: a debugger that steps into a call looks for a line at the very first byte)
        std::vector<const Image::LineRow*> rows;
        Image::LineRow first;
        if (p.debug && p.debug->line > 0) {
            first.addr = p.start;
            first.file = p.debug->file;
            first.line = p.debug->line;
            rows.push_back(&first);
        }
        for (const Image::LineRow& row : im.lines)
            if (row.addr >= p.start && row.addr < p.end && row.line > 0) {
                if (!rows.empty() && rows.back()->addr == row.addr) rows.back() = &row;
                else rows.push_back(&row);
            }
        // Rows that repeat the line before them (the same file and line: the trace table has one per expression of a
        // statement) are merged into that one: without column records a Microsoft debugger takes each row for a range of
        // its own, so a breakpoint at the line would be "ambiguous" (cdb) and a step would stop on it again and again.
        {
            std::vector<const Image::LineRow*> merged;
            for (const Image::LineRow* row : rows)
                if (merged.empty() || merged.back()->line != row->line || merged.back()->file != row->file) merged.push_back(row);
            rows.swap(merged);
        }
        if (rows.empty()) continue;
        Bytes body;
        put32(body, off);
        put16(body, sec);
        put16(body, 0);  // no columns
        put32(body, size);
        for (std::size_t i = 0; i < rows.size();) {
            std::size_t j = i;
            while (j < rows.size() && rows[j]->file == rows[i]->file) ++j;
            put32(body, fileOf(rows[i]->file));
            put32(body, static_cast<std::uint32_t>(j - i));
            put32(body, static_cast<std::uint32_t>(12 + 8 * (j - i)));
            for (std::size_t k = i; k < j; ++k) {
                put32(body, static_cast<std::uint32_t>(rows[k]->addr - p.start));
                put32(body, (static_cast<std::uint32_t>(rows[k]->line) & 0x00FFFFFFu) | 0x80000000u);  // a statement
            }
            i = j;
        }
        put32(lines, 0xF2);  // DEBUG_S_LINES
        put32(lines, static_cast<std::uint32_t>(body.size()));
        lines.insert(lines.end(), body.begin(), body.end());
        pad4(lines);
    }
    const std::uint32_t symBytes = static_cast<std::uint32_t>(mod.size());
    Bytes c13;
    if (!checks.empty()) {
        put32(c13, 0xF4);  // DEBUG_S_FILECHKSMS
        put32(c13, static_cast<std::uint32_t>(checks.size()));
        c13.insert(c13.end(), checks.begin(), checks.end());
    }
    c13.insert(c13.end(), lines.begin(), lines.end());
    mod.insert(mod.end(), c13.begin(), c13.end());
    put32(mod, 0);  // no global references

    // The symbol record stream: S_PROCREF (the global symbols) and S_PUB32 (the public symbols).
    Bytes syms;
    std::vector<std::pair<std::string, std::uint32_t>> globals, publics;
    struct PubAddr {
        std::uint16_t sec;
        std::uint32_t off;
        std::uint32_t at;
        std::string name;
    };
    std::vector<PubAddr> pubAddrs;
    for (std::size_t pi = 0; pi < procs.size(); ++pi) {
        Bytes f;
        put32(f, 0);
        put32(f, procOffset[pi]);
        put16(f, 1);  // module 1 (counted from 1)
        putStr(f, procs[pi].name);
        globals.push_back({procs[pi].name, static_cast<std::uint32_t>(syms.size())});
        Bytes r = record(S_PROCREF, f, false);
        syms.insert(syms.end(), r.begin(), r.end());
    }
    for (const Proc& p : procs) {
        std::uint16_t sec = 0;
        std::uint32_t off = 0;
        where(p.start, sec, off);
        Bytes f;
        put32(f, 0x2);  // a function
        put32(f, off);
        put16(f, sec);
        putStr(f, p.linkName);
        publics.push_back({p.linkName, static_cast<std::uint32_t>(syms.size())});
        pubAddrs.push_back({sec, off, static_cast<std::uint32_t>(syms.size()), p.linkName});
        Bytes r = record(S_PUB32, f, false);
        syms.insert(syms.end(), r.begin(), r.end());
    }
    Bytes globalStream = gsiHash(globals);
    Bytes publicHash = gsiHash(publics);
    std::stable_sort(pubAddrs.begin(), pubAddrs.end(), [](const PubAddr& a, const PubAddr& b) {
        if (a.sec != b.sec) return a.sec < b.sec;
        if (a.off != b.off) return a.off < b.off;
        return a.name < b.name;
    });
    Bytes publicStream;
    put32(publicStream, static_cast<std::uint32_t>(publicHash.size()));
    put32(publicStream, static_cast<std::uint32_t>(pubAddrs.size() * 4));
    put32(publicStream, 0);  // thunks
    put32(publicStream, 0);
    put16(publicStream, 0);
    put16(publicStream, 0);
    put32(publicStream, 0);
    put32(publicStream, 0);  // sections
    publicStream.insert(publicStream.end(), publicHash.begin(), publicHash.end());
    for (const PubAddr& a : pubAddrs) put32(publicStream, a.at);

    // TPI: the header, then the records; its hash stream: a hash per record, then the index offsets (a type index and
    // where its record starts, every 8 KiB).
    auto typeStream = [](const TypeTable& t, std::uint16_t hashStream) {
        Bytes recs;
        Bytes offsets;
        std::size_t lastMark = 0;
        for (std::size_t i = 0; i < t.records.size(); ++i) {
            if (i == 0 || recs.size() - lastMark >= 8192) {
                put32(offsets, kFirstType + static_cast<std::uint32_t>(i));
                put32(offsets, static_cast<std::uint32_t>(recs.size()));
                lastMark = recs.size();
            }
            recs.insert(recs.end(), t.records[i].begin(), t.records[i].end());
        }
        Bytes o;
        put32(o, 20040203);  // version 8.0
        put32(o, 56);        // header size
        put32(o, kFirstType);
        put32(o, kFirstType + static_cast<std::uint32_t>(t.records.size()));
        put32(o, static_cast<std::uint32_t>(recs.size()));
        put16(o, t.records.empty() ? kNoStream : hashStream);
        put16(o, kNoStream);
        put32(o, 4);  // hash key size
        put32(o, kTpiBuckets);
        put32(o, 0);
        put32(o, static_cast<std::uint32_t>(t.records.size() * 4));
        put32(o, static_cast<std::uint32_t>(t.records.size() * 4));
        put32(o, static_cast<std::uint32_t>(offsets.size()));
        put32(o, static_cast<std::uint32_t>(t.records.size() * 4 + offsets.size()));
        put32(o, 0);
        o.insert(o.end(), recs.begin(), recs.end());
        Bytes h;
        for (std::uint32_t v : t.hashes) put32(h, v);
        h.insert(h.end(), offsets.begin(), offsets.end());
        return std::make_pair(o, h);
    };
    auto tpi = typeStream(tt, kStreamTpiHash);
    auto ipi = typeStream(TypeTable(), kNoStream);

    // DBI: the header, the module information, the section contributions, the section map, the file information, no
    // type server map, no EC names, then the optional debug header (only the section headers stream).
    Bytes modInfo;
    {
        put32(modInfo, 0);
        // its first section contribution
        put16(modInfo, codeSec);
        put16(modInfo, 0);
        put32(modInfo, codeSecOff);
        put32(modInfo, static_cast<std::uint32_t>(in.codeEnd));
        put32(modInfo, sections[codeSec - 1].characteristics);
        put16(modInfo, 0);
        put16(modInfo, 0);
        put32(modInfo, 0);
        put32(modInfo, 0);
        put16(modInfo, 0);  // flags
        put16(modInfo, kStreamModule);
        put32(modInfo, symBytes);
        put32(modInfo, 0);  // C11 lines
        put32(modInfo, static_cast<std::uint32_t>(c13.size()));
        put16(modInfo, static_cast<std::uint32_t>(fileOrder.size()));
        put16(modInfo, 0);
        put32(modInfo, 0);
        put32(modInfo, 0);
        put32(modInfo, 0);
        putStr(modInfo, in.moduleName);
        putStr(modInfo, in.moduleName);
        pad4(modInfo);
    }
    Bytes contrib;
    put32(contrib, 0xEFFE0000u + 19970605u);  // version 6.0
    put16(contrib, codeSec);
    put16(contrib, 0);
    put32(contrib, codeSecOff);
    put32(contrib, static_cast<std::uint32_t>(in.codeEnd));
    put32(contrib, sections[codeSec - 1].characteristics);
    put16(contrib, 0);  // module 0 (counted from 0 here)
    put16(contrib, 0);
    put32(contrib, 0);
    put32(contrib, 0);
    Bytes secMap;
    put16(secMap, static_cast<std::uint32_t>(sections.size() + 1));
    put16(secMap, static_cast<std::uint32_t>(sections.size() + 1));
    for (std::size_t i = 0; i < sections.size(); ++i) {
        const std::uint32_t c = sections[i].characteristics;
        std::uint16_t flags = 0x0008 | 0x0100;  // 32-bit addresses, a selector
        if (c & 0x40000000u) flags |= 0x1;      // read
        if (c & 0x80000000u) flags |= 0x2;      // write
        if (c & 0x20000000u) flags |= 0x4;      // execute
        put16(secMap, flags);
        put16(secMap, 0);
        put16(secMap, 0);
        put16(secMap, static_cast<std::uint32_t>(i + 1));
        put16(secMap, 0xFFFF);
        put16(secMap, 0xFFFF);
        put32(secMap, 0);
        put32(secMap, sections[i].size);
    }
    put16(secMap, 0x0008 | 0x0200);  // the last: an absolute address
    put16(secMap, 0);
    put16(secMap, 0);
    put16(secMap, static_cast<std::uint32_t>(sections.size() + 1));
    put16(secMap, 0xFFFF);
    put16(secMap, 0xFFFF);
    put32(secMap, 0);
    put32(secMap, 0xFFFFFFFFu);
    Bytes fileInfo;
    {
        put16(fileInfo, 1);  // modules
        put16(fileInfo, static_cast<std::uint32_t>(fileOrder.size()));
        put16(fileInfo, 0);  // the module's first file
        put16(fileInfo, static_cast<std::uint32_t>(fileOrder.size()));
        Bytes namesBuf;
        for (int f : fileOrder) {
            put32(fileInfo, static_cast<std::uint32_t>(namesBuf.size()));
            putStr(namesBuf, f >= 0 && static_cast<std::size_t>(f) < in.files.size() ? in.files[static_cast<std::size_t>(f)]
                                                                                  : std::string("<unknown>"));
        }
        fileInfo.insert(fileInfo.end(), namesBuf.begin(), namesBuf.end());
        pad4(fileInfo);
    }
    // the EC names (a string table of its own, here only the empty name): the module's source and PDB name indexes
    // (0) are looked up there
    Bytes ecNames;
    put32(ecNames, 0xEFFEEFFEu);
    put32(ecNames, 1);
    put32(ecNames, 1);
    put8(ecNames, 0);
    put32(ecNames, 1);  // one bucket, empty
    put32(ecNames, 0);
    put32(ecNames, 0);  // no names
    pad4(ecNames);
    Bytes optHeader;
    for (int i = 0; i < 11; ++i) put16(optHeader, i == 5 ? static_cast<std::uint32_t>(kStreamSectionHeaders) : static_cast<std::uint32_t>(kNoStream));
    Bytes dbi;
    put32(dbi, 0xFFFFFFFFu);
    put32(dbi, 19990903);  // version 7.0
    put32(dbi, in.age);
    put16(dbi, kStreamGlobals);
    put16(dbi, 0x8E00);  // build number: the new format, version 14.0
    put16(dbi, kStreamPublics);
    put16(dbi, 0);
    put16(dbi, kStreamSymbols);
    put16(dbi, 0);
    put32(dbi, static_cast<std::uint32_t>(modInfo.size()));
    put32(dbi, static_cast<std::uint32_t>(contrib.size()));
    put32(dbi, static_cast<std::uint32_t>(secMap.size()));
    put32(dbi, static_cast<std::uint32_t>(fileInfo.size()));
    put32(dbi, 0);  // type server map
    put32(dbi, 0);
    put32(dbi, static_cast<std::uint32_t>(optHeader.size()));
    put32(dbi, static_cast<std::uint32_t>(ecNames.size()));
    put16(dbi, 0);  // flags
    put16(dbi, 0x8664);
    put32(dbi, 0);
    for (const Bytes* part : {&modInfo, &contrib, &secMap, &fileInfo, &ecNames, &optHeader}) dbi.insert(dbi.end(), part->begin(), part->end());

    // The PDB info stream: version 7.0, the signature, the age and the GUID, then the named streams ("/names") as a hash
    // table of 8 buckets keyed by the low 16 bits of the name's hash, then the feature VC140.
    Bytes pdb;
    put32(pdb, 20000404);
    put32(pdb, in.signature);
    put32(pdb, in.age);
    pdb.insert(pdb.end(), in.guid, in.guid + 16);
    {
        const std::string name = "/names";
        Bytes strs;
        putStr(strs, name);
        put32(pdb, static_cast<std::uint32_t>(strs.size()));
        pdb.insert(pdb.end(), strs.begin(), strs.end());
        const std::uint32_t capacity = 8;
        const std::uint32_t bucket =
            (pdbHashString(reinterpret_cast<const unsigned char*>(name.data()), name.size()) & 0xFFFFu) % capacity;
        put32(pdb, 1);         // entries
        put32(pdb, capacity);
        put32(pdb, 1);         // the present bits: one word
        put32(pdb, 1u << bucket);
        put32(pdb, 0);         // the deleted bits: none
        put32(pdb, 0);         // the key: the name's offset in the strings above
        put32(pdb, kStreamNames);
        put32(pdb, 0);         // the map's next name index (a word LLVM's description of the map leaves out; readers
                               // that do not expect it read it as an unknown feature code and skip it)
        put32(pdb, 20140508);  // feature: VC140 (there is an IPI stream)
    }

    std::vector<Bytes> streams(kStreamCount);
    streams[kStreamPdb] = pdb;
    streams[kStreamTpi] = tpi.first;
    streams[kStreamTpiHash] = tt.records.empty() ? Bytes() : tpi.second;
    streams[kStreamDbi] = dbi;
    streams[kStreamIpi] = ipi.first;
    streams[kStreamNames] = names.stream();
    streams[kStreamSectionHeaders] = in.sectionHeaders;
    streams[kStreamGlobals] = globalStream;
    streams[kStreamPublics] = publicStream;
    streams[kStreamSymbols] = syms;
    streams[kStreamModule] = mod;
    return writeMsf(streams, error);
}

}  // namespace okaycodegen
