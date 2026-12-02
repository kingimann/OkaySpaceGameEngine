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
// Prints one line "ok: N rows" or a reason on standard error; exit code 1 on a failure.
// Written from the DWARF Debugging Information Format, version 5, sections 6.2 and 7.22 (the line number program header and
// opcodes), 7.6 (LEB128), and the System V ELF gABI (section headers). Our own code; it shares nothing with the writer.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace {

using Bytes = std::vector<unsigned char>;

std::uint64_t le(const Bytes& b, std::size_t at, int n) {
    std::uint64_t v = 0;
    for (int i = n - 1; i >= 0; --i) v = (v << 8) | b[at + static_cast<std::size_t>(i)];
    return v;
}

int fail(const std::string& why) {
    std::fprintf(stderr, "%s\n", why.c_str());
    return 1;
}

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
    if (argc < 2) return fail("usage: check_dwarf <executable> [expected.rows]");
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
    std::uint64_t lineOff = 0, lineSize = 0;
    bool found = false;
    for (std::uint64_t i = 0; i < shnum; ++i) {
        std::uint64_t nameAt = sh(i, 0, 4);
        if (nameAt >= strSize) return fail("a section name is outside the name table");
        std::string name(reinterpret_cast<const char*>(&b[static_cast<std::size_t>(strOff + nameAt)]));
        if (name == ".debug_line") {
            lineOff = sh(i, 24, 8);
            lineSize = sh(i, 32, 8);
            found = true;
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

    // ---- the expected rows
    int checked = 0;
    if (argc >= 3) {
        std::ifstream ex(argv[2]);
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
    std::printf("ok: %zu rows, %zu functions, %d expected rows found\n", rows.size(), funcs.size(), checked);
    return 0;
}
