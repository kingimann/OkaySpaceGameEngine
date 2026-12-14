// OkayScript bytecode files (BytecodeFile.hpp): the writer and the checked reader. Written for this project; the
// layout is described in docs/scripting/okayscript_bytecode.md. All numbers are little-endian.
#include "okayscript/BytecodeFile.hpp"
#include "okayscript/Bytecode.hpp"
#include "okayscript/Environment.hpp"
#include "okayscript/Parser.hpp"
#include "okayscript/Verify.hpp"
#include "okayscript/detail/TypedNumbers.hpp"   // TypedNumbersOn: a file of the typed number model
#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <new>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

namespace okayscript {

namespace {

// Section tags (4 ASCII letters). An upper-case first letter: a reader must understand it. A lower-case first letter:
// optional, skipped by a reader that does not know it.
constexpr std::uint32_t Tag(char a, char b, char c, char d) {
    return (std::uint32_t)(unsigned char)a | (std::uint32_t)(unsigned char)b << 8 | (std::uint32_t)(unsigned char)c << 16 |
           (std::uint32_t)(unsigned char)d << 24;
}
constexpr std::uint32_t kMeta = Tag('M', 'E', 'T', 'A');
constexpr std::uint32_t kStrs = Tag('S', 'T', 'R', 'S');
constexpr std::uint32_t kChnk = Tag('C', 'H', 'N', 'K');
constexpr std::uint32_t kLamb = Tag('L', 'A', 'M', 'B');
constexpr std::uint32_t kFunc = Tag('F', 'U', 'N', 'C');
constexpr std::uint32_t kClas = Tag('C', 'L', 'A', 'S');
constexpr std::uint32_t kLocl = Tag('L', 'O', 'C', 'L');

// ---- Writing ---------------------------------------------------------------------------------------------------
class Out {
public:
    std::string b;
    void U8(unsigned v) { b.push_back((char)(v & 0xFF)); }
    void U16(unsigned v) { U8(v); U8(v >> 8); }
    void U32(std::uint32_t v) { for (int i = 0; i < 4; ++i) U8((v >> (8 * i)) & 0xFF); }
    void I32(int v) { U32((std::uint32_t)v); }
    void I64(std::int64_t v) { for (int i = 0; i < 8; ++i) U8((unsigned)(((std::uint64_t)v >> (8 * i)) & 0xFF)); }
    void F32(float f) { std::uint32_t u; std::memcpy(&u, &f, 4); U32(u); }
    void Bytes(const std::string& s) { b += s; }
};

class Writer {
public:
    explicit Writer(const Program& p) : m_prog(p) {}

    std::string Write(const std::string& sourceName) {
        CompileProgram(m_prog);
        const std::uint32_t top = AddChunk(m_prog.topCode);
        // Functions and classes in name order, so the same program always gives the same bytes.
        std::vector<const std::pair<const std::string, FunctionDecl>*> fns;
        for (const auto& kv : m_prog.functions) fns.push_back(&kv);
        std::sort(fns.begin(), fns.end(), [](auto* x, auto* y) { return x->first < y->first; });
        std::vector<const std::pair<const std::string, UserClass>*> cls;
        for (const auto& kv : m_prog.classes) cls.push_back(&kv);
        std::sort(cls.begin(), cls.end(), [](auto* x, auto* y) { return x->first < y->first; });

        Out func;
        func.U32((std::uint32_t)fns.size());
        for (auto* kv : fns) { func.U32(S(kv->first)); Function(func, kv->second); }
        Out clas;
        clas.U32((std::uint32_t)cls.size());
        for (auto* kv : cls) Class(clas, kv->first, kv->second);
        Out locl;
        std::vector<std::string> names(m_prog.localNames.begin(), m_prog.localNames.end());
        std::sort(names.begin(), names.end());
        locl.U32((std::uint32_t)names.size());
        for (const std::string& n : names) locl.U32(S(n));
        Out meta;
        meta.U32(S(sourceName));
        meta.U32(top);
        meta.U8(HasTopLevel(m_prog) ? 1 : 0);
        // Chunks and lambdas last: writing the tables above added every chunk.
        Out chnk;
        chnk.U32((std::uint32_t)m_chunks.size());
        for (std::size_t i = 0; i < m_chunks.size(); ++i) ChunkRecord(chnk, *m_chunks[i], m_chunkLambdas[i]);
        Out lamb;
        lamb.U32((std::uint32_t)m_lambdas.size());
        for (const LambdaRecord& l : m_lambdas) {
            lamb.I32(l.id);
            lamb.U32((std::uint32_t)l.params.size());
            for (std::uint32_t p : l.params) lamb.U32(p);
            lamb.U32((std::uint32_t)l.defaults.size());
            for (int d : l.defaults) lamb.I32(d);
            lamb.U32(l.body);
            // format 1.4: the parameters' kinds and list or map item types (design note 135)
            lamb.U32((std::uint32_t)l.kinds.size());
            for (unsigned char k : l.kinds) lamb.U8(k);
            lamb.U32((std::uint32_t)l.items.size());
            for (unsigned char k : l.items) lamb.U8(k);
        }
        Out strs;
        strs.U32((std::uint32_t)m_strings.size());
        for (const std::string& s : m_strings) { strs.U32((std::uint32_t)s.size()); strs.Bytes(s); }

        Out payload;
        auto section = [&payload](std::uint32_t tag, const Out& o) { payload.U32(tag); payload.U32((std::uint32_t)o.b.size()); payload.Bytes(o.b); };
        section(kMeta, meta);
        section(kStrs, strs);
        section(kChnk, chnk);
        section(kLamb, lamb);
        section(kFunc, func);
        section(kClas, clas);
        section(kLocl, locl);

        Out file;
        for (unsigned char m : kBytecodeMagic) file.U8(m);
        file.U16(kBytecodeFormatMajor);
        file.U16(kBytecodeFormatMinor);
        file.U16(kBytecodeLanguageVersion);
        file.U8(detail::TypedNumbersOn() ? 2 : m_usesInts ? 1 : 0);
        file.U8(0);
        file.U32(0);    // flags: none defined
        file.U32(7);    // sections
        file.U32((std::uint32_t)payload.b.size());
        file.U32(0);    // the checksum, filled in below
        file.Bytes(payload.b);
        const std::uint32_t crc = Crc32(reinterpret_cast<const unsigned char*>(file.b.data()), file.b.size());
        for (int i = 0; i < 4; ++i) file.b[28 + (std::size_t)i] = (char)((crc >> (8 * i)) & 0xFF);
        return file.b;
    }

private:
    struct LambdaRecord {
        int id; std::vector<std::uint32_t> params; std::vector<int> defaults; std::uint32_t body;
        std::vector<unsigned char> kinds, items;
    };
    const Program& m_prog;
    std::vector<std::string> m_strings;
    std::unordered_map<std::string, std::uint32_t> m_stringIndex;
    std::vector<const Chunk*> m_chunks;
    std::vector<LambdaRecord> m_lambdas;
    bool m_usesInts = false;
    /// Per chunk: the lambda table indexes of its lambdas (filled when the chunk is added).
    std::vector<std::vector<std::uint32_t>> m_chunkLambdas;

    std::uint32_t S(const std::string& s) {
        auto it = m_stringIndex.find(s);
        if (it != m_stringIndex.end()) return it->second;
        const std::uint32_t i = (std::uint32_t)m_strings.size();
        m_strings.push_back(s);
        m_stringIndex.emplace(s, i);
        return i;
    }
    /// A chunk gets the next number, then the chunks of the lambdas it makes get larger ones (the reader requires
    /// that: no chunk can reach itself through its lambdas).
    std::uint32_t AddChunk(const ChunkPtr& c) {
        const std::uint32_t i = (std::uint32_t)m_chunks.size();
        m_chunks.push_back(c.get());
        m_chunkLambdas.emplace_back();
        if (!c->ints.empty()) m_usesInts = true;
        std::vector<std::uint32_t> mine;
        for (const auto& l : c->lambdas) mine.push_back(AddLambda(*l));
        m_chunkLambdas[i] = std::move(mine);
        return i;
    }
    std::uint32_t AddLambda(const LambdaProto& l) {
        LambdaRecord r;
        r.id = l.id;
        for (const std::string& p : l.params) r.params.push_back(S(p));
        for (const ChunkPtr& d : l.defaults) r.defaults.push_back(d ? (int)AddChunk(d) : -1);
        r.body = AddChunk(l.body);
        for (unsigned char k : l.paramKinds) r.kinds.push_back(Kind(k));
        r.items = l.paramItems;
        m_lambdas.push_back(std::move(r));
        return (std::uint32_t)m_lambdas.size() - 1;
    }
    /// A declared kind as the file keeps it: exact with the typed number model (value kind 2), else the engine's kind
    /// as files always had (CoarseKind), so a file made with the model off is byte for byte what it was.
    static unsigned char Kind(unsigned char k) { return detail::TypedNumbersOn() ? k : CoarseKindWithFlags(k); }
    void Function(Out& o, const FunctionDecl& fn) {
        o.U32(S(fn.name));
        o.U32((std::uint32_t)fn.params.size());
        for (const std::string& p : fn.params) o.U32(S(p));
        o.U32((std::uint32_t)fn.paramKinds.size());
        for (unsigned char k : fn.paramKinds) o.U8(Kind(k));
        const std::size_t nd = std::max(fn.defaults.size(), fn.defaultCode.size());
        o.U32((std::uint32_t)nd);
        for (std::size_t i = 0; i < nd; ++i) {
            if (fn.HasDefault(i) && i < fn.defaultCode.size() && fn.defaultCode[i]) o.I32((int)AddChunk(fn.defaultCode[i]));
            else o.I32(-1);
        }
        o.U8(Kind(fn.returnKind));
        o.I32(fn.line);
        o.U32(AddChunk(fn.code));
        // format 1.3: the parameters' list and map item types (design note 131)
        o.U32((std::uint32_t)fn.paramItems.size());
        for (unsigned char k : fn.paramItems) o.U8(k);
        o.U8((fn.refThis ? 1 : 0) | (fn.refResult ? 2 : 0));   // 1.4: `ref this` (note 134); 1.8: Get's `-> ref` (note 197)
        o.U32((std::uint32_t)fn.paramRef.size());   // format 1.5: the `ref` parameters (design note 139)
        for (unsigned char r : fn.paramRef) o.U8(r);
        // format 1.6: type parameters (design note 153): name, constraint, line, column; each parameter's (0xFF none)
        o.U32((std::uint32_t)fn.typeParams.size());
        for (const auto& tp : fn.typeParams) { o.U32(S(tp.name)); o.U32(S(tp.constraint)); o.I32(tp.line); o.I32(tp.column); }
        o.U32((std::uint32_t)fn.paramTypeParam.size());
        for (signed char t : fn.paramTypeParam) o.U8((unsigned char)t);
        o.U8((unsigned char)fn.resultTypeParam);
        o.U32((std::uint32_t)fn.paramIface.size());   // the interface each parameter must implement (design note 156)
        for (const std::string& i : fn.paramIface) o.U32(S(i));
    }
    // A member's visibility as one byte: 0 private, 1 public, 2 internal (design note 75; files written before it hold
    // only 0 and 1, which mean the same).
    template <class Def> static unsigned char Vis(const Def& d) { return d.isPublic ? 1 : d.isInternal ? 2 : 0; }
    void Fields(Out& o, const std::vector<FieldDef>& fields) {
        o.U32((std::uint32_t)fields.size());
        for (const FieldDef& f : fields) {
            o.U32(S(f.name));
            o.U8(Kind(f.kind));
            o.U8(Vis(f));
            o.I32(f.initCode ? (int)AddChunk(f.initCode) : -1);
            o.U8(f.items);   // format 1.3: a list or map field's item type (design note 131)
            o.U8((unsigned char)f.typeParam);   // format 1.6: `T v` in `struct Box<T>` (0xFF none; design note 153)
        }
    }
    void Methods(Out& o, const std::unordered_map<std::string, MethodDef>& ms) {
        std::vector<const std::pair<const std::string, MethodDef>*> v;
        for (const auto& kv : ms) v.push_back(&kv);
        std::sort(v.begin(), v.end(), [](auto* x, auto* y) { return x->first < y->first; });
        o.U32((std::uint32_t)v.size());
        for (auto* kv : v) { o.U32(S(kv->first)); o.U8(Vis(kv->second)); Function(o, kv->second.decl); }
    }
    void Class(Out& o, const std::string& name, const UserClass& c) {
        o.U32(S(name));
        o.U32(S(c.name));
        o.U32(S(c.base));
        o.U8(c.isStruct ? 1 : 0);   // format 1.3: 1 = written `struct` (design note 129)
        Fields(o, c.fields);
        Methods(o, c.methods);
        std::vector<const std::pair<const int, MethodDef>*> ct;
        for (const auto& kv : c.ctors) ct.push_back(&kv);
        std::sort(ct.begin(), ct.end(), [](auto* x, auto* y) { return x->first < y->first; });
        o.U32((std::uint32_t)ct.size());
        for (auto* kv : ct) { o.I32(kv->first); o.U8(Vis(kv->second)); Function(o, kv->second.decl); }
        Methods(o, c.staticMethods);
        Fields(o, c.staticFields);
        // format 1.6: the type parameters and the interfaces it implements (design notes 153, 156)
        o.U32((std::uint32_t)c.typeParams.size());
        for (const std::string& t : c.typeParams) o.U32(S(t));
        o.U32((std::uint32_t)c.interfaces.size());
        for (const std::string& i : c.interfaces) o.U32(S(i));
        o.U8(c.isInterface ? 1 : 0);
    }
    void ChunkRecord(Out& o, const Chunk& c, const std::vector<std::uint32_t>& lams) {
        o.I32(c.maxStack);
        o.I32(c.loops);
        o.I32(c.iterators);
        o.U32((std::uint32_t)c.caches.size());
        o.U32((std::uint32_t)c.calls.size());
        o.U8((c.generator ? 1 : 0) | (c.async ? 2 : 0));   // bit 2: an async body (design note 73)
        o.U32((std::uint32_t)c.slotNames.size());
        for (const std::string& n : c.slotNames) o.U32(S(n));
        o.U32((std::uint32_t)c.paramSlot.size());
        for (int p : c.paramSlot) o.I32(p);
        o.U32((std::uint32_t)c.boxNames.size());
        for (const std::string& n : c.boxNames) o.U32(S(n));
        o.U32((std::uint32_t)c.strings.size());
        for (const std::string& s : c.strings) o.U32(S(s));
        o.U32((std::uint32_t)c.ints.size());
        for (std::int64_t v : c.ints) o.I64(v);
        o.U32((std::uint32_t)c.lists.size());
        for (const auto& l : c.lists) { o.U32((std::uint32_t)l.size()); for (const std::string& s : l) o.U32(S(s)); }
        o.U32((std::uint32_t)lams.size());
        for (std::uint32_t l : lams) o.U32(l);
        o.U32((std::uint32_t)c.code.size());
        for (const Instr& in : c.code) {
            o.U8((unsigned)in.op);
            o.U8((unsigned)in.tok);
            o.I32(in.a); o.I32(in.b); o.I32(in.c); o.I32(in.d); o.I32(in.k);
            o.F32(in.f);
        }
    }
};

// ---- Reading ---------------------------------------------------------------------------------------------------
class In {
public:
    In(const unsigned char* p, std::size_t n, const char* where) : m_p(p), m_end(p + n), m_where(where) {}
    [[noreturn]] void Bad(const std::string& why) const { throw BytecodeError(std::string(m_where) + ": " + why); }
    std::size_t Left() const { return (std::size_t)(m_end - m_p); }
    bool Done() const { return m_p == m_end; }
    const unsigned char* Take(std::size_t n) {
        if (Left() < n) Bad("cut short");
        const unsigned char* at = m_p;
        m_p += n;
        return at;
    }
    unsigned U8() { return *Take(1); }
    unsigned U16() { const unsigned char* b = Take(2); return (unsigned)b[0] | (unsigned)b[1] << 8; }
    std::uint32_t U32() {
        const unsigned char* b = Take(4);
        return (std::uint32_t)b[0] | (std::uint32_t)b[1] << 8 | (std::uint32_t)b[2] << 16 | (std::uint32_t)b[3] << 24;
    }
    int I32() { return (int)U32(); }
    std::int64_t I64() {
        const unsigned char* b = Take(8);
        std::uint64_t v = 0;
        for (int i = 7; i >= 0; --i) v = v << 8 | b[i];
        return (std::int64_t)v;
    }
    float F32() { const std::uint32_t u = U32(); float f; std::memcpy(&f, &u, 4); return f; }
    /// A count of items that take at least `each` bytes: never more than the bytes left can hold.
    std::size_t Count(std::size_t each) {
        const std::uint32_t n = U32();
        if (each && (std::size_t)n > Left() / each) Bad("a count (" + std::to_string(n) + ") is larger than the data");
        return n;
    }
    bool Flag() {
        const unsigned v = U8();
        if (v > 1) Bad("a yes/no value is " + std::to_string(v));
        return v != 0;
    }

private:
    const unsigned char* m_p;
    const unsigned char* m_end;
    const char* m_where;
};

struct RawChunk {
    Chunk c;
    std::vector<std::uint32_t> lambdas;   ///< lambda table indexes
    int refs = 0;
    ChunkRole role = ChunkRole::TopLevel;
    std::vector<std::string> params;
};
struct RawLambda {
    int id = 0;
    std::vector<std::string> params;
    std::vector<unsigned char> kinds, items;   // format 1.4 (design note 135)
    std::vector<int> defaults;
    std::uint32_t body = 0;
    int refs = 0;
};

class Reader {
public:
    Reader(const std::string& bytes, Program& out, BytecodeInfo* info) : m_bytes(bytes), m_out(out), m_info(info) {}

    void Read() {
        const std::size_t n = m_bytes.size();
        const auto* data = reinterpret_cast<const unsigned char*>(m_bytes.data());
        if (n < kBytecodeHeaderSize || !IsBytecode(m_bytes)) throw BytecodeError("not an OkayScript bytecode file");
        In h(data + 8, kBytecodeHeaderSize - 8, "header");
        const unsigned major = h.U16(), minor = h.U16(), lang = h.U16();
        const unsigned valueKind = h.U8();
        const unsigned reserved = h.U8();
        const std::uint32_t flags = h.U32();
        const std::uint32_t sections = h.U32();
        const std::uint32_t length = h.U32();
        const std::uint32_t crc = h.U32();
        if (major != kBytecodeFormatMajor)
            throw BytecodeError("file format " + std::to_string(major) + "." + std::to_string(minor) + ", this program reads format " +
                                std::to_string(kBytecodeFormatMajor) + ".x: compile the script again from its source");
        if (lang != kBytecodeLanguageVersion)
            throw BytecodeError("compiled for OkayScript language version " + std::to_string(lang) + ", this program runs version " +
                                std::to_string(kBytecodeLanguageVersion) + ": compile the script again from its source");
        if (valueKind > 2 || reserved != 0) throw BytecodeError("header: unknown value kind");
        if (flags != 0) throw BytecodeError("header: unknown flags " + std::to_string(flags));
        if ((std::size_t)length != n - kBytecodeHeaderSize)
            throw BytecodeError("the file is " + std::to_string(n) + " bytes, its header says " +
                                std::to_string((unsigned long long)length + kBytecodeHeaderSize) + " (cut short or extra bytes)");
        std::string copy = m_bytes.substr(0, kBytecodeHeaderSize);
        for (int i = 0; i < 4; ++i) copy[28 + (std::size_t)i] = 0;
        std::uint32_t got = Crc32(reinterpret_cast<const unsigned char*>(copy.data()), copy.size());
        got = Crc32Continue(got, data + kBytecodeHeaderSize, n - kBytecodeHeaderSize);
        if (got != crc) throw BytecodeError("the checksum does not match: the file is damaged");
        m_minor = minor;
        if (m_info) {
            m_info->formatMajor = (std::uint16_t)major;
            m_info->formatMinor = (std::uint16_t)minor;
            m_info->languageVersion = (std::uint16_t)lang;
            m_info->valueKind = (unsigned char)valueKind;
            m_info->flags = flags;
            m_info->bytes = n;
        }

        // Sections: each known one once; the tables they refer to (strings first) are read in a fixed order below.
        In body(data + kBytecodeHeaderSize, n - kBytecodeHeaderSize, "sections");
        std::map<std::uint32_t, std::pair<const unsigned char*, std::size_t>> found;
        for (std::uint32_t i = 0; i < sections; ++i) {
            const std::uint32_t tag = body.U32();
            const std::size_t len = body.U32();
            const unsigned char* at = body.Take(len);
            const bool known = tag == kMeta || tag == kStrs || tag == kChnk || tag == kLamb || tag == kFunc || tag == kClas || tag == kLocl;
            if (!known) {
                const char first = (char)(tag & 0xFF);
                if (first >= 'A' && first <= 'Z') throw BytecodeError("a section this program does not know (" + TagText(tag) + ")");
                continue;   // optional: skipped
            }
            if (found.count(tag)) throw BytecodeError("section " + TagText(tag) + " appears twice");
            found[tag] = {at, len};
        }
        if (!body.Done()) throw BytecodeError("bytes after the last section");
        for (std::uint32_t t : {kMeta, kStrs, kChnk, kLamb, kFunc, kClas, kLocl})
            if (!found.count(t)) throw BytecodeError("section " + TagText(t) + " is missing");

        ReadStrings(found[kStrs]);
        ReadChunks(found[kChnk]);
        ReadLambdas(found[kLamb]);
        ReadMeta(found[kMeta]);
        ReadFunctions(found[kFunc]);
        ReadClasses(found[kClas]);
        ReadLocals(found[kLocl]);
        Finish();
    }

private:
    const std::string& m_bytes;
    Program& m_out;
    BytecodeInfo* m_info;
    unsigned m_minor = 0;   // the file's format minor (1.3 adds a class's struct byte)
    std::vector<std::string> m_strings;
    std::vector<RawChunk> m_chunks;
    std::vector<RawLambda> m_lambdas;
    std::vector<ChunkPtr> m_built;
    std::vector<std::shared_ptr<const LambdaProto>> m_builtLambdas;
    std::uint32_t m_top = 0;

    static std::string TagText(std::uint32_t t) {
        std::string s;
        for (int i = 0; i < 4; ++i) {
            const char ch = (char)((t >> (8 * i)) & 0xFF);
            s += (ch >= 32 && ch < 127) ? ch : '?';
        }
        return s;
    }
    const std::string& Str(In& in) {
        const std::uint32_t i = in.U32();
        if (i >= m_strings.size()) in.Bad("string " + std::to_string(i) + " is out of range");
        return m_strings[i];
    }
    /// A chunk reference from a table: it must exist and be used only here, in this role.
    std::uint32_t UseChunk(In& in, std::uint32_t i, ChunkRole role, const std::vector<std::string>& params = {}) {
        if (i >= m_chunks.size()) in.Bad("chunk " + std::to_string(i) + " is out of range");
        RawChunk& c = m_chunks[i];
        if (++c.refs > 1) in.Bad("chunk " + std::to_string(i) + " is used twice");
        c.role = role;
        c.params = params;
        return i;
    }
    int OptChunk(In& in, int i, ChunkRole role) {
        if (i == -1) return -1;
        if (i < 0) in.Bad("a chunk number is negative");
        return (int)UseChunk(in, (std::uint32_t)i, role);
    }

    void ReadStrings(std::pair<const unsigned char*, std::size_t> s) {
        In in(s.first, s.second, "strings");
        const std::size_t n = in.Count(4);
        m_strings.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t len = in.U32();
            const unsigned char* p = in.Take(len);
            m_strings.emplace_back(reinterpret_cast<const char*>(p), len);
        }
        if (!in.Done()) in.Bad("extra bytes");
    }
    std::vector<std::string> Names(In& in) {
        const std::size_t n = in.Count(4);
        std::vector<std::string> v;
        v.reserve(n);
        for (std::size_t i = 0; i < n; ++i) v.push_back(Str(in));
        return v;
    }
    void ReadChunks(std::pair<const unsigned char*, std::size_t> s) {
        In in(s.first, s.second, "chunks");
        const std::size_t n = in.Count(40);
        m_chunks.resize(n);
        std::size_t instructions = 0;
        for (std::size_t ci = 0; ci < n; ++ci) {
            RawChunk& r = m_chunks[ci];
            Chunk& c = r.c;
            c.maxStack = in.I32();
            c.loops = in.I32();
            c.iterators = in.I32();
            if (c.maxStack < 0 || c.maxStack > kMaxStackSlots) in.Bad("a stack size is out of range");
            if (c.loops < 0 || c.loops > kMaxLoopCounters || c.iterators < 0 || c.iterators > kMaxLoopCounters)
                in.Bad("a loop or iterator count is out of range");
            const std::uint32_t caches = in.U32(), calls = in.U32();
            if (caches > kMaxCodeLength || calls > kMaxCodeLength) in.Bad("a cache count is out of range");
            {
                const unsigned kind = in.U8();
                if (kind > 3) in.Bad("a body kind is " + std::to_string(kind));
                c.generator = (kind & 1) != 0;
                c.async = (kind & 2) != 0;
            }
            c.slotNames = Names(in);
            if (c.slotNames.size() > kMaxLocalSlots) in.Bad("too many local slots");
            const std::size_t np = in.Count(4);
            for (std::size_t i = 0; i < np; ++i) c.paramSlot.push_back(in.I32());
            c.boxNames = Names(in);
            c.strings = Names(in);
            const std::size_t ni = in.Count(8);
            for (std::size_t i = 0; i < ni; ++i) c.ints.push_back(in.I64());
            const std::size_t nl = in.Count(4);
            for (std::size_t i = 0; i < nl; ++i) c.lists.push_back(Names(in));
            const std::size_t nlam = in.Count(4);
            for (std::size_t i = 0; i < nlam; ++i) r.lambdas.push_back(in.U32());
            const std::size_t ncode = in.Count(22);
            if (ncode > kMaxCodeLength) in.Bad("a chunk is too long");
            c.code.resize(ncode);
            for (Instr& ins : c.code) {
                const unsigned op = in.U8(), tok = in.U8();
                if (op >= (unsigned)Op::Count) in.Bad("unknown op " + std::to_string(op));
                if (tok > (unsigned)Tok::Is) in.Bad("unknown token " + std::to_string(tok));
                ins.op = (Op)op;
                ins.tok = (Tok)tok;
                ins.a = in.I32(); ins.b = in.I32(); ins.c = in.I32(); ins.d = in.I32(); ins.k = in.I32();
                ins.f = in.F32();
            }
            // A cast compiled before 2026-12-04 may name an old type word (`(uint)x`, `(ulong)x`, `(decimal)x`): it
            // runs as the same cast under the new name, so such a file loads and runs as before (language version 2
            // is unchanged; the source compiler refuses the old words).
            for (Instr& ins : c.code)
                if (ins.op == Op::Cast && ins.k >= 0 && (std::size_t)ins.k < c.strings.size())
                    if (const char* now = RemovedTypeWord(c.strings[(std::size_t)ins.k])) {
                        ins.k = (int)c.strings.size();
                        c.strings.push_back(now);
                    }
            c.caches.resize(caches);   // run-time caches start empty
            c.calls.resize(calls);
            instructions += ncode;
        }
        if (!in.Done()) in.Bad("extra bytes");
        if (m_info) { m_info->chunks = n; m_info->instructions = instructions; }
    }
    void ReadLambdas(std::pair<const unsigned char*, std::size_t> s) {
        In in(s.first, s.second, "lambdas");
        const std::size_t n = in.Count(16);
        m_lambdas.resize(n);
        for (RawLambda& l : m_lambdas) {
            l.id = in.I32();
            l.params = Names(in);
            const std::size_t nd = in.Count(4);
            if (nd > l.params.size()) in.Bad("a lambda has more defaults than parameters");
            for (std::size_t i = 0; i < nd; ++i) l.defaults.push_back(in.I32());
            l.body = in.U32();
            if (m_minor >= 4) {
                const std::size_t nk = in.Count(1);
                if (nk > l.params.size()) in.Bad("a lambda has more kinds than parameters");
                for (std::size_t i = 0; i < nk; ++i) l.kinds.push_back((unsigned char)in.U8());
                const std::size_t ni = in.Count(1);
                if (ni > l.params.size()) in.Bad("a lambda has more item types than parameters");
                for (std::size_t i = 0; i < ni; ++i) l.items.push_back(Items(in));
            }
        }
        if (!in.Done()) in.Bad("extra bytes");
        // Each chunk's lambdas: in range, used once, and their chunks numbered after the chunk (so no chunk can reach
        // itself through its lambdas: the tables have no loops).
        for (std::size_t ci = 0; ci < m_chunks.size(); ++ci) {
            for (std::uint32_t li : m_chunks[ci].lambdas) {
                if (li >= m_lambdas.size()) in.Bad("lambda " + std::to_string(li) + " is out of range");
                RawLambda& l = m_lambdas[li];
                if (++l.refs > 1) in.Bad("lambda " + std::to_string(li) + " is used twice");
                if (l.body <= ci) in.Bad("a lambda's body is not numbered after the code that makes it");
                UseChunk(in, l.body, ChunkRole::Lambda, l.params);
                for (int d : l.defaults) {
                    if (d != -1 && (d < 0 || (std::size_t)d <= ci)) in.Bad("a lambda's default is not numbered after the code that makes it");
                    OptChunk(in, d, ChunkRole::Expression);
                }
            }
        }
        for (std::size_t i = 0; i < m_lambdas.size(); ++i)
            if (m_lambdas[i].refs != 1) in.Bad("lambda " + std::to_string(i) + " is never made");
        if (m_info) m_info->lambdas = n;
    }
    void ReadMeta(std::pair<const unsigned char*, std::size_t> s) {
        In in(s.first, s.second, "meta");
        const std::string& name = Str(in);
        m_top = UseChunk(in, in.U32(), ChunkRole::TopLevel);
        m_out.topNonEmpty = in.Flag();
        if (!in.Done()) in.Bad("extra bytes");
        if (m_info) m_info->sourceName = name;
    }
    // A function record: its chunks are only noted here; they are built (verified first) in Finish.
    struct PendingFn { FunctionDecl* fn; std::uint32_t body; std::vector<int> defaults; };
    std::vector<PendingFn> m_pending;
    struct PendingField { FieldDef* f; int init; };
    std::vector<PendingField> m_pendingFields;

    void Function(In& in, FunctionDecl& fn) {
        fn.name = Str(in);
        fn.params = Names(in);
        const std::size_t nk = in.Count(1);
        for (std::size_t i = 0; i < nk; ++i) fn.paramKinds.push_back((unsigned char)in.U8());
        const std::size_t nd = in.Count(4);
        if (nd > fn.params.size()) in.Bad("a function has more defaults than parameters");
        PendingFn p{&fn, 0, {}};
        for (std::size_t i = 0; i < nd; ++i) p.defaults.push_back(OptChunk(in, in.I32(), ChunkRole::Expression));
        fn.returnKind = (unsigned char)in.U8();
        fn.line = in.I32();
        p.body = UseChunk(in, in.U32(), ChunkRole::Function, fn.params);
        if (m_minor >= 3) {
            const std::size_t ni = in.Count(1);
            if (ni > fn.params.size()) in.Bad("a function has more item types than parameters");
            for (std::size_t i = 0; i < ni; ++i) fn.paramItems.push_back(Items(in));
        }
        if (m_minor >= 4) {
            const unsigned flags = in.U8();
            if (flags > (m_minor >= 8 ? 3u : 1u)) in.Bad("a function's flags are not known");
            fn.refThis = (flags & 1) != 0;
            fn.refResult = (flags & 2) != 0;   // format 1.8 (design note 197)
        }
        if (m_minor >= 5) {
            const std::size_t nr = in.Count(1);
            if (nr > fn.params.size()) in.Bad("a function has more `ref` marks than parameters");
            for (std::size_t i = 0; i < nr; ++i) {
                const unsigned r = in.U8();
                if (r > 1) in.Bad("a `ref` mark is " + std::to_string(r));
                fn.paramRef.push_back((unsigned char)r);
            }
        }
        if (m_minor >= 7) {   // type parameters (design note 153)
            const std::size_t nt = in.Count(16);
            if (nt > fn.params.size()) in.Bad("a function has more type parameters than parameters");
            for (std::size_t i = 0; i < nt; ++i) {
                FunctionDecl::TypeParam tp;
                tp.name = Str(in);
                tp.constraint = Str(in);
                tp.line = in.I32();
                tp.column = in.I32();
                fn.typeParams.push_back(std::move(tp));
            }
            const std::size_t np = in.Count(1);
            if (np > fn.params.size()) in.Bad("a function has more type-parameter marks than parameters");
            auto typeParam = [&](unsigned v) -> signed char {
                if (v == 0xFF) return -1;
                // with no type parameters of its own, a mark names one of its struct's (a constructor's or a method's
                // `T x`, `-> T` in `struct Box<T>`, design notes 153 and 213)
                if ((v & ~0x7Fu) || (v & 0x3F) >= (nt ? nt : 16u)) in.Bad("a type parameter mark is " + std::to_string(v));
                return (signed char)v;
            };
            for (std::size_t i = 0; i < np; ++i) fn.paramTypeParam.push_back(typeParam(in.U8()));
            fn.resultTypeParam = typeParam(in.U8());
            if (fn.resultTypeParam > 0 && (fn.resultTypeParam & 0x40)) in.Bad("a result's type parameter mark has the items bit");
            const std::size_t ni = in.Count(4);
            if (ni > fn.params.size()) in.Bad("a function has more interface marks than parameters");
            for (std::size_t i = 0; i < ni; ++i) fn.paramIface.push_back(Str(in));
        }
        m_pending.push_back(std::move(p));
    }
    void ReadFunctions(std::pair<const unsigned char*, std::size_t> s) {
        In in(s.first, s.second, "functions");
        const std::size_t n = in.Count(20);
        for (std::size_t i = 0; i < n; ++i) {
            const std::string name = Str(in);
            if (m_out.functions.count(name)) in.Bad("function '" + name + "' appears twice");
            Function(in, m_out.functions[name]);   // unordered_map nodes never move: the pointer stays good
        }
        if (!in.Done()) in.Bad("extra bytes");
        if (m_info) m_info->functions = n;
    }
    template <class Def> static void ReadVis(In& in, Def& d) {
        const unsigned v = in.U8();
        if (v > 2) in.Bad("a visibility is " + std::to_string(v));
        d.isPublic = v == 1;
        d.isInternal = v == 2;
    }
    // A list or map's item type byte (CollectionItems): 0, or 0x40 with 0x20 for a map and a kind below 16; from format
    // 1.5 also a `T?` (kOptionalItems and a kind below 16, design note 138); from 1.6 the items of a list or map may be a
    // `T?` (kOptionalListItems, design note 192); from 1.9 a `dynamic` (kDynamicValue, design note 236); from 1.10 the
    // items of a `List<dynamic>` or `Map<K, dynamic>` (kDynamicItems, design note 241).
    unsigned char Items(In& in) const {
        const unsigned v = in.U8();
        const bool optional = m_minor >= 5 && (v & 0xF0) == kOptionalItems;
        if (m_minor >= 9 && v == kDynamicValue) return (unsigned char)v;   // a `dynamic` (format 1.9, design note 236)
        if (m_minor >= 10 && (v & 0xDF) == kDynamicItems) return (unsigned char)v;   // `List<dynamic>` (1.10, note 241)
        if (v != 0 && !optional && (v & 0x80 || !(v & 0x40))) in.Bad("an item type is " + std::to_string(v));
        if ((v & 0xC0) == 0x40 && (v & kOptionalListItems) && m_minor < 6)   // `List<T?>` items: format 1.6 (design note 192)
            in.Bad("an item type is " + std::to_string(v));
        return (unsigned char)v;
    }
    void Fields(In& in, std::vector<FieldDef>& fields) {
        const std::size_t n = in.Count(10);
        fields.resize(n);
        for (FieldDef& f : fields) {
            f.name = Str(in);
            f.kind = (unsigned char)in.U8();
            ReadVis(in, f);
            m_pendingFields.push_back({&f, OptChunk(in, in.I32(), ChunkRole::Expression)});
            if (m_minor >= 3) f.items = Items(in);
            if (m_minor >= 7) {
                const unsigned t = in.U8();
                if (t != 0xFF && t > 0x3F) in.Bad("a field's type parameter is " + std::to_string(t));
                f.typeParam = t == 0xFF ? (signed char)-1 : (signed char)t;
            }
        }
    }
    void Methods(In& in, std::unordered_map<std::string, MethodDef>& ms) {
        const std::size_t n = in.Count(25);
        for (std::size_t i = 0; i < n; ++i) {
            const std::string name = Str(in);
            if (ms.count(name)) in.Bad("method '" + name + "' appears twice");
            MethodDef& m = ms[name];
            ReadVis(in, m);
            Function(in, m.decl);
        }
    }
    void ReadClasses(std::pair<const unsigned char*, std::size_t> s) {
        In in(s.first, s.second, "classes");
        const std::size_t n = in.Count(12);
        for (std::size_t i = 0; i < n; ++i) {
            const std::string key = Str(in);
            if (m_out.classes.count(key)) in.Bad("class '" + key + "' appears twice");
            UserClass& c = m_out.classes[key];
            c.name = Str(in);
            c.base = Str(in);
            if (m_minor >= 3) {
                const unsigned kind = in.U8();
                if (kind > 1) in.Bad("class '" + key + "': unknown kind " + std::to_string(kind));
                c.isStruct = kind == 1;
            }
            Fields(in, c.fields);
            Methods(in, c.methods);
            const std::size_t nc = in.Count(25);
            for (std::size_t k = 0; k < nc; ++k) {
                const int argc = in.I32();
                if (c.ctors.count(argc)) in.Bad("two constructors take " + std::to_string(argc) + " values");
                MethodDef& m = c.ctors[argc];
                ReadVis(in, m);
                Function(in, m.decl);
            }
            Methods(in, c.staticMethods);
            Fields(in, c.staticFields);
            if (m_minor >= 7) {   // design notes 153, 156
                const std::size_t nt = in.Count(4);
                for (std::size_t k = 0; k < nt; ++k) c.typeParams.push_back(Str(in));
                for (const FieldDef& f : c.fields)
                    if (f.typeParam >= 0 && (std::size_t)f.typeParam >= nt) in.Bad("a field's type parameter is not the class's");
                const std::size_t ni = in.Count(4);
                for (std::size_t k = 0; k < ni; ++k) c.interfaces.push_back(Str(in));
                const unsigned isInterface = in.U8();
                if (isInterface > 1) in.Bad("class '" + key + "': unknown interface byte " + std::to_string(isInterface));
                c.isInterface = isInterface == 1;
            }
        }
        if (!in.Done()) in.Bad("extra bytes");
        if (m_info) m_info->classes = n;
    }
    void ReadLocals(std::pair<const unsigned char*, std::size_t> s) {
        In in(s.first, s.second, "locals");
        for (const std::string& name : Names(in)) m_out.localNames.insert(name);
        if (!in.Done()) in.Bad("extra bytes");
    }

    /// Check every chunk, then build them from the last to the first (a chunk's lambdas only use later chunks).
    void Finish() {
        for (std::size_t i = 0; i < m_chunks.size(); ++i)
            if (m_chunks[i].refs != 1) throw BytecodeError("chunk " + std::to_string(i) + " is never used");
        // Lambda ids: fresh ones from the process's counter, in the order of the saved ones (and with their gaps),
        // so a program run from bytecode in a new process numbers its lambdas as the source run does.
        int lo = 0, hi = 0;
        for (std::size_t i = 0; i < m_lambdas.size(); ++i) {
            if (i == 0 || m_lambdas[i].id < lo) lo = m_lambdas[i].id;
            if (i == 0 || m_lambdas[i].id > hi) hi = m_lambdas[i].id;
        }
        if (!m_lambdas.empty() && ((long long)hi - (long long)lo >= (1LL << 24))) throw BytecodeError("lambda numbers are too far apart");
        const int base = m_lambdas.empty() ? 0 : NextLambdaId(hi - lo + 1);
        std::vector<int> seenIds;
        for (const RawLambda& l : m_lambdas) seenIds.push_back(l.id);
        std::sort(seenIds.begin(), seenIds.end());
        if (std::adjacent_find(seenIds.begin(), seenIds.end()) != seenIds.end()) throw BytecodeError("two lambdas have one number");

        m_built.assign(m_chunks.size(), nullptr);
        m_builtLambdas.assign(m_lambdas.size(), nullptr);
        for (std::size_t i = m_chunks.size(); i-- > 0;) {
            RawChunk& r = m_chunks[i];
            for (std::uint32_t li : r.lambdas) {
                const RawLambda& l = m_lambdas[li];
                auto p = std::make_shared<LambdaProto>();
                p->id = base + (int)((long long)l.id - lo);
                p->params = l.params;
                p->paramKinds = l.kinds;
                p->paramItems = l.items;
                for (int d : l.defaults) p->defaults.push_back(d < 0 ? nullptr : m_built[(std::size_t)d]);
                p->body = m_built[l.body];
                m_builtLambdas[li] = p;
                r.c.lambdas.push_back(std::move(p));
            }
            const std::string why = VerifyChunk(r.c, r.role, r.params);
            if (!why.empty()) throw BytecodeError("chunk " + std::to_string(i) + ": " + why);
            m_built[i] = std::make_shared<const Chunk>(std::move(r.c));
        }
        for (PendingFn& p : m_pending) {
            p.fn->code = m_built[p.body];
            p.fn->defaultCode.clear();
            for (int d : p.defaults) p.fn->defaultCode.push_back(d < 0 ? nullptr : m_built[(std::size_t)d]);
        }
        for (PendingField& f : m_pendingFields) f.f->initCode = f.init < 0 ? nullptr : m_built[(std::size_t)f.init];
        m_out.topCode = m_built[m_top];
        m_out.fromBytecode = true;
    }

public:
    static std::uint32_t Crc32Continue(std::uint32_t crc, const unsigned char* data, std::size_t n);
};

std::uint32_t CrcTableEntry(std::uint32_t i) {
    // The reflected IEEE 802.3 polynomial x^32 + x^26 + x^23 + ... + 1 (0xEDB88320 bit-reversed form).
    std::uint32_t c = i;
    for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;   // dup-allow: okayscript links no engine code (okayscript_no_engine), so it can't use okay::ImageWrite::Crc32
    return c;
}
const std::uint32_t* CrcTable() {
    static const std::vector<std::uint32_t> table = [] {
        std::vector<std::uint32_t> t(256);
        for (std::uint32_t i = 0; i < 256; ++i) t[i] = CrcTableEntry(i);
        return t;
    }();
    return table.data();
}
std::uint32_t Reader::Crc32Continue(std::uint32_t crc, const unsigned char* data, std::size_t n) {
    const std::uint32_t* t = CrcTable();
    std::uint32_t c = crc ^ 0xFFFFFFFFu;
    for (std::size_t i = 0; i < n; ++i) c = t[(c ^ data[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

} // namespace

std::uint32_t Crc32(const unsigned char* data, std::size_t n) { return Reader::Crc32Continue(0, data, n); }

bool IsBytecode(const std::string& bytes) {
    if (bytes.size() < sizeof kBytecodeMagic) return false;
    return std::memcmp(bytes.data(), kBytecodeMagic, sizeof kBytecodeMagic) == 0;
}

std::string WriteBytecode(const Program& prog, const std::string& sourceName) { return Writer(prog).Write(sourceName); }

void ReadBytecode(const std::string& bytes, Program& out, BytecodeInfo* info) {
    try {
        Reader(bytes, out, info).Read();
    } catch (const BytecodeError&) {
        throw;
    } catch (const std::bad_alloc&) {
        throw BytecodeError("the file asks for more memory than this program will give it");
    } catch (const std::length_error&) {
        throw BytecodeError("the file asks for more memory than this program will give it");
    }
}

std::string BytecodeSourceName(const std::string& bytes) {
    try {
        if (bytes.size() < kBytecodeHeaderSize || !IsBytecode(bytes)) return std::string();
        const auto* data = reinterpret_cast<const unsigned char*>(bytes.data());
        In h(data + 20, 4, "header");
        const std::uint32_t sections = h.U32();
        In body(data + kBytecodeHeaderSize, bytes.size() - kBytecodeHeaderSize, "sections");
        const unsigned char* meta = nullptr;
        const unsigned char* strs = nullptr;
        std::size_t metaLen = 0, strsLen = 0;
        for (std::uint32_t i = 0; i < sections && !body.Done(); ++i) {
            const std::uint32_t tag = body.U32();
            const std::size_t len = body.U32();
            const unsigned char* at = body.Take(len);
            if (tag == kMeta) { meta = at; metaLen = len; }
            if (tag == kStrs) { strs = at; strsLen = len; }
        }
        if (!meta || !strs) return std::string();
        In m(meta, metaLen, "meta");
        const std::uint32_t want = m.U32();
        In st(strs, strsLen, "strings");
        const std::size_t n = st.Count(4);
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t len = st.U32();
            const unsigned char* p = st.Take(len);
            if (i == want) return std::string(reinterpret_cast<const char*>(p), len);
        }
    } catch (const BytecodeError&) {
    }
    return std::string();
}

void LoadProgram(const std::string& text, Program& out) {
    if (IsBytecode(text)) ReadBytecode(text, out);
    else ParseSource(text, out);
}

} // namespace okayscript
