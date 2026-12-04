// Fuzzer for OkayScript's native compiler (`okayscript check` / `okayscript build`) and its language server
// (`okayscript lsp`). Hand-over task 1 on issue 422 (security: with an editor plug-in, the language server reads
// whatever someone types, so neither it nor the compiler may crash, hang or touch memory it does not own).
//
//   fuzz_okayscript compile --okayscript PATH --seeds DIR [--seeds DIR...] [--rounds N] [--seed S] [--out DIR]
//                           [--timeout-ms T]
//   fuzz_okayscript lsp     --okayscript PATH --seeds DIR [...] [--rounds N] [--seed S] [--out DIR] [--timeout-ms T]
//
// compile: each round takes a seed program (every .okay file in the --seeds folders), damages it with one to four
//          mutations (bytes flipped, inserted, cut, repeated; a word swapped for a keyword, type, operator or edge
//          number; lines cut, repeated, swapped or taken from another seed; a region wrapped in very deep nesting;
//          the file cut short; half the rounds make one gentle edit only) and runs `okayscript check` on it (one round in four: `okayscript build`, so the
//          lowering and code generation see programs that check cleanly too). Exit code 0 (accepted) and 2 (refused
//          with a message) are fine. Anything else is a finding: a signal (crash, abort from an uncaught exception),
//          a sanitizer report (the run script sets their exit code to 99), another exit code (70 is an internal
//          compiler error), or no exit within the time limit (a hang).
// lsp:     each round starts `okayscript lsp`, sends `initialize` and then 5 to 40 messages: documents opened and
//          changed with damaged seed text, hover / definition / completion / documentSymbol at random positions
//          (inside, past the end, negative, huge), messages with the wrong JSON types, unknown methods, broken JSON,
//          broken or lying Content-Length headers; then either `shutdown` + `exit` or just the end of input. Exit
//          code 0 or 1 (the protocol's two endings) is fine; a signal, a sanitizer report, another exit code or a
//          hang (no exit within the time limit after the input ends) is a finding. Its replies are read as they come
//          so a full pipe never blocks it.
//
// Every finding is saved in --out (default fuzz-findings/) as the input (compile-N.okay or lsp-N.lsp, the exact bytes
// sent) plus compile-N.txt / lsp-N.txt (what happened, and the end and the start of standard error). Exit code: 0 with no
// findings, 1 with findings, 64 for bad arguments.
//
// Written for this project from the descriptions above: a plain mutation fuzzer of our own (the random numbers are
// our own xorshift, as in okayscript/tests/test_fuzz.cpp), JSON-RPC framing from the public Language Server Protocol
// specification 3.17 (header "Content-Length: N", an empty line, N bytes of JSON). POSIX only (fork, exec, pipes,
// poll); a test tool, never built for Windows (CLAUDE.md rule 21a).
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <iostream>
#include <poll.h>
#include <signal.h>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {

struct Rng {
    std::uint64_t s;
    std::uint64_t Next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
    std::size_t Below(std::size_t n) { return n ? (std::size_t)(Next() % n) : 0; }
    bool OneIn(std::size_t n) { return Below(n) == 0; }
};

struct Options {
    std::string mode;
    std::string okayscript;
    std::vector<std::string> seedDirs;
    std::string out = "fuzz-findings";
    long rounds = 500;
    std::uint64_t seed = 0x9E3779B97F4A7C15ull;
    int timeoutMs = 10000;
};

bool ReadFile(const std::string& path, std::string& text) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    text = ss.str();
    return true;
}

bool WriteFile(const std::string& path, const std::string& text) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f << text;
    return (bool)f;
}

std::vector<std::string> LoadSeeds(const std::vector<std::string>& dirs) {
    std::vector<std::string> names;
    for (const std::string& d : dirs) {
        DIR* dir = opendir(d.c_str());
        if (!dir) continue;
        while (dirent* e = readdir(dir)) {
            std::string n = e->d_name;
            if (n.size() > 5 && n.compare(n.size() - 5, 5, ".okay") == 0) names.push_back(d + "/" + n);
        }
        closedir(dir);
    }
    std::sort(names.begin(), names.end());   // the same order every run, so a seed number repeats a run exactly
    std::vector<std::string> seeds;
    for (const std::string& n : names) {
        std::string t;
        if (ReadFile(n, t)) seeds.push_back(t);
    }
    return seeds;
}

// ---- Source mutations ------------------------------------------------------------------------------------------

// Words the damage puts in: every keyword and type the language has, operators, and values at the edges of what the
// lexer and the checker must handle (numbers that do not fit, unfinished strings and comments, odd characters).
const char* const kWords[] = {
    "module", "import", "struct", "enum", "fn", "return", "if", "else", "while", "for", "foreach", "in", "switch",
    "case", "default", "break", "continue", "const", "var", "let", "pub", "extern", "true", "false", "null", "as",
    "void", "bool", "signed", "unsigned", "char", "short", "int", "long", "float", "double", "string", "string_view",
    "i8", "i32", "u8", "u64", "f64", "str", "String", "main",  // the old names too: they are refused with OS2100
    "print", "panic", "syscall", "(", ")", "{", "}", "[", "]", "<", ">", "<<", ">>", ".", ",", ";", ":", "::", "=",
    "==", "!=", "+", "-", "*", "/", "%", "&", "|", "^", "~", "!", "&&", "||", "++", "--", "+=", "->", "=>", "?",
    "@", "#", "$", "\\", "0", "1", "-1", "255", "256", "65535", "2147483647", "2147483648", "-2147483649",
    "4294967296", "9223372036854775807", "9223372036854775808", "18446744073709551615", "18446744073709551616",
    "99999999999999999999999999999999", "0x", "0xFFFFFFFFFFFFFFFFF", "0b", "0b2", "0o9", "1e", "1e999", "1.5e-999",
    ".5", "5.", "1..2", "1_000", "\"", "\"unterminated", "\"\\", "\"\\x\"", "\"\\u{110000}\"", "'", "''", "'ab'",
    "/*", "*/", "//", "\t", "\r", "\r\n", "\n\n\n", "\xff", "\xc3", "\xe2\x82", "\xf0\x9f\x98\x80", "\x00", "\x7f",
};

const char* RandomWord(Rng& r) { return kWords[r.Below(sizeof kWords / sizeof kWords[0])]; }

std::vector<std::string> SplitLines(const std::string& s) {   // dup-allow: standalone tool built with one g++ line, links no engine code
    std::vector<std::string> lines;
    std::size_t start = 0;
    for (std::size_t i = 0; i <= s.size(); ++i)
        if (i == s.size() || s[i] == '\n') {
            lines.push_back(s.substr(start, i - start));
            start = i + 1;
        }
    return lines;
}

std::string JoinLines(const std::vector<std::string>& lines) {
    std::string s;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (i) s += '\n';
        s += lines[i];
    }
    return s;
}

bool IsWordChar(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }

// gentle: one small edit (a word swapped, a line cut, repeated or swapped), so more of the damaged programs still
// pass the checker and reach the lowering and the code generator.
std::string Mutate(const std::string& seed, const std::vector<std::string>& all, Rng& r, bool gentle = false) {
    std::string b = seed;
    const int times = gentle ? 1 : 1 + (int)r.Below(4);
    static const int kGentle[] = {4, 5, 7};
    for (int t = 0; t < times; ++t) {
        auto at = [&]() { return b.empty() ? (std::size_t)0 : r.Below(b.size()); };
        switch (gentle ? kGentle[r.Below(3)] : (int)r.Below(13)) {
            case 0:   // flip a bit
                if (!b.empty()) { std::size_t i = at(); b[i] = (char)(b[i] ^ (1 << r.Below(8))); }
                break;
            case 1:   // a random byte in
                b.insert(at(), 1, (char)r.Next());
                break;
            case 2: {   // a range out
                if (b.empty()) break;
                std::size_t i = at();
                b.erase(i, 1 + r.Below(r.OneIn(4) ? 200 : 12));
                break;
            }
            case 3: {   // a range repeated
                if (b.empty()) break;
                std::size_t i = at();
                std::size_t n = 1 + r.Below(40);
                std::string piece = b.substr(i, n);
                std::size_t reps = 1 + r.Below(r.OneIn(8) ? 300 : 3);
                std::string ins;
                for (std::size_t k = 0; k < reps; ++k) ins += piece;
                b.insert(std::min(b.size(), i + piece.size()), ins);
                break;
            }
            case 4: case 5: {   // a word swapped for a keyword, type, operator or edge value
                if (b.empty()) { b = RandomWord(r); break; }
                std::size_t i = at();
                std::size_t j = i;
                if (IsWordChar(b[i])) {
                    while (i > 0 && IsWordChar(b[i - 1])) --i;
                    while (j < b.size() && IsWordChar(b[j])) ++j;
                } else {
                    j = i + 1;
                }
                b.replace(i, j - i, RandomWord(r));
                break;
            }
            case 6: {   // a word put in between two others
                std::size_t i = at();
                b.insert(i, std::string(" ") + RandomWord(r) + " ");
                break;
            }
            case 7: {   // a line out, repeated or swapped
                std::vector<std::string> lines = SplitLines(b);
                if (lines.size() < 2) break;
                std::size_t i = r.Below(lines.size()), j = r.Below(lines.size());
                int how = (int)r.Below(3);
                if (how == 0) lines.erase(lines.begin() + (long)i);
                else if (how == 1) lines.insert(lines.begin() + (long)i, lines[j]);
                else std::swap(lines[i], lines[j]);
                b = JoinLines(lines);
                break;
            }
            case 8: {   // lines from another program spliced in
                const std::string& other = all[r.Below(all.size())];
                std::vector<std::string> mine = SplitLines(b), theirs = SplitLines(other);
                if (theirs.empty()) break;
                std::size_t from = r.Below(theirs.size());
                std::size_t n = 1 + r.Below(std::min<std::size_t>(12, theirs.size() - from));
                mine.insert(mine.begin() + (long)r.Below(mine.size() + 1), theirs.begin() + (long)from,
                            theirs.begin() + (long)(from + n));
                b = JoinLines(mine);
                break;
            }
            case 9: {   // very deep nesting (stack depth in the parser, checker and lowering)
                static const char* const opens[] = {"(", "[", "{", "-", "!", "~", "if (true) {", "while (false) {", "f("};
                static const char* const closes[] = {")", "]", "}", "", "", "", "}", "}", ")"};
                std::size_t k = r.Below(sizeof opens / sizeof opens[0]);
                std::size_t depth = r.OneIn(3) ? 20000 + r.Below(80000) : 50 + r.Below(2000);
                std::string open, close;
                for (std::size_t d = 0; d < depth; ++d) { open += opens[k]; close += closes[k]; }
                std::size_t i = at();
                std::size_t j = std::min(b.size(), i + r.Below(20));
                std::string mid = r.OneIn(2) ? b.substr(i, j - i) : std::string("1");
                if (r.OneIn(4)) close.clear();   // and unclosed
                b.replace(i, j - i, open + mid + close);
                break;
            }
            case 10: {   // a long expression chain or a very long name or literal
                std::size_t n = r.OneIn(3) ? 50000 + r.Below(150000) : 100 + r.Below(3000);
                std::string s;
                int how = (int)r.Below(4);
                if (how == 0) { s = "1"; for (std::size_t k = 0; k < n; ++k) s += (k % 3 == 0) ? " + 1" : (k % 3 == 1 ? " * 2" : " - x"); }
                else if (how == 1) s.assign(n, 'a');
                else if (how == 2) { s = "\""; s.append(n, 'z'); s += "\""; }
                else s.assign(n, '9');
                b.insert(at(), s);
                break;
            }
            case 11:   // cut short
                b.resize(r.Below(b.size() + 1));
                break;
            default: {   // many random bytes
                std::size_t n = 1 + r.Below(64);
                std::string s;
                for (std::size_t k = 0; k < n; ++k) s += (char)r.Next();
                b.insert(at(), s);
                break;
            }
        }
    }
    return b;
}

// ---- Running a child ----------------------------------------------------------------------------------------------

struct RunResult {
    bool started = false;
    bool timedOut = false;
    bool signaled = false;
    int signal = 0;
    int exitCode = 0;
    std::string err;       // standard error, the last 64 KiB
    std::string errHead;   // and its first 3000 bytes (a sanitizer's first line, before a long stack)
};

void SetNonBlocking(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK); }

// Run argv with `input` on standard input (closed when all written), standard output read and thrown away, standard
// error kept. Killed after timeoutMs.
RunResult Run(const std::vector<std::string>& argv, const std::string& input, int timeoutMs) {
    RunResult res;
    int in[2], out[2], err[2];
    if (pipe(in) || pipe(out) || pipe(err)) return res;
    pid_t pid = fork();
    if (pid < 0) return res;
    if (pid == 0) {
        dup2(in[0], 0); dup2(out[1], 1); dup2(err[1], 2);
        close(in[0]); close(in[1]); close(out[0]); close(out[1]); close(err[0]); close(err[1]);
        std::vector<char*> args;
        for (const std::string& a : argv) args.push_back(const_cast<char*>(a.c_str()));
        args.push_back(nullptr);
        execv(args[0], args.data());
        _exit(127);
    }
    res.started = true;
    close(in[0]); close(out[1]); close(err[1]);
    SetNonBlocking(in[1]); SetNonBlocking(out[0]); SetNonBlocking(err[0]);
    std::size_t written = 0;
    int inFd = in[1];
    if (input.empty()) { close(inFd); inFd = -1; }
    bool outOpen = true, errOpen = true;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    char buf[65536];
    while (outOpen || errOpen) {
        auto now = std::chrono::steady_clock::now();
        if (now >= deadline) { res.timedOut = true; kill(pid, SIGKILL); break; }
        int wait = (int)std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
        pollfd p[3];
        int n = 0;
        int iOut = -1, iErr = -1, iIn = -1;
        if (outOpen) { p[n] = {out[0], POLLIN, 0}; iOut = n++; }
        if (errOpen) { p[n] = {err[0], POLLIN, 0}; iErr = n++; }
        if (inFd >= 0) { p[n] = {inFd, POLLOUT, 0}; iIn = n++; }
        if (poll(p, (nfds_t)n, std::min(wait, 200)) < 0 && errno != EINTR) break;
        if (iOut >= 0 && p[iOut].revents) {
            ssize_t k = read(out[0], buf, sizeof buf);
            if (k <= 0 && !(k < 0 && (errno == EAGAIN || errno == EINTR))) outOpen = false;
        }
        if (iErr >= 0 && p[iErr].revents) {
            ssize_t k = read(err[0], buf, sizeof buf);
            if (k > 0) {
                if (res.errHead.size() < 3000) res.errHead.append(buf, std::min<std::size_t>((std::size_t)k, 3000 - res.errHead.size()));
                res.err.append(buf, (std::size_t)k);
                if (res.err.size() > 65536) res.err.erase(0, res.err.size() - 65536);
            } else if (!(k < 0 && (errno == EAGAIN || errno == EINTR))) {
                errOpen = false;
            }
        }
        if (iIn >= 0 && p[iIn].revents) {
            if (p[iIn].revents & (POLLERR | POLLHUP)) { close(inFd); inFd = -1; }
            else {
                ssize_t k = write(inFd, input.data() + written, std::min<std::size_t>(input.size() - written, 65536));
                if (k > 0) written += (std::size_t)k;
                else if (k < 0 && errno != EAGAIN && errno != EINTR) { close(inFd); inFd = -1; }
                if (inFd >= 0 && written == input.size()) { close(inFd); inFd = -1; }
            }
        }
    }
    if (inFd >= 0) close(inFd);
    close(out[0]); close(err[0]);
    int status = 0;
    if (!res.timedOut) {
        // Pipes closed; the process should be gone or going. Give it the rest of the time, then kill it.
        while (true) {
            pid_t w = waitpid(pid, &status, WNOHANG);
            if (w == pid) break;
            if (std::chrono::steady_clock::now() >= deadline) { res.timedOut = true; kill(pid, SIGKILL); break; }
            usleep(2000);
        }
    }
    if (res.timedOut) waitpid(pid, &status, 0);
    if (!res.timedOut) {
        if (WIFSIGNALED(status)) { res.signaled = true; res.signal = WTERMSIG(status); }
        else if (WIFEXITED(status)) res.exitCode = WEXITSTATUS(status);
    }
    return res;
}

std::string Describe(const RunResult& r) {
    if (!r.started) return "could not start the program";
    if (r.timedOut) return "no exit within the time limit (hang, or very slow)";
    if (r.signaled) return std::string("killed by signal ") + std::to_string(r.signal) + " (" + strsignal(r.signal) + ")";
    if (r.exitCode == 99) return "sanitizer report (exit code 99)";
    return "exit code " + std::to_string(r.exitCode);
}

std::string Tail(const std::string& s, std::size_t n) { return s.size() > n ? s.substr(s.size() - n) : s; }

struct Findings {
    std::string dir;
    std::string prefix;   // "compile" or "lsp", so the two passes never overwrite each other's files
    int count = 0;
    void Save(const std::string& ext, const std::string& input, const std::string& what, long round,
              std::uint64_t seed, const RunResult& r) {
        ++count;
        mkdir(dir.c_str(), 0755);
        std::string base = dir + "/" + prefix + "-" + std::to_string(count);
        WriteFile(base + ext, input);
        std::ostringstream t;
        t << what << "\nround " << round << " of seed " << seed << "\n" << Describe(r) << "\n--- standard error (end) ---\n"
          << Tail(r.err, 6000) << "\n--- standard error (start) ---\n" << r.errHead << "\n";
        WriteFile(base + ".txt", t.str());
        std::cout << "FINDING " << count << " (round " << round << "): " << Describe(r) << " -> " << base << ext << "\n";
        std::cout.flush();
    }
};

// ---- compile mode -------------------------------------------------------------------------------------------------

int FuzzCompile(const Options& o, const std::vector<std::string>& seeds) {
    char tmpl[] = "/tmp/okayscript-fuzz-XXXXXX";
    if (!mkdtemp(tmpl)) { std::cerr << "fuzz: can't make a temporary folder\n"; return 70; }
    const std::string tmp = tmpl;
    const std::string src = tmp + "/fuzz.okay";
    const std::string exe = tmp + "/fuzz.out";
    Rng r{o.seed ? o.seed : 1};
    Findings f{o.out, "compile"};
    long accepted = 0, refused = 0;
    for (long round = 1; round <= o.rounds; ++round) {
        const std::string input = Mutate(seeds[r.Below(seeds.size())], seeds, r, r.OneIn(2));
        WriteFile(src, input);
        const bool build = r.OneIn(4);
        std::vector<std::string> argv = {o.okayscript, build ? "build" : "check", src};
        if (build) { argv.push_back("-o"); argv.push_back(exe); }
        RunResult res = Run(argv, "", o.timeoutMs);
        unlink(exe.c_str());
        if (res.started && !res.timedOut && !res.signaled && (res.exitCode == 0 || res.exitCode == 2)) {
            (res.exitCode == 0 ? accepted : refused)++;
        } else {
            f.Save(".okay", input, std::string("okayscript ") + (build ? "build" : "check") + " on this file", round, o.seed, res);
        }
        if (round % 250 == 0) std::cout << "  " << round << " rounds (" << accepted << " accepted, " << refused << " refused, " << f.count << " findings)\n" << std::flush;
    }
    unlink(src.c_str());
    rmdir(tmp.c_str());
    std::cout << "compile fuzz: " << o.rounds << " rounds, " << accepted << " accepted, " << refused << " refused, "
              << f.count << " findings\n";
    return f.count ? 1 : 0;
}

// ---- lsp mode -----------------------------------------------------------------------------------------------------

std::string JsonString(const std::string& s) {   // dup-allow: standalone tool, links no engine code (okay::json is in the engine)
    std::string j = "\"";
    for (unsigned char c : s) {
        switch (c) {
            case '"': j += "\\\""; break;
            case '\\': j += "\\\\"; break;
            case '\n': j += "\\n"; break;
            case '\r': j += "\\r"; break;
            case '\t': j += "\\t"; break;
            default:
                if (c < 0x20) { char e[8]; std::snprintf(e, sizeof e, "\\u%04x", c); j += e; }
                else j += (char)c;   // bytes above 0x7F go through as they are, valid UTF-8 or not
        }
    }
    return j + "\"";
}

std::string Frame(const std::string& body) { return "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body; }

std::string RandomNumber(Rng& r) {
    static const char* const edges[] = {"0", "1", "-1", "2", "7", "100", "2147483647", "2147483648", "-2147483648",
                                        "4294967295", "4294967296", "9223372036854775807", "18446744073709551616",
                                        "1e308", "1e999", "-0", "0.5", "3.7"};
    if (r.OneIn(2)) return std::to_string(r.Below(60));
    return edges[r.Below(sizeof edges / sizeof edges[0])];
}

// A JSON value of a random kind, for putting in the wrong place.
std::string RandomJson(Rng& r, int depth = 0) {
    switch ((int)r.Below(depth > 3 ? 5 : 7)) {
        case 0: return "null";
        case 1: return r.OneIn(2) ? "true" : "false";
        case 2: return RandomNumber(r);
        case 3: return JsonString(RandomWord(r));
        case 4: return "\"file:///fuzz/" + std::string(r.OneIn(2) ? "a.okay" : "b.okay") + "\"";
        case 5: { std::string s = "["; int n = (int)r.Below(4); for (int i = 0; i < n; ++i) { if (i) s += ","; s += RandomJson(r, depth + 1); } return s + "]"; }
        default: {
            static const char* const keys[] = {"uri", "textDocument", "position", "line", "character", "text", "contentChanges", "version", "languageId", "range"};
            std::string s = "{";
            int n = (int)r.Below(4);
            for (int i = 0; i < n; ++i) { if (i) s += ","; s += JsonString(keys[r.Below(10)]) + ":" + RandomJson(r, depth + 1); }
            return s + "}";
        }
    }
}

std::string Uri(Rng& r) {
    static const char* const uris[] = {"file:///fuzz/a.okay", "file:///fuzz/b.okay", "file:///fuzz/script.okay",
                                       "file:///nonexistent/dir/c.okay", "file:///fuzz/%zz.okay", "untitled:1", "", "file://"};
    return uris[r.OneIn(5) ? r.Below(8) : r.Below(2)];
}

std::string Position(Rng& r) {
    if (r.OneIn(6)) return RandomJson(r);
    return "{\"line\":" + RandomNumber(r) + ",\"character\":" + RandomNumber(r) + "}";
}

std::string LspMessage(Rng& r, const std::vector<std::string>& seeds, long& nextId) {
    const std::string id = std::to_string(nextId++);
    const std::string doc = "{\"uri\":" + JsonString(Uri(r)) + "}";
    auto text = [&]() { return JsonString(r.OneIn(4) ? seeds[r.Below(seeds.size())] : Mutate(seeds[r.Below(seeds.size())], seeds, r)); };
    switch ((int)r.Below(14)) {
        case 0: case 1:
            return Frame("{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":{\"uri\":" +
                         JsonString(Uri(r)) + ",\"languageId\":\"okayscript\",\"version\":" + RandomNumber(r) + ",\"text\":" + text() + "}}}");
        case 2: case 3: {
            std::string change = r.OneIn(5)
                ? "{\"range\":{\"start\":" + Position(r) + ",\"end\":" + Position(r) + "},\"text\":" + text() + "}"
                : "{\"text\":" + text() + "}";
            return Frame("{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didChange\",\"params\":{\"textDocument\":{\"uri\":" +
                         JsonString(Uri(r)) + ",\"version\":" + RandomNumber(r) + "},\"contentChanges\":[" + change + "]}}");
        }
        case 4: case 5: case 6: {
            static const char* const m[] = {"textDocument/hover", "textDocument/definition", "textDocument/completion"};
            return Frame("{\"jsonrpc\":\"2.0\",\"id\":" + id + ",\"method\":\"" + m[r.Below(3)] +
                         "\",\"params\":{\"textDocument\":" + doc + ",\"position\":" + Position(r) + "}}");
        }
        case 7:
            return Frame("{\"jsonrpc\":\"2.0\",\"id\":" + id + ",\"method\":\"textDocument/documentSymbol\",\"params\":{\"textDocument\":" + doc + "}}");
        case 8:
            return Frame("{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/" + std::string(r.OneIn(2) ? "didClose" : "didSave") +
                         "\",\"params\":{\"textDocument\":" + doc + "}}");
        case 9: {   // a known method with the wrong types inside
            static const char* const m[] = {"textDocument/didOpen", "textDocument/didChange", "textDocument/hover",
                                            "textDocument/definition", "textDocument/completion", "textDocument/documentSymbol",
                                            "initialize", "shutdown", "$/cancelRequest", "workspace/didChangeConfiguration"};
            std::string body = "{\"jsonrpc\":" + (r.OneIn(4) ? RandomJson(r) : std::string("\"2.0\""));
            if (!r.OneIn(3)) body += ",\"id\":" + (r.OneIn(2) ? id : RandomJson(r));
            body += ",\"method\":" + (r.OneIn(6) ? RandomJson(r) : JsonString(m[r.Below(10)]));
            if (!r.OneIn(4)) body += ",\"params\":" + RandomJson(r);
            return Frame(body + "}");
        }
        case 10:   // an unknown method, request or notification
            return Frame("{\"jsonrpc\":\"2.0\"," + (r.OneIn(2) ? "\"id\":" + id + "," : std::string()) +
                         "\"method\":" + JsonString(std::string("fuzz/") + RandomWord(r)) + ",\"params\":{}}");
        case 11: {   // broken JSON: a real message cut or damaged
            std::string body = "{\"jsonrpc\":\"2.0\",\"id\":" + id + ",\"method\":\"textDocument/hover\",\"params\":{\"textDocument\":" + doc + ",\"position\":" + Position(r) + "}}";
            body = Mutate(body, seeds, r);
            return Frame(body);
        }
        case 12: {   // deeply nested JSON (recursion in the JSON reader)
            std::size_t depth = r.OneIn(2) ? 100 + r.Below(1000) : 10000 + r.Below(90000);
            std::string body = "{\"jsonrpc\":\"2.0\",\"method\":\"fuzz\",\"params\":";
            for (std::size_t i = 0; i < depth; ++i) body += r.OneIn(2) ? "[" : "{\"a\":";
            return Frame(body);
        }
        default: {   // a broken or lying header
            std::string body = "{\"jsonrpc\":\"2.0\",\"id\":" + id + ",\"method\":\"shutdown\"}";
            switch ((int)r.Below(9)) {
                case 0: return "Content-Length: -5\r\n\r\n" + body;
                case 1: return "Content-Length: abc\r\n\r\n" + body;
                case 2: return "Content-Length: 99999999999999999999\r\n\r\n" + body;
                case 3: return "Content-Length: " + std::to_string(body.size() + 1 + r.Below(100)) + "\r\n\r\n" + body;
                case 4: return "Content-Length: " + std::to_string(r.Below(body.size())) + "\r\n\r\n" + body;
                case 5: return "Content-Type: application/vscode-jsonrpc\r\n\r\n" + body;   // no length at all
                case 6: return "Content-Length: " + std::to_string(body.size()) + "\n\n" + body;   // bare newlines
                case 7: return "Content-Length: 2147483647\r\n\r\n" + body;   // claims 2 GB, then the input ends
                default: { std::string junk; std::size_t n = 1 + r.Below(200); for (std::size_t k = 0; k < n; ++k) junk += (char)r.Next(); return junk; }
            }
        }
    }
}

int FuzzLsp(const Options& o, const std::vector<std::string>& seeds) {
    const std::string init = Frame("{\"jsonrpc\":\"2.0\",\"id\":0,\"method\":\"initialize\",\"params\":{\"processId\":null,\"rootUri\":null,\"capabilities\":{}}}") +
                             Frame("{\"jsonrpc\":\"2.0\",\"method\":\"initialized\",\"params\":{}}");
    const std::string bye = Frame("{\"jsonrpc\":\"2.0\",\"id\":999999,\"method\":\"shutdown\"}") +
                            Frame("{\"jsonrpc\":\"2.0\",\"method\":\"exit\"}");
    // Is there a language server at all? (main's okayscript has none before the language server's PR lands.)
    {
        RunResult probe = Run({o.okayscript, "lsp"}, init + bye, o.timeoutMs);
        if (!probe.started || probe.timedOut || probe.signaled || probe.exitCode != 0) {
            std::cout << "SKIP lsp fuzz: `" << o.okayscript << " lsp` does not answer a clean session (" << Describe(probe)
                      << "); this okayscript has no language server, or it is broken: "
                      << Tail(probe.err, 300) << "\n";
            return probe.signaled || probe.exitCode == 99 ? 1 : 0;
        }
    }
    Rng r{o.seed ? o.seed : 1};
    Findings f{o.out, "lsp"};
    long clean = 0;
    for (long round = 1; round <= o.rounds; ++round) {
        long nextId = 1;
        std::string input = init;
        const int n = 5 + (int)r.Below(36);
        for (int k = 0; k < n; ++k) input += LspMessage(r, seeds, nextId);
        if (!r.OneIn(3)) input += bye;
        RunResult res = Run({o.okayscript, "lsp"}, input, o.timeoutMs);
        if (res.started && !res.timedOut && !res.signaled && (res.exitCode == 0 || res.exitCode == 1)) ++clean;
        else f.Save(".lsp", input, "okayscript lsp with this exact input on standard input", round, o.seed, res);
        if (round % 50 == 0) std::cout << "  " << round << " sessions (" << f.count << " findings)\n" << std::flush;
    }
    std::cout << "lsp fuzz: " << o.rounds << " sessions, " << clean << " ended cleanly, " << f.count << " findings\n";
    return f.count ? 1 : 0;
}

int Usage(const std::string& why) {
    std::cerr << "fuzz_okayscript: " << why << "\n"
              << "usage: fuzz_okayscript compile|lsp --okayscript PATH --seeds DIR [--seeds DIR...] [--rounds N]\n"
              << "                       [--seed S] [--out DIR] [--timeout-ms T]\n"
              << "       fuzz_okayscript replay --okayscript PATH FILE.okay|FILE.lsp [--timeout-ms T]\n";
    return 64;
}

// Run one saved finding again (a .okay file through check and build, a .lsp file into the language server).
int Replay(const Options& o, const std::string& file) {
    std::string input;
    if (!ReadFile(file, input)) return Usage("can't read " + file);
    if (file.size() > 4 && file.compare(file.size() - 4, 4, ".lsp") == 0) {
        RunResult res = Run({o.okayscript, "lsp"}, input, o.timeoutMs);
        std::cout << "lsp: " << Describe(res) << "\n" << Tail(res.err, 4000) << "\n";
        return res.started && !res.timedOut && !res.signaled && (res.exitCode == 0 || res.exitCode == 1) ? 0 : 1;
    }
    int bad = 0;
    for (const char* cmd : {"check", "build"}) {
        std::vector<std::string> argv = {o.okayscript, cmd, file};
        const std::string exe = file + ".replay.out";
        if (std::strcmp(cmd, "build") == 0) { argv.push_back("-o"); argv.push_back(exe); }
        RunResult res = Run(argv, "", o.timeoutMs);
        unlink(exe.c_str());
        std::cout << cmd << ": " << Describe(res) << "\n" << Tail(res.err, 4000) << "\n";
        if (!(res.started && !res.timedOut && !res.signaled && (res.exitCode == 0 || res.exitCode == 2))) bad = 1;
    }
    return bad;
}

}  // namespace

int main(int argc, char** argv) {
    signal(SIGPIPE, SIG_IGN);
    if (argc < 2) return Usage("no mode");
    Options o;
    o.mode = argv[1];
    std::string replayFile;
    for (int i = 2; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : std::string(); };
        if (a == "--okayscript") o.okayscript = next();
        else if (a == "--seeds") o.seedDirs.push_back(next());
        else if (a == "--out") o.out = next();
        else if (a == "--rounds") o.rounds = std::atol(next().c_str());
        else if (a == "--seed") o.seed = std::strtoull(next().c_str(), nullptr, 10);
        else if (a == "--timeout-ms") o.timeoutMs = std::atoi(next().c_str());
        else if (o.mode == "replay" && replayFile.empty() && !a.empty() && a[0] != '-') replayFile = a;
        else return Usage("unknown option " + a);
    }
    if (o.okayscript.empty()) return Usage("--okayscript is needed");
    if (o.timeoutMs <= 0) return Usage("--timeout-ms must be positive");
    if (o.mode == "replay") return replayFile.empty() ? Usage("replay needs a file") : Replay(o, replayFile);
    if (o.mode != "compile" && o.mode != "lsp") return Usage("unknown mode " + o.mode);
    std::vector<std::string> seeds = LoadSeeds(o.seedDirs);
    if (seeds.empty()) return Usage("no .okay seed programs in the --seeds folders");
    std::cout << o.mode << " fuzz: " << seeds.size() << " seed programs, " << o.rounds << " rounds, seed " << o.seed << "\n";
    return o.mode == "compile" ? FuzzCompile(o, seeds) : FuzzLsp(o, seeds);
}
