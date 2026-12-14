// check_dwarf: our own reader for the .debug_line section the native compiler writes, and a cross-check with the run-time
// trace table the panic routine walks.
//   check_dwarf <executable> [expected.rows]
// It reads the ELF section headers, finds `.debug_line`, and decodes the line number program as DWARF 5 (section 6.2: the
// header with its directory and file tables, then the standard, extended and special opcodes run through the state
// machine). It then checks:
//   - the header is what we write: version 5, 8-byte addresses, the one sequence ends with DW_LNE_end_sequence, the rows'
//     addresses never go down, every file index names a file of the table;
//   - the trace table inside the executable (found by its "OKTR" magic) has exactly the same rows, in the same order,
//     and the same file names;
//   - for each line `FUNCTION LINE:COL` of expected.rows: a row at that line and column exists, and its address lies inside
//     the function of that name in the trace table (the table's function ranges).
// When the executable has .debug_info and .debug_abbrev (x86-64 and AArch64 programs), it also decodes them as DWARF 5 (7.5: the unit
// header, the abbreviation table and every entry with its attribute forms) and checks: version 5, one compile unit whose
// line table is .debug_line at offset 0 and whose range covers the code, every type reference lands on an entry, every
// subprogram starts where a function of the trace table starts and ends inside the code, every location is a known
// DWARF expression, and every location list in .debug_loclists has a valid header and ranges inside its subprogram;
// and for each line `FUNCTION VARIABLE TYPE` of an expected.vars file (an argument ending in .vars):
// the subprogram of that name has that parameter or variable, with a location, of a type of that name (a pointer is
// `*T`, an array `T[N]`).
// Prints one line "ok: N rows" or a reason on standard error; exit code 1 on a failure.
// Written from the DWARF Debugging Information Format, version 5, sections 6.2 and 7.22 (the line number program header and
// opcodes), 7.6 (LEB128), 7.5 (debugging information entries and their forms), 2.5 and 2.6.2 (location expressions and lists), 7.29 (.debug_loclists), and the System
// V ELF gABI (section headers). Our own code; it shares nothing with the writer.
#include "reader_util.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace {

using Bytes = std::vector<unsigned char>;

struct Cursor {
    const Bytes& b;
    std::size_t at;
    std::size_t end;
    bool bad = false;
    Cursor(const Bytes& bytes, std::size_t from, std::size_t to) : b(bytes), at(from), end(to) {}
    std::uint64_t u(int n) {
        if (at + static_cast<std::size_t>(n) > end) {
            bad = true;
            return 0;
        }
        std::uint64_t v = le(b, at, n);
        at += static_cast<std::size_t>(n);
        return v;
    }
    std::uint64_t uleb() {
        std::uint64_t v = 0;
        int shift = 0;
        for (;;) {
            if (at >= end) {
                bad = true;
                return v;
            }
            unsigned char c = b[at++];
            if (shift < 64) v |= static_cast<std::uint64_t>(c & 0x7f) << shift;
            shift += 7;
            if (!(c & 0x80)) return v;
        }
    }
    std::int64_t sleb() {
        std::int64_t v = 0;
        int shift = 0;
        for (;;) {
            if (at >= end) {
                bad = true;
                return v;
            }
            unsigned char c = b[at++];
            if (shift < 64) v |= static_cast<std::int64_t>(c & 0x7f) << shift;
            shift += 7;
            if (!(c & 0x80)) {
                if (shift < 64 && (c & 0x40)) v |= -(static_cast<std::int64_t>(1) << shift);
                return v;
            }
        }
    }
    std::string cstr() {
        std::string s;
        while (at < end && b[at]) s += static_cast<char>(b[at++]);
        if (at >= end) bad = true;
        else ++at;
        return s;
    }
};

struct Row {
    std::uint64_t addr = 0;
    std::uint64_t file = 0;
    std::uint64_t line = 0;
    std::uint64_t col = 0;
};

struct Func {
    std::uint64_t start = 0, end = 0;
    std::string name;
};

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return fail("usage: check_dwarf <executable> [expected.rows] [expected.vars]");
    std::string rowsPath, varsPath;
    for (int i = 2; i < argc; ++i) {
        std::string a = argv[i];
        if (a.size() > 5 && a.compare(a.size() - 5, 5, ".vars") == 0) varsPath = a;
        else rowsPath = a;
    }
    std::ifstream in(argv[1], std::ios::binary);
    Bytes b((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (b.size() < 64 || b[0] != 0x7F || b[1] != 'E' || b[2] != 'L' || b[3] != 'F') return fail("not an ELF file");
    std::uint64_t shoff = le(b, 40, 8);
    std::uint64_t shentsize = le(b, 58, 2);
    std::uint64_t shnum = le(b, 60, 2);
    std::uint64_t shstrndx = le(b, 62, 2);
    if (shoff == 0 || shnum == 0) return fail("no section headers");
    if (shentsize < 64 || shoff + shentsize * shnum > b.size()) return fail("bad section header table");
    auto sh = [&](std::uint64_t i, std::size_t field, int n) { return le(b, static_cast<std::size_t>(shoff + i * shentsize) + field, n); };
    if (shstrndx >= shnum) return fail("bad section name table index");
    std::uint64_t strOff = sh(shstrndx, 24, 8), strSize = sh(shstrndx, 32, 8);
    if (strOff + strSize > b.size()) return fail("section name table is outside the file");
    std::uint64_t lineOff = 0, lineSize = 0, infoOff = 0, infoSize = 0, abbrevOff = 0, abbrevSize = 0, listsOff = 0, listsSize = 0;
    bool haveLists = false;
    bool found = false, haveInfo = false;
    for (std::uint64_t i = 0; i < shnum; ++i) {
        std::uint64_t nameAt = sh(i, 0, 4);
        if (nameAt >= strSize) return fail("a section name is outside the name table");
        std::string name(reinterpret_cast<const char*>(&b[static_cast<std::size_t>(strOff + nameAt)]));
        if (name == ".debug_line") {
            lineOff = sh(i, 24, 8);
            lineSize = sh(i, 32, 8);
            found = true;
        }
        if (name == ".debug_info") {
            infoOff = sh(i, 24, 8);
            infoSize = sh(i, 32, 8);
            haveInfo = true;
        }
        if (name == ".debug_loclists") {
            listsOff = sh(i, 24, 8);
            listsSize = sh(i, 32, 8);
            haveLists = true;
        }
        if (name == ".debug_abbrev") {
            abbrevOff = sh(i, 24, 8);
            abbrevSize = sh(i, 32, 8);
        }
    }
    if (!found) return fail("no .debug_line section");
    if (lineOff + lineSize > b.size()) return fail(".debug_line is outside the file");

    // ---- the line number program header (DWARF 5, 6.2.4)
    Cursor c(b, static_cast<std::size_t>(lineOff), static_cast<std::size_t>(lineOff + lineSize));
    std::uint64_t unitLength = c.u(4);
    if (unitLength == 0xffffffffu) return fail("64-bit DWARF is not written by us");
    std::size_t unitEnd = c.at + static_cast<std::size_t>(unitLength);
    if (unitEnd != static_cast<std::size_t>(lineOff + lineSize)) return fail("unit_length does not cover the section");
    if (c.u(2) != 5) return fail("version is not 5");
    if (c.u(1) != 8) return fail("address_size is not 8");
    if (c.u(1) != 0) return fail("segment_selector_size is not 0");
    std::uint64_t headerLength = c.u(4);
    std::size_t programStart = c.at + static_cast<std::size_t>(headerLength);
    int minInst = static_cast<int>(c.u(1));
    int maxOps = static_cast<int>(c.u(1));
    c.u(1);  // default_is_stmt
    int lineBase = static_cast<int>(static_cast<signed char>(c.u(1)));
    int lineRange = static_cast<int>(c.u(1));
    int opcodeBase = static_cast<int>(c.u(1));
    if (minInst != 1 || maxOps != 1 || lineRange == 0 || opcodeBase < 10) return fail("header fields are not the ones we write");
    std::vector<int> stdLengths(static_cast<std::size_t>(opcodeBase), 0);
    for (int i = 1; i < opcodeBase; ++i) stdLengths[static_cast<std::size_t>(i)] = static_cast<int>(c.u(1));
    auto readEntries = [&](std::vector<std::string>& paths, const char* what) -> bool {
        int formatCount = static_cast<int>(c.u(1));
        std::vector<std::pair<std::uint64_t, std::uint64_t>> formats;
        for (int i = 0; i < formatCount; ++i) {
            std::uint64_t type = c.uleb(), form = c.uleb();
            formats.push_back({type, form});
        }
        std::uint64_t count = c.uleb();
        for (std::uint64_t e = 0; e < count && !c.bad; ++e) {
            std::string path;
            for (const auto& f : formats) {
                if (f.second == 0x08) {  // DW_FORM_string
                    std::string s = c.cstr();
                    if (f.first == 1) path = s;  // DW_LNCT_path
                } else if (f.second == 0x0f) {   // DW_FORM_udata
                    c.uleb();
                } else {
                    std::fprintf(stderr, "unknown form 0x%llx in the %s table\n", static_cast<unsigned long long>(f.second), what);
                    return false;
                }
            }
            paths.push_back(path);
        }
        return !c.bad;
    };
    std::vector<std::string> dirs, files;
    if (!readEntries(dirs, "directory") || !readEntries(files, "file name")) return fail("the directory or file table is cut short");
    if (c.at != programStart) return fail("header_length does not end at the program");
    if (dirs.empty() || files.empty()) return fail("no directories or no files in the header");

    // ---- run the program (6.2.2 state machine, 6.2.5 opcodes)
    std::vector<Row> rows;
    std::uint64_t address = 0, file = 1, line = 1, column = 0;
    bool ended = false, haveAddress = false;
    while (c.at < unitEnd && !c.bad) {
        if (ended) return fail("opcodes after end_sequence (we write one sequence)");
        unsigned op = static_cast<unsigned>(c.u(1));
        auto emit = [&]() { rows.push_back(Row{address, file, line, column}); };
        if (op >= static_cast<unsigned>(opcodeBase)) {  // special opcode
            unsigned adj = op - static_cast<unsigned>(opcodeBase);
            address += (adj / static_cast<unsigned>(lineRange)) * static_cast<unsigned>(minInst);
            line = static_cast<std::uint64_t>(static_cast<std::int64_t>(line) + lineBase + static_cast<int>(adj % static_cast<unsigned>(lineRange)));
            emit();
        } else if (op == 0) {  // extended
            std::uint64_t len = c.uleb();
            std::size_t next = c.at + static_cast<std::size_t>(len);
            unsigned sub = static_cast<unsigned>(c.u(1));
            if (sub == 1) {  // DW_LNE_end_sequence
                emit();
                ended = true;
            } else if (sub == 2) {  // DW_LNE_set_address
                address = c.u(8);
                haveAddress = true;
            } else if (sub == 4) {  // DW_LNE_set_discriminator
                c.uleb();
            } else {
                return fail("an extended opcode we do not write: " + std::to_string(sub));
            }
            if (c.at != next) return fail("an extended opcode has the wrong length");
        } else if (op == 1) {
            emit();  // DW_LNS_copy
        } else if (op == 2) {
            address += c.uleb() * static_cast<std::uint64_t>(minInst);  // DW_LNS_advance_pc
        } else if (op == 3) {
            line = static_cast<std::uint64_t>(static_cast<std::int64_t>(line) + c.sleb());  // DW_LNS_advance_line
        } else if (op == 4) {
            file = c.uleb();  // DW_LNS_set_file
        } else if (op == 5) {
            column = c.uleb();  // DW_LNS_set_column
        } else if (op == 6 || op == 7 || op == 10 || op == 11) {
            // negate_stmt, set_basic_block, set_prologue_end, set_epilogue_begin: no operands
        } else if (op == 8) {
            address += ((255u - static_cast<unsigned>(opcodeBase)) / static_cast<unsigned>(lineRange)) * static_cast<unsigned>(minInst);
        } else if (op == 9) {
            address += c.u(2);  // DW_LNS_fixed_advance_pc
        } else if (op == 12) {
            c.uleb();  // DW_LNS_set_isa
        } else {
            for (int k = 0; k < stdLengths[op]; ++k) c.uleb();
        }
    }
    if (c.bad) return fail("the line number program is cut short");
    if (!ended) return fail("the sequence has no end_sequence");
    if (!haveAddress) return fail("no DW_LNE_set_address");
    if (rows.size() < 2) return fail("fewer than two rows");
    Row last = rows.back();
    rows.pop_back();  // the end_sequence row marks the end of the code, it is not a source row
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (i > 0 && rows[i].addr < rows[i - 1].addr) return fail("row addresses go down at row " + std::to_string(i));
        if (rows[i].file >= files.size()) return fail("row " + std::to_string(i) + " names a file outside the table");
        if (rows[i].line == 0) return fail("row " + std::to_string(i) + " has line 0");
    }
    if (last.addr < rows.back().addr) return fail("end_sequence is before the last row");

    // ---- the run-time table: find "OKTR" at an 8-aligned place + 8
    std::size_t tab = std::string::npos;
    for (std::size_t p = 8; p + 48 <= b.size(); p += 8) {
        if (b[p] == 'O' && b[p + 1] == 'K' && b[p + 2] == 'T' && b[p + 3] == 'R') {
            tab = p - 8;
            break;
        }
    }
    if (tab == std::string::npos) return fail("no trace table (OKTR) in the executable");
    std::uint64_t startOff = le(b, tab + 16, 4), nFuncs = le(b, tab + 20, 4), nRows = le(b, tab + 24, 4);
    std::uint64_t nFiles = le(b, tab + 28, 4), funcsOff = le(b, tab + 32, 4), rowsOff = le(b, tab + 36, 4);
    std::uint64_t filesOff = le(b, tab + 40, 4), codeEnd = le(b, tab + 44, 4);
    if (tab + funcsOff + nFuncs * 16 > b.size() || tab + rowsOff + nRows * 16 > b.size() || tab + filesOff + nFiles * 8 > b.size())
        return fail("the trace table is cut short");
    std::uint64_t startAddr = le(b, tab, 8);
    const std::uint64_t base = startAddr - startOff;  // the address of image offset 0
    auto str = [&](std::uint64_t off, std::uint64_t len) {
        if (tab + off + len > b.size()) return std::string("?");
        return std::string(reinterpret_cast<const char*>(&b[static_cast<std::size_t>(tab + off)]), static_cast<std::size_t>(len));
    };
    std::vector<std::string> tfiles;
    for (std::uint64_t i = 0; i < nFiles; ++i)
        tfiles.push_back(str(le(b, static_cast<std::size_t>(tab + filesOff + i * 8), 4), le(b, static_cast<std::size_t>(tab + filesOff + i * 8 + 4), 4)));
    if (nRows != rows.size()) return fail("the table has " + std::to_string(nRows) + " rows, .debug_line has " + std::to_string(rows.size()));
    if (tfiles.size() != files.size()) return fail("the table has " + std::to_string(tfiles.size()) + " files, .debug_line has " + std::to_string(files.size()));
    for (std::size_t i = 0; i < files.size(); ++i)
        if (tfiles[i] != files[i]) return fail("file " + std::to_string(i) + " is '" + tfiles[i] + "' in the table and '" + files[i] + "' in .debug_line");
    for (std::uint64_t i = 0; i < nRows; ++i) {
        std::size_t at = static_cast<std::size_t>(tab + rowsOff + i * 16);
        std::uint64_t a = le(b, at, 4) + base;
        if (a != rows[static_cast<std::size_t>(i)].addr || le(b, at + 4, 4) != rows[static_cast<std::size_t>(i)].file ||
            le(b, at + 8, 4) != rows[static_cast<std::size_t>(i)].line || le(b, at + 12, 4) != rows[static_cast<std::size_t>(i)].col)
            return fail("row " + std::to_string(i) + " differs between the table and .debug_line");
    }
    if (last.addr != codeEnd + base) return fail("end_sequence is not at the end of the code");
    std::vector<Func> funcs;
    for (std::uint64_t i = 0; i < nFuncs; ++i) {
        std::size_t at = static_cast<std::size_t>(tab + funcsOff + i * 16);
        Func f;
        f.start = le(b, at, 4) + base;
        f.end = le(b, at + 4, 4) + base;
        f.name = str(le(b, at + 8, 4), le(b, at + 12, 4));
        if (f.end <= f.start) return fail("function " + f.name + " has an empty range");
        if (!funcs.empty() && f.start < funcs.back().end) return fail("function ranges overlap at " + f.name);
        funcs.push_back(f);
    }

    // ---- .debug_abbrev and .debug_info (DWARF 5, 7.5)
    struct Die {
        unsigned tag = 0;
        std::size_t parent = 0;  // index of the parent entry + 1 (0: none)
        std::string name;
        std::uint64_t lowPc = 0, highPc = 0, typeRef = 0, count = 0;
        bool hasLow = false, hasType = false, hasLoc = false, hasList = false;
        std::uint64_t listAt = 0;  // a location list: its offset in .debug_loclists
        std::vector<unsigned char> loc;
    };
    std::vector<Die> dies;
    std::map<std::uint64_t, std::size_t> dieAt;  // unit offset -> index
    std::size_t subprograms = 0, variables = 0;
    if (haveInfo) {
        if (infoOff + infoSize > b.size() || abbrevOff + abbrevSize > b.size()) return fail(".debug_info or .debug_abbrev is outside the file");
        struct Abbrev {
            unsigned tag = 0;
            bool children = false;
            std::vector<std::pair<std::uint64_t, std::uint64_t>> attrs;
        };
        std::map<std::uint64_t, Abbrev> abbrevs;
        Cursor a(b, static_cast<std::size_t>(abbrevOff), static_cast<std::size_t>(abbrevOff + abbrevSize));
        for (;;) {
            std::uint64_t code = a.uleb();
            if (a.bad) return fail(".debug_abbrev is cut short");
            if (code == 0) break;
            Abbrev ab;
            ab.tag = static_cast<unsigned>(a.uleb());
            ab.children = a.u(1) != 0;
            for (;;) {
                std::uint64_t at = a.uleb(), form = a.uleb();
                if (a.bad) return fail(".debug_abbrev is cut short");
                if (at == 0 && form == 0) break;
                ab.attrs.push_back({at, form});
            }
            if (abbrevs.count(code)) return fail("abbreviation code " + std::to_string(code) + " is defined twice");
            abbrevs[code] = ab;
        }
        Cursor d(b, static_cast<std::size_t>(infoOff), static_cast<std::size_t>(infoOff + infoSize));
        std::uint64_t len = d.u(4);
        if (len + 4 != infoSize) return fail(".debug_info: unit_length does not cover the section (one unit)");
        if (d.u(2) != 5) return fail(".debug_info: version is not 5");
        if (d.u(1) != 1) return fail(".debug_info: unit_type is not DW_UT_compile");
        if (d.u(1) != 8) return fail(".debug_info: address_size is not 8");
        if (d.u(4) != 0) return fail(".debug_info: debug_abbrev_offset is not 0");
        std::vector<std::size_t> parents;  // open entries with children
        std::vector<std::pair<std::uint64_t, std::size_t>> refs;  // (target unit offset, referring entry)
        while (d.at < d.end && !d.bad) {
            const std::uint64_t off = d.at - infoOff;
            std::uint64_t code = d.uleb();
            if (code == 0) {
                if (parents.empty()) return fail(".debug_info: a 0 entry with no open parent");
                parents.pop_back();
                continue;
            }
            auto it = abbrevs.find(code);
            if (it == abbrevs.end()) return fail(".debug_info: unknown abbreviation code " + std::to_string(code));
            Die die;
            die.tag = it->second.tag;
            die.parent = parents.empty() ? 0 : parents.back() + 1;
            std::uint64_t stmtList = 1;
            for (const auto& at : it->second.attrs) {
                std::uint64_t v = 0;
                switch (at.second) {
                case 0x01: v = d.u(8); break;                    // addr
                case 0x05: v = d.u(2); break;                    // data2
                case 0x06: v = d.u(4); break;                    // data4
                case 0x07: v = d.u(8); break;                    // data8
                case 0x0b: v = d.u(1); break;                    // data1
                case 0x0d: v = static_cast<std::uint64_t>(d.sleb()); break;  // sdata
                case 0x0f: v = d.uleb(); break;                  // udata
                case 0x13: v = d.u(4); refs.push_back({v, dies.size()}); break;  // ref4
                case 0x17:                                       // sec_offset
                    v = d.u(4);
                    if (at.first == 0x02) { die.hasList = true; die.listAt = v; }
                    break;
                case 0x19: v = 1; break;                         // flag_present
                case 0x08: {                                     // string
                    std::string text = d.cstr();
                    if (at.first == 0x03) die.name = text;
                    break;
                }
                case 0x18: {                                     // exprloc
                    std::uint64_t n = d.uleb();
                    if (d.at + n > d.end) return fail(".debug_info: an expression is cut short");
                    die.loc.assign(b.begin() + static_cast<std::ptrdiff_t>(d.at), b.begin() + static_cast<std::ptrdiff_t>(d.at + n));
                    d.at += static_cast<std::size_t>(n);
                    if (at.first == 0x02) die.hasLoc = true;
                    else if (at.first == 0x40) die.loc.clear();  // the frame base: checked below with the others
                    break;
                }
                default: return fail(".debug_info: a form we do not write: " + std::to_string(at.second));
                }
                if (at.first == 0x11) { die.lowPc = v; die.hasLow = true; }
                if (at.first == 0x12) die.highPc = v;
                if (at.first == 0x49) { die.typeRef = v; die.hasType = true; }
                if (at.first == 0x37) die.count = v;
                if (at.first == 0x10) stmtList = v;
            }
            if (die.tag == 0x11 && stmtList != 0) return fail(".debug_info: the compile unit's DW_AT_stmt_list is not 0");
            dieAt[off] = dies.size();
            dies.push_back(die);
            if (it->second.children) parents.push_back(dies.size() - 1);
        }
        if (d.bad) return fail(".debug_info is cut short");
        if (!parents.empty()) return fail(".debug_info: an entry's children are not closed");
        if (dies.empty() || dies[0].tag != 0x11) return fail(".debug_info: the first entry is not a compile unit");
        for (const auto& r : refs)
            if (!dieAt.count(r.first)) return fail(".debug_info: a reference to offset " + std::to_string(r.first) + " lands on no entry");
        if (dies[0].lowPc != base) return fail(".debug_info: the compile unit does not start at the code");
        // location lists (DWARF 5, 2.6.2 and 7.29): the header, then for each variable that has one, DW_LLE_start_length
        // entries (the only kind we write), each range inside its subprogram, ended by DW_LLE_end_of_list
        bool anyList = false;
        for (const Die& die : dies) anyList = anyList || die.hasList;
        if (anyList) {
            if (!haveLists) return fail(".debug_info: a location list but no .debug_loclists section");
            if (listsOff + listsSize > b.size()) return fail(".debug_loclists is outside the file");
            Cursor h(b, static_cast<std::size_t>(listsOff), static_cast<std::size_t>(listsOff + listsSize));
            if (h.u(4) + 4 != listsSize) return fail(".debug_loclists: unit_length does not cover the section");
            if (h.u(2) != 5 || h.u(1) != 8 || h.u(1) != 0 || h.u(4) != 0)
                return fail(".debug_loclists: the header is not version 5, address size 8, no segments, no offsets");
            for (Die& die : dies) {
                if (!die.hasList) continue;
                if (die.parent == 0 || dies[die.parent - 1].tag != 0x2e)
                    return fail(".debug_info: variable " + die.name + " with a location list is not in a subprogram");
                const Die& sp = dies[die.parent - 1];
                if (die.listAt < 12 || die.listAt >= listsSize) return fail(".debug_info: variable " + die.name + "'s location list is outside .debug_loclists");
                Cursor l(b, static_cast<std::size_t>(listsOff + die.listAt), static_cast<std::size_t>(listsOff + listsSize));
                int entries = 0;
                for (;;) {
                    unsigned kind = static_cast<unsigned>(l.u(1));
                    if (l.bad) return fail(".debug_loclists: the list of " + die.name + " is cut short");
                    if (kind == 0x00) break;
                    if (kind != 0x08) return fail(".debug_loclists: the list of " + die.name + " has an entry kind we do not write: " + std::to_string(kind));
                    std::uint64_t from = l.u(8), len = l.uleb(), n = l.uleb();
                    if (l.bad || l.at + n > l.end) return fail(".debug_loclists: the list of " + die.name + " is cut short");
                    if (len == 0 || from < sp.lowPc || from + len > sp.lowPc + sp.highPc)
                        return fail(".debug_loclists: a range of " + die.name + " is not inside subprogram " + sp.name);
                    die.loc.insert(die.loc.end(), b.begin() + static_cast<std::ptrdiff_t>(l.at), b.begin() + static_cast<std::ptrdiff_t>(l.at + n));
                    l.at += static_cast<std::size_t>(n);
                    ++entries;
                }
                if (entries == 0) return fail(".debug_loclists: the list of " + die.name + " is empty");
                die.hasLoc = true;
            }
        }
        for (const Die& die : dies) {
            if (die.tag == 0x2e) {
                ++subprograms;
                bool known = false;
                for (const Func& f : funcs) known = known || f.start == die.lowPc;
                if (!known) return fail(".debug_info: subprogram " + die.name + " does not start where a function starts");
                if (die.lowPc + die.highPc > codeEnd + base) return fail(".debug_info: subprogram " + die.name + " ends after the code");
            }
            if ((die.tag == 0x05 || die.tag == 0x34) && die.hasLoc) {
                ++variables;
                // the location: one of the operations we write (DW_OP_reg*, breg*, regx, bregx, fbreg, deref)
                Cursor e(die.loc, 0, die.loc.size());
                while (e.at < e.end && !e.bad) {
                    unsigned op = static_cast<unsigned>(e.u(1));
                    if (op >= 0x50 && op <= 0x6f) continue;
                    if (op >= 0x70 && op <= 0x8f) { e.sleb(); continue; }
                    if (op == 0x90) { e.uleb(); continue; }
                    if (op == 0x92) { e.uleb(); e.sleb(); continue; }
                    if (op == 0x91) { e.sleb(); continue; }
                    if (op == 0x06) continue;
                    return fail(".debug_info: variable " + die.name + " has an unknown location operation " + std::to_string(op));
                }
                if (e.bad) return fail(".debug_info: variable " + die.name + " has a cut-short location");
            }
        }
    }
    // The name a debugger shows for the type at a unit offset.
    std::function<std::string(std::uint64_t, int)> typeName = [&](std::uint64_t off, int depth) -> std::string {
        auto it = dieAt.find(off);
        if (it == dieAt.end() || depth > 8) return "?";
        const Die& t = dies[it->second];
        if (t.tag == 0x0f) return t.hasType ? "*" + typeName(t.typeRef, depth + 1) : "*void";
        if (t.tag == 0x01) {
            std::uint64_t n = 0;
            for (std::size_t k = it->second + 1; k < dies.size() && dies[k].parent == it->second + 1; ++k)
                if (dies[k].tag == 0x21) n = dies[k].count;
            return typeName(t.typeRef, depth + 1) + "[" + std::to_string(n) + "]";
        }
        return t.name;
    };
    int varsChecked = 0;
    if (!varsPath.empty()) {
        if (!haveInfo) return fail("no .debug_info section");
        std::ifstream ex(varsPath);
        std::string text;
        while (std::getline(ex, text)) {
            if (text.empty() || text[0] == '#') continue;
            std::istringstream ls(text);
            std::string fn, var, type;
            ls >> fn >> var >> type;
            if (type.empty()) return fail("bad line in the vars file: " + text);
            bool sub = false, ok = false;
            std::string got;
            for (std::size_t k = 0; k < dies.size(); ++k) {
                if (dies[k].tag != 0x2e || dies[k].name != fn) continue;
                sub = true;
                for (std::size_t j = k + 1; j < dies.size() && dies[j].parent == k + 1; ++j) {
                    if ((dies[j].tag != 0x05 && dies[j].tag != 0x34) || dies[j].name != var) continue;
                    got = typeName(dies[j].typeRef, 0) + (dies[j].hasLoc ? "" : " (no location)");
                    ok = ok || (dies[j].hasLoc && typeName(dies[j].typeRef, 0) == type);
                }
            }
            if (!sub) return fail("no subprogram '" + fn + "' in .debug_info");
            if (!ok) return fail("subprogram " + fn + ": no variable " + var + " of type " + type + " with a location (found: " +
                                 (got.empty() ? "none" : got) + ")");
            ++varsChecked;
        }
    }

    // ---- the expected rows
    int checked = 0;
    if (!rowsPath.empty()) {
        std::ifstream ex(rowsPath);
        std::string text;
        while (std::getline(ex, text)) {
            if (text.empty() || text[0] == '#') continue;
            std::istringstream ls(text);
            std::string fn, pos;
            ls >> fn >> pos;
            std::size_t colon = pos.find(':');
            if (fn.empty() || colon == std::string::npos) return fail("bad line in the rows file: " + text);
            std::uint64_t wantLine = std::stoull(pos.substr(0, colon)), wantCol = std::stoull(pos.substr(colon + 1));
            const Func* f = nullptr;
            for (const Func& g : funcs)
                if (g.name == fn) f = &g;
            if (!f) return fail("no function '" + fn + "' in the table");
            bool ok = false;
            for (const Row& r : rows)
                if (r.line == wantLine && r.col == wantCol && r.addr >= f->start && r.addr < f->end) ok = true;
            if (!ok) return fail("no row " + pos + " inside " + fn);
            ++checked;
        }
    }
    std::printf("ok: %zu rows, %zu functions, %d expected rows found", rows.size(), funcs.size(), checked);
    if (haveInfo)
        std::printf("; .debug_info: %zu entries, %zu subprograms, %zu located variables, %d expected variables found",
                    dies.size(), subprograms, variables, varsChecked);
    std::printf("\n");
    return 0;
}
