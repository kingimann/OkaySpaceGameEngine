// The PDB writer (obj/pdb.hpp) through peExecutable with PeOptions::pdbPath: a small module with positions, debug
// names, variables and types (a structure that points at itself, an enum, an array) built as a System V inside .exe and
// its PDB, both read back here by the field offsets of the format's descriptions (MSF superblock and directory, the PDB
// info stream, TPI, DBI, the module stream) apart from the writer. Also: the hash functions' properties, the same input
// giving the same bytes, and the refusals. okayscript/native/tests/check_pdb.cpp checks every OkayScript test program's
// PDB in depth; the LLDB check (okayscript/native/tests/pdb/run_lldb_pdb.sh) reads one with a real debugger.
#include "check.hpp"

#include "ir/build.hpp"
#include "obj/pdb.hpp"
#include "x64/windows_pe.hpp"

#include <cstdint>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace okaycodegen;
using namespace okaycodegen::build;
using okaycodegen_test::check;

namespace {

using Bytes = std::vector<unsigned char>;

std::uint64_t rd(const Bytes& b, std::size_t at, int n) {  // dup-allow: the test reads the file by itself, apart from the writer
    std::uint64_t v = 0;
    for (int i = 0; i < n && at + static_cast<std::size_t>(i) < b.size(); ++i)
        v |= static_cast<std::uint64_t>(b[at + static_cast<std::size_t>(i)]) << (8 * i);
    return v;
}

// The streams of an MSF file, or none when its superblock or directory is not as the format says.
std::vector<Bytes> streams(const Bytes& f) {
    if (f.size() < 4096 || std::memcmp(f.data(), "Microsoft C/C++ MSF 7.00\r\n\x1a" "DS\0\0\0", 32) != 0) return {};
    const std::size_t bs = rd(f, 32, 4), nblocks = rd(f, 40, 4), dirBytes = rd(f, 44, 4), map = rd(f, 52, 4);
    if (bs != 4096 || nblocks * bs != f.size()) return {};
    Bytes dir;
    for (std::size_t i = 0; i * bs < dirBytes; ++i) {
        const std::size_t b = rd(f, map * bs + 4 * i, 4);
        dir.insert(dir.end(), f.begin() + static_cast<std::ptrdiff_t>(b * bs), f.begin() + static_cast<std::ptrdiff_t>((b + 1) * bs));
    }
    std::vector<Bytes> out;
    const std::size_t n = rd(dir, 0, 4);
    std::size_t at = 4 + 4 * n;
    for (std::size_t s = 0; s < n; ++s) {
        const std::size_t size = rd(dir, 4 + 4 * s, 4);
        Bytes data;
        for (std::size_t k = 0; k * bs < size; ++k) {
            const std::size_t b = rd(dir, at, 4);
            at += 4;
            data.insert(data.end(), f.begin() + static_cast<std::ptrdiff_t>(b * bs), f.begin() + static_cast<std::ptrdiff_t>((b + 1) * bs));
        }
        data.resize(size);
        out.push_back(data);
    }
    return out;
}

Inst at(Inst in, int line) {
    in.pos.file = 0;
    in.pos.line = line;
    in.pos.col = 5;
    return in;
}

// sum(a, b) { return a + b }  main() { return sum(40, 2) }, with debug names, variables and types.
Module program() {
    Module m;
    m.files = {"prog.okay"};
    DebugType lng;
    lng.name = "long";
    lng.size = 8;
    lng.encoding = 0x05;
    m.debugTypes.push_back(lng);  // 0
    DebugType node;
    node.kind = DebugType::Kind::Struct;
    node.name = "Node";
    node.size = 16;
    node.members = {{"value", 0, 0}, {"next", 2, 8}};
    m.debugTypes.push_back(node);  // 1
    DebugType ptr;
    ptr.kind = DebugType::Kind::Pointer;
    ptr.elem = 1;
    m.debugTypes.push_back(ptr);  // 2: Node*, inside Node itself
    DebugType color;
    color.kind = DebugType::Kind::Enum;
    color.name = "Color";
    color.size = 4;
    color.elem = -1;
    color.enumerators = {{"Red", 0}, {"Big", 100000}, {"Low", -3}};
    m.debugTypes.push_back(color);  // 3
    DebugType arr;
    arr.kind = DebugType::Kind::Array;
    arr.elem = 0;
    arr.count = 4;
    arr.size = 32;
    m.debugTypes.push_back(arr);  // 4: long[4]

    Function sum = func("sum", 2, {block("entry", {at(op(Inst::Op::Add, 2, v(0), v(1)), 2), at(ret(v(2)), 2)})});
    sum.debugName = "sum";
    sum.debugFile = 0;
    sum.debugLine = 1;
    sum.debugResult = 0;
    DebugVar a;
    a.name = "a";
    a.type = 0;
    a.reg = 0;
    a.param = true;
    DebugVar b = a;
    b.name = "b";
    b.reg = 1;
    sum.debugVars = {a, b};
    Function main = func("main", 0, {block("entry", {at(op(Inst::Op::Local, 0, n(16)), 4), at(op(Inst::Op::Local, 3, n(32)), 4),
                                                     at(call("sum", 1, {n(40), n(2)}), 5), at(ret(v(1)), 6)})});
    main.debugName = "main";
    main.debugFile = 0;
    main.debugLine = 3;
    DebugVar head;
    head.name = "head";
    head.type = 1;
    head.reg = 0;
    head.indirect = true;
    DebugVar list = head;
    list.name = "list";
    list.type = 4;
    list.reg = 3;
    DebugVar total = head;
    total.name = "total";
    total.type = 0;
    total.reg = 1;
    total.indirect = false;
    main.debugVars = {head, list, total};
    m.funcs = {sum, main};
    return m;
}

}  // namespace

int main() {
    // the hash functions: CRC-32 of "123456789" is CBF43926 after its final inversion, so 340BC6D9 without it
    const char* nine = "123456789";
    check("CRC-32 without the final inversion", pdbCrc32NoFinal(reinterpret_cast<const unsigned char*>(nine), 9) == 0x340BC6D9u);
    {
        // the name hash ignores ASCII case (every byte is or-ed with 0x20 after the xor of the words) and uses every byte
        const std::string lowerName = "abcdefg", upperName = "ABCDEFG", other = "abcdefh";
        auto h = [](const std::string& s) { return pdbHashString(reinterpret_cast<const unsigned char*>(s.data()), s.size()); };
        check("the name hash ignores case", h(lowerName) == h(upperName));
        check("the name hash sees the last byte", h(lowerName) != h(other));
        check("the name hash of nothing", h("") == ((0x20202020u ^ (0x20202020u >> 11)) ^ ((0x20202020u ^ (0x20202020u >> 11)) >> 16)));
    }
    {
        unsigned char g[16], g2[16];
        pdbGuidOf({1, 2, 3}, g);
        pdbGuidOf({1, 2, 3}, g2);
        check("a GUID is repeatable", std::memcmp(g, g2, 16) == 0);
        check("a GUID has version 4 and the RFC 4122 variant", (g[7] >> 4) == 4 && (g[8] & 0xC0) == 0x80);
        pdbGuidOf({1, 2, 4}, g2);
        check("another input, another GUID", std::memcmp(g, g2, 16) != 0);
    }

    x64::PeOptions po;
    po.systemVInside = true;
    po.imports = {"ExitProcess"};
    po.pdbPath = "C:\\build\\prog.pdb";
    po.pdbSourceDir = "C:\\src";
    std::string error;
    Bytes pdb;
    Bytes exe = x64::peExecutable(program(), error, po, pdb);
    check("the .exe and its PDB are built", !exe.empty() && !pdb.empty(), error);
    Bytes pdb2;
    Bytes exe2 = x64::peExecutable(program(), error, po, pdb2);
    check("the same module gives the same .exe and PDB", exe == exe2 && pdb == pdb2);
    {
        x64::PeOptions plain = po;
        plain.pdbPath.clear();
        Bytes none;
        Bytes exe3 = x64::peExecutable(program(), error, plain, none);
        check("without pdbPath: no PDB", !exe3.empty() && none.empty());
        check("without pdbPath: the .exe of the plain overload", exe3 == x64::peExecutable(program(), error, plain));
    }

    // the RSDS record in the .exe: "RSDS", the GUID, the age, the path
    std::size_t rsds = 0;
    for (std::size_t i = 0; i + 4 < exe.size() && !rsds; ++i)
        if (std::memcmp(exe.data() + i, "RSDS", 4) == 0) rsds = i;
    check("the .exe has an RSDS record", rsds != 0);
    check("it names the PDB", rsds && std::string(reinterpret_cast<const char*>(exe.data() + rsds + 24)) == po.pdbPath);

    std::vector<Bytes> s = streams(pdb);
    check("the PDB is an MSF file with 12 streams", s.size() == 12);
    if (s.size() != 12) return okaycodegen_test::finish("pdb");
    check("PDB info: version 7.0", rd(s[1], 0, 4) == 20000404);
    check("PDB info: the .exe's GUID and age", rsds && std::memcmp(s[1].data() + 12, exe.data() + rsds + 4, 16) == 0 &&
                                                   rd(s[1], 8, 4) == rd(exe, rsds + 20, 4));
    check("PDB info: the /names stream is named", std::string(reinterpret_cast<const char*>(s[1].data() + 32)) == "/names");
    check("PDB info: feature VC140 last", rd(s[1], s[1].size() - 4, 4) == 20140508);
    // DBI
    const Bytes& dbi = s[3];
    check("DBI: header", rd(dbi, 0, 4) == 0xFFFFFFFFu && rd(dbi, 4, 4) == 19990903 && rd(dbi, 58, 2) == 0x8664);
    check("DBI: one module whose stream is 11", rd(dbi, 64 + 34, 2) == 11);
    const std::size_t symBytes = rd(dbi, 64 + 36, 4);
    const std::string modName(reinterpret_cast<const char*>(dbi.data() + 64 + 64));
    check("DBI: the module is the source file, under pdbSourceDir", modName == "C:\\src\\prog.okay", modName);
    // the module: S_GPROC32 sum and main, their locals and ranges
    const Bytes& mod = s[11];
    check("module: C13 signature", rd(mod, 0, 4) == 4);
    std::map<std::string, std::vector<std::string>> locals;  // function -> "name:flags:ranged"
    std::string cur;
    std::set<std::uint32_t> kinds;
    for (std::size_t p = 4; p + 4 <= symBytes;) {
        const std::size_t len = rd(mod, p, 2);
        const std::uint32_t kind = static_cast<std::uint32_t>(rd(mod, p + 2, 2));
        kinds.insert(kind);
        if (kind == 0x1110) cur = reinterpret_cast<const char*>(mod.data() + p + 4 + 35);
        if (kind == 0x113E) locals[cur].push_back(std::string(reinterpret_cast<const char*>(mod.data() + p + 4 + 6)) + ":" +
                                                  std::to_string(rd(mod, p + 4 + 4, 2)));
        if ((kind == 0x1141 || kind == 0x1145) && !locals[cur].empty()) locals[cur].back() += kind == 0x1141 ? ":reg" : ":mem";
        p += 2 + len;
    }
    check("module: S_OBJNAME, S_COMPILE3, S_GPROC32, S_FRAMEPROC, S_LOCAL, S_END",
          kinds.count(0x1101) && kinds.count(0x113C) && kinds.count(0x1110) && kinds.count(0x1012) && kinds.count(0x113E) &&
              kinds.count(0x0006));
    const std::vector<std::string>& sl = locals["sum"];
    check("sum: parameters a and b, each with a place", sl.size() == 2 && sl[0].compare(0, 4, "a:1:") == 0 &&
                                                            sl[1].compare(0, 4, "b:1:") == 0,
          sl.empty() ? "" : sl[0]);
    const std::vector<std::string>& ml = locals["main"];
    check("main: head and list in its frame (rbp-relative)", ml.size() >= 2 && ml[0] == "head:0:mem" && ml[1] == "list:0:mem",
          ml.empty() ? "" : ml[0]);
    // C13: the file checksums and one line table per function, with the source lines 1-6
    bool sawLines = false, sawFiles = false;
    std::set<std::uint32_t> lines;
    for (std::size_t c = symBytes; c + 8 <= mod.size() - 4;) {
        const std::uint32_t kind = static_cast<std::uint32_t>(rd(mod, c, 4));
        const std::size_t len = rd(mod, c + 4, 4);
        if (kind == 0xF4) sawFiles = true;
        if (kind == 0xF2) {
            sawLines = true;
            const std::size_t n = rd(mod, c + 8 + 12 + 4, 4);
            for (std::size_t r = 0; r < n; ++r) lines.insert(static_cast<std::uint32_t>(rd(mod, c + 8 + 12 + 12 + 8 * r + 4, 4)) & 0xFFFFFF);
        }
        c += 8 + ((len + 3) & ~static_cast<std::size_t>(3));
    }
    check("module: DEBUG_S_FILECHKSMS and DEBUG_S_LINES", sawFiles && sawLines);
    check("module: the functions' own lines and the rows' lines", lines.count(1) && lines.count(2) && lines.count(3) &&
                                                                       lines.count(5) && lines.count(6));
    // TPI: every record names only earlier records; Node is a forward reference first, then the full record
    const Bytes& tpi = s[2];
    std::vector<std::pair<std::uint32_t, std::string>> udts;  // kind and name of each structure or enum record, in order
    bool earlier = true;
    std::uint32_t ti = 0x1000;
    std::set<std::string> enumerators;  // "name=value" of every LF_ENUMERATE
    for (std::size_t p = 56; p + 4 <= tpi.size(); ++ti) {
        const std::size_t len = rd(tpi, p, 2);
        const std::uint32_t kind = static_cast<std::uint32_t>(rd(tpi, p + 2, 2));
        const std::size_t b = p + 4;
        if (kind == 0x1002 || kind == 0x1503) earlier = earlier && rd(tpi, b, 4) < ti;
        if (kind == 0x1505) {
            const bool fwd = rd(tpi, b + 2, 2) & 0x80;
            udts.push_back({kind, std::string(fwd ? "fwd " : "") + reinterpret_cast<const char*>(tpi.data() + b + 18)});
            earlier = earlier && rd(tpi, b + 4, 4) < ti;
        }
        if (kind == 0x1203) {  // a field list: read each LF_ENUMERATE's value (a numeric leaf) and name
            for (std::size_t q = b; q + 2 <= p + 2 + len;) {
                if (tpi[q] >= 0xF0) {
                    ++q;
                    continue;
                }
                const std::uint32_t sub = static_cast<std::uint32_t>(rd(tpi, q, 2));
                if (sub != 0x1502) break;
                q += 4;
                std::uint64_t leaf = rd(tpi, q, 2);
                std::int64_t v = static_cast<std::int64_t>(leaf);
                q += 2;
                if (leaf == 0x8000) v = static_cast<std::int8_t>(tpi[q]), q += 1;
                else if (leaf == 0x8001) v = static_cast<std::int16_t>(rd(tpi, q, 2)), q += 2;
                else if (leaf == 0x8002) v = static_cast<std::int64_t>(rd(tpi, q, 2)), q += 2;
                else if (leaf == 0x8003) v = static_cast<std::int32_t>(rd(tpi, q, 4)), q += 4;
                else if (leaf == 0x8004) v = static_cast<std::int64_t>(rd(tpi, q, 4)), q += 4;
                else if (leaf == 0x8009 || leaf == 0x800A) v = static_cast<std::int64_t>(rd(tpi, q, 8)), q += 8;
                else if (leaf >= 0x8000) break;
                const std::string name(reinterpret_cast<const char*>(tpi.data() + q));
                enumerators.insert(name + "=" + std::to_string(v));
                q += name.size() + 1;
            }
        }
        if (kind == 0x1507) udts.push_back({kind, (rd(tpi, b + 2, 2) & 0x80 ? "fwd " : "") + std::string(reinterpret_cast<const char*>(tpi.data() + b + 12))});
        p += 2 + len;
    }
    check("TPI: references only to earlier records (Node points at itself)", earlier);
    bool order = false;
    for (std::size_t i = 0; i < udts.size(); ++i)
        for (std::size_t j = i + 1; j < udts.size(); ++j) order = order || (udts[i].second == "fwd Node" && udts[j].second == "Node");
    check("TPI: Node's forward reference, then Node", order);
    bool color = false;
    for (const auto& u : udts) color = color || u.second == "Color";
    check("TPI: the enum Color", color);
    check("TPI: Color's enumerators with their values (0, a 4-byte leaf, a negative leaf)",
          enumerators.count("Red=0") && enumerators.count("Big=100000") && enumerators.count("Low=-3"));
    check("TPI: a hash stream with a value per record", rd(tpi, 20, 2) == 6 && s[6].size() >= 4 * (ti - 0x1000));

    // refusals: no main; code outside every section
    {
        Module none = program();
        none.funcs.pop_back();
        Bytes p;
        std::string e;
        check("no main: refused", x64::peExecutable(none, e, po, p).empty() && p.empty() && e == "missing main");
        Image im;
        im.bytes.assign(16, 0x90);
        PdbInput in;
        in.image = &im;
        in.codeEnd = 16;
        in.codeRva = 0x5000;  // no section there
        Bytes hdr(40, 0);
        hdr[12] = 0x00;
        hdr[13] = 0x10;  // a section at 0x1000
        hdr[8] = 0x00;
        hdr[9] = 0x10;  // of 0x1000 bytes
        in.sectionHeaders = hdr;
        check("code in no section: refused", writePdb(in, e).empty() && !e.empty());
    }
    return okaycodegen_test::finish("pdb");
}
