// `okayscript profile` (Profile.hpp). Our own code.
#include "Profile.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <map>
#include <string>
#include <vector>

#if defined(__linux__) && defined(__x86_64__)
#include <csignal>
#include <ctime>
#include <fcntl.h>
#include <sys/ptrace.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/user.h>
#include <sys/wait.h>
#include <unistd.h>
#define OKAY_PROFILE 1
#endif

namespace okayscript {
namespace native {

namespace {

std::uint64_t Le(const std::vector<unsigned char>& b, std::size_t at, int n) {
    std::uint64_t v = 0;
    for (int i = n - 1; i >= 0; --i) v = (v << 8) | b[at + static_cast<std::size_t>(i)];
    return v;
}

// The trace table of an executable: functions [start, end) and rows (address, file, line), addresses as loaded.
struct Table {
    struct Func {
        std::uint64_t start, end;
        std::string name;
    };
    struct Row {
        std::uint64_t addr;
        std::uint32_t file, line;
    };
    std::vector<Func> funcs;
    std::vector<Row> rows;
    std::vector<std::string> files;
    bool ok = false;
};

// The table starts 8 bytes before its "OKTR" magic, 8-aligned: the start code's address, then its layout's offsets.
Table ReadTable(const std::vector<unsigned char>& b) {
    Table t;
    std::size_t tab = std::string::npos;
    for (std::size_t p = 8; p + 48 <= b.size(); p += 8)
        if (b[p] == 'O' && b[p + 1] == 'K' && b[p + 2] == 'T' && b[p + 3] == 'R') {
            tab = p - 8;
            break;
        }
    if (tab == std::string::npos) return t;
    const std::uint64_t startAddr = Le(b, tab, 8), startOff = Le(b, tab + 16, 4);
    const std::uint64_t nFuncs = Le(b, tab + 20, 4), nRows = Le(b, tab + 24, 4), nFiles = Le(b, tab + 28, 4);
    const std::uint64_t funcsOff = Le(b, tab + 32, 4), rowsOff = Le(b, tab + 36, 4), filesOff = Le(b, tab + 40, 4);
    if (tab + funcsOff + nFuncs * 16 > b.size() || tab + rowsOff + nRows * 16 > b.size() ||
        tab + filesOff + nFiles * 8 > b.size())
        return t;
    const std::uint64_t base = startAddr - startOff;
    // tests/check_dwarf.cpp reads the same table with its own code on purpose: it checks the writer independently
    auto text = [&](std::uint64_t off, std::uint64_t len) {  // dup-allow: check_dwarf keeps its own reader
        if (tab + off + len > b.size()) return std::string("?");
        return std::string(reinterpret_cast<const char*>(&b[static_cast<std::size_t>(tab + off)]), static_cast<std::size_t>(len));
    };
    for (std::uint64_t i = 0; i < nFuncs; ++i) {
        const std::size_t at = static_cast<std::size_t>(tab + funcsOff + i * 16);
        t.funcs.push_back({Le(b, at, 4) + base, Le(b, at + 4, 4) + base, text(Le(b, at + 8, 4), Le(b, at + 12, 4))});
    }
    for (std::uint64_t i = 0; i < nRows; ++i) {
        const std::size_t at = static_cast<std::size_t>(tab + rowsOff + i * 16);
        t.rows.push_back({Le(b, at, 4) + base, static_cast<std::uint32_t>(Le(b, at + 4, 4)), static_cast<std::uint32_t>(Le(b, at + 8, 4))});
    }
    for (std::uint64_t i = 0; i < nFiles; ++i) {
        const std::size_t at = static_cast<std::size_t>(tab + filesOff + i * 8);
        t.files.push_back(text(Le(b, at, 4), Le(b, at + 4, 4)));
    }
    t.ok = true;
    return t;
}

void Report(const Table& t, const std::map<std::uint64_t, std::uint64_t>& samples, std::uint64_t total) {
    std::map<std::string, std::uint64_t> byFunc, byLine;
    for (const auto& s : samples) {
        std::string fn = "(outside OkayScript code)";
        for (const Table::Func& f : t.funcs)
            if (s.first >= f.start && s.first < f.end) fn = f.name;
        byFunc[fn] += s.second;
        // the last row at or before the address
        const Table::Row* row = nullptr;
        for (const Table::Row& r : t.rows)
            if (r.addr <= s.first && (!row || r.addr >= row->addr)) row = &r;
        if (row && row->file < t.files.size())
            byLine[t.files[row->file] + ":" + std::to_string(row->line) + "  " + fn] += s.second;
    }
    auto top = [&](const std::map<std::string, std::uint64_t>& m, const char* title, std::size_t limit) {
        std::vector<std::pair<std::uint64_t, std::string>> list;
        for (const auto& kv : m) list.push_back({kv.second, kv.first});
        std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
        std::fprintf(stderr, "%s\n", title);
        for (std::size_t i = 0; i < list.size() && i < limit; ++i)
            std::fprintf(stderr, "  %5.1f%%  %8llu  %s\n", 100.0 * static_cast<double>(list[i].first) / static_cast<double>(total),
                         static_cast<unsigned long long>(list[i].first), list[i].second.c_str());
    };
    std::fprintf(stderr, "profile: %llu samples of the main thread, one every millisecond\n",
                 static_cast<unsigned long long>(total));
    if (total == 0) return;
    top(byFunc, "functions (share of samples, samples, function):", 15);
    top(byLine, "lines:", 10);
}

}  // namespace

#ifdef OKAY_PROFILE
int ProfileExecutable(const std::vector<unsigned char>& exe, std::vector<std::string>& args) {
    const Table table = ReadTable(exe);
    if (!table.ok) {
        std::cerr << "okayscript: profile: the program has no trace table\n";
        return 70;
    }
    char path[] = "/tmp/okayscript-profile-XXXXXX";
    int fd = mkstemp(path);
    if (fd < 0) {
        std::cerr << "okayscript: can't write a temporary executable\n";
        return 73;
    }
    bool written = write(fd, exe.data(), exe.size()) == static_cast<ssize_t>(exe.size());
    if (close(fd) != 0 || !written || chmod(path, 0700) != 0) {
        unlink(path);
        std::cerr << "okayscript: can't write a temporary executable\n";
        return 73;
    }
    std::vector<char*> argv;
    argv.push_back(path);
    for (std::string& a : args) argv.push_back(&a[0]);
    argv.push_back(nullptr);
    std::cout.flush();
    const pid_t pid = fork();
    if (pid == 0) {
        ptrace(PTRACE_TRACEME, 0, nullptr, nullptr);
        execv(path, argv.data());  // stops with SIGTRAP once the new program is loaded (ptrace(2))
        _exit(127);
    }
    if (pid < 0) {
        unlink(path);
        return 70;
    }
    int status = 0;
    waitpid(pid, &status, 0);  // the stop at the exec
    unlink(path);              // the running program keeps its file open
    if (!WIFSTOPPED(status)) {
        std::cerr << "okayscript: profile: the program did not start under ptrace\n";
        return WIFEXITED(status) ? WEXITSTATUS(status) : 70;
    }
    ptrace(PTRACE_CONT, pid, nullptr, nullptr);
    std::map<std::uint64_t, std::uint64_t> samples;
    std::uint64_t total = 0;
    int code = 70;
    for (;;) {
        // let it run a millisecond, unless it ends or stops by itself first
        timespec wait{0, 1000000};
        nanosleep(&wait, nullptr);
        pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == 0) {
            syscall(SYS_tgkill, pid, pid, SIGSTOP);  // the main thread only (tgkill(2))
            r = waitpid(pid, &status, 0);
        }
        if (r < 0) break;
        if (WIFEXITED(status)) {
            code = WEXITSTATUS(status);
            break;
        }
        if (WIFSIGNALED(status)) {
            code = 128 + WTERMSIG(status);
            break;
        }
        if (!WIFSTOPPED(status)) continue;
        const int sig = WSTOPSIG(status);
        if (sig == SIGSTOP) {
            user_regs_struct regs;
            if (ptrace(PTRACE_GETREGS, pid, nullptr, &regs) == 0) {
                ++samples[regs.rip];
                ++total;
            }
            ptrace(PTRACE_CONT, pid, nullptr, nullptr);  // the SIGSTOP is dropped
        } else {
            ptrace(PTRACE_CONT, pid, nullptr, reinterpret_cast<void*>(static_cast<long>(sig)));  // the program's own signal
        }
    }
    std::fflush(stdout);
    Report(table, samples, total);
    return code;
}
#else
int ProfileExecutable(const std::vector<unsigned char>&, std::vector<std::string>&) {
    std::cerr << "okayscript: profile works on Linux x86-64 only for now\n";
    return 64;
}
#endif

}  // namespace native
}  // namespace okayscript
