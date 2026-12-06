// ChildProcess.hpp: a program started with its output read on a worker thread, and stopped with everything it started.
// Our own code, written from the POSIX documentation (fork, execv, pipe, poll, setpgid, kill, waitpid: the Linux man pages)
// and Microsoft's documentation (CreateProcessW, CreatePipe, ReadFile, STARTUPINFOEX with PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
// job objects, "Parsing C++ command-line arguments").
#include "ChildProcess.hpp"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#else
#  include <cerrno>
#  include <csignal>
#  include <fcntl.h>
#  include <poll.h>
#  include <sys/types.h>
#  include <sys/wait.h>
#  include <unistd.h>
#  if defined(__APPLE__)
#    include <mach-o/dyld.h>
#  endif
#endif

namespace okayproc {

struct ChildProcess::Impl {
    std::mutex mu;
    std::vector<OutputLine> lines;   // read, not taken yet
    std::string partial[3];          // [stream]: the bytes after the last line end
    std::atomic<bool> running{false};
    std::atomic<bool> stopped{false};
    std::atomic<int> exitCode{0};
    std::thread worker;
#if defined(_WIN32)
    HANDLE process = nullptr, job = nullptr;
#else
    pid_t pid = -1;
#endif

    // Bytes the program wrote on `stream`: complete lines go to `lines`, the rest waits for its line end.
    void add(int stream, const char* data, std::size_t n) {
        std::lock_guard<std::mutex> lock(mu);
        std::string& p = partial[stream];
        p.append(data, n);
        std::size_t start = 0;
        for (std::size_t nl; (nl = p.find('\n', start)) != std::string::npos; start = nl + 1) {
            std::string line = p.substr(start, nl - start);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            lines.push_back(OutputLine{stream, std::move(line)});
        }
        p.erase(0, start);
    }
    // The program ended: a last line with no line end is a line too.
    void flush() {
        std::lock_guard<std::mutex> lock(mu);
        for (int s = 1; s <= 2; ++s)
            if (!partial[s].empty()) {
                std::string line = std::move(partial[s]);
                partial[s].clear();
                if (!line.empty() && line.back() == '\r') line.pop_back();
                lines.push_back(OutputLine{s, std::move(line)});
            }
    }
};

ChildProcess::ChildProcess() : m(new Impl()) {}
ChildProcess::~ChildProcess() { Stop(); }

std::vector<OutputLine> ChildProcess::Take() {
    std::lock_guard<std::mutex> lock(m->mu);
    std::vector<OutputLine> out;
    out.swap(m->lines);
    return out;
}
bool ChildProcess::Running() const { return m->running.load(); }
int ChildProcess::ExitCode() const { return m->exitCode.load(); }
bool ChildProcess::Stopped() const { return m->stopped.load(); }

bool ChildProcess::Wait(int ms) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (m->running.load()) {
        if (std::chrono::steady_clock::now() >= until) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    if (m->worker.joinable()) m->worker.join();
    return true;
}

std::string QuoteWindowsArgument(const std::string& arg) {
    if (!arg.empty() && arg.find_first_of(" \t\n\v\"") == std::string::npos) return arg;
    std::string out = "\"";
    std::size_t slashes = 0;
    for (char c : arg) {
        if (c == '\\') { ++slashes; continue; }
        if (c == '"') out.append(slashes * 2 + 1, '\\');   // the backslashes before a quote are doubled, and the quote escaped
        else out.append(slashes, '\\');                    // backslashes before anything else are literal
        slashes = 0;
        out += c;
    }
    out.append(slashes * 2, '\\');   // before the closing quote they are doubled too
    out += '"';
    return out;
}

std::vector<std::string> PathFolders() {
    std::vector<std::string> out;
    const char* p = std::getenv("PATH");
    if (!p) return out;
#if defined(_WIN32)
    const char sep = ';';
#else
    const char sep = ':';
#endif
    std::string all = p, cur;
    for (std::size_t i = 0; i <= all.size(); ++i) {
        if (i == all.size() || all[i] == sep) {
            if (cur.size() >= 2 && cur.front() == '"' && cur.back() == '"') cur = cur.substr(1, cur.size() - 2);
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        } else cur += all[i];
    }
    return out;
}

#if defined(_WIN32)

namespace {
std::wstring Wide(const std::string& s) {
    if (s.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((std::size_t)(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}
std::string Narrow(const std::wstring& w) {
    if (w.empty()) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((std::size_t)(n > 0 ? n : 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
std::string LastErrorText(const char* what) { return std::string(what) + " failed (Windows error " + std::to_string(GetLastError()) + ")"; }
} // namespace

std::string ExecutableFolder() {
    std::wstring buf(32768, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, &buf[0], (DWORD)buf.size());
    if (n == 0 || n >= buf.size()) return std::string();
    buf.resize(n);
    const std::size_t slash = buf.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::string() : Narrow(buf.substr(0, slash));
}

bool ChildProcess::Start(const std::vector<std::string>& argv, const std::string& workDir, std::string& error) {
    if (m->running.load()) { error = "a program is already running"; return false; }
    if (m->worker.joinable()) m->worker.join();
    if (argv.empty()) { error = "no program to start"; return false; }
    { std::lock_guard<std::mutex> lock(m->mu); m->lines.clear(); m->partial[1].clear(); m->partial[2].clear(); }
    m->stopped = false;
    m->exitCode = 0;

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof sa;
    sa.bInheritHandle = TRUE;
    HANDLE outR = nullptr, outW = nullptr, errR = nullptr, errW = nullptr;
    if (!CreatePipe(&outR, &outW, &sa, 0)) { error = LastErrorText("CreatePipe"); return false; }
    if (!CreatePipe(&errR, &errW, &sa, 0)) { error = LastErrorText("CreatePipe"); CloseHandle(outR); CloseHandle(outW); return false; }
    SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0);   // our ends stay ours
    SetHandleInformation(errR, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    auto closeAll = [&] {
        for (HANDLE h : {outR, outW, errR, errW}) if (h) CloseHandle(h);
        if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    };

    // only these three handles go to the program (not every inheritable handle this process has open)
    HANDLE inherit[3] = {outW, errW, nul};
    const DWORD inheritCount = nul != INVALID_HANDLE_VALUE ? 3 : 2;
    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
    std::vector<unsigned char> attrBuf(attrSize);
    auto* attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
    if (!InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize)) { error = LastErrorText("InitializeProcThreadAttributeList"); closeAll(); return false; }
    UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof(HANDLE) * inheritCount, nullptr, nullptr);

    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = nul != INVALID_HANDLE_VALUE ? nul : nullptr;
    si.StartupInfo.hStdOutput = outW;
    si.StartupInfo.hStdError = errW;
    si.lpAttributeList = attrs;

    std::string cmd;
    for (std::size_t i = 0; i < argv.size(); ++i) cmd += (i ? " " : "") + QuoteWindowsArgument(argv[i]);
    std::wstring wcmd = Wide(cmd);
    const std::wstring wexe = Wide(argv[0]), wdir = Wide(workDir);
    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(wexe.c_str(), &wcmd[0], nullptr, nullptr, TRUE,
                                   CREATE_SUSPENDED | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT,
                                   nullptr, wdir.empty() ? nullptr : wdir.c_str(), &si.StartupInfo, &pi);
    DeleteProcThreadAttributeList(attrs);
    if (!ok) { error = "could not start " + argv[0] + " (Windows error " + std::to_string(GetLastError()) + ")"; closeAll(); return false; }
    // a job object holds the program and everything it starts, so Stop ends them all (and closing the job ends them too)
    m->job = CreateJobObjectW(nullptr, nullptr);
    if (m->job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};
        lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(m->job, JobObjectExtendedLimitInformation, &lim, sizeof lim);
        if (!AssignProcessToJobObject(m->job, pi.hProcess)) { CloseHandle(m->job); m->job = nullptr; }
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    CloseHandle(outW); CloseHandle(errW);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    m->process = pi.hProcess;
    m->running = true;
    Impl* im = m.get();
    m->worker = std::thread([im, outR, errR] {
        auto pump = [im](HANDLE h, int stream) {
            char buf[4096];
            DWORD got = 0;
            while (ReadFile(h, buf, sizeof buf, &got, nullptr) && got > 0) im->add(stream, buf, got);
            CloseHandle(h);
        };
        std::thread errThread(pump, errR, 2);
        pump(outR, 1);
        errThread.join();
        WaitForSingleObject(im->process, INFINITE);
        DWORD code = 0;
        GetExitCodeProcess(im->process, &code);
        im->exitCode = (int)code;
        CloseHandle(im->process);
        im->process = nullptr;
        if (im->job) { CloseHandle(im->job); im->job = nullptr; }
        im->flush();
        im->running = false;
    });
    return true;
}

void ChildProcess::Stop() {
    if (m->running.load()) {
        m->stopped = true;
        if (m->job) TerminateJobObject(m->job, 1);
        else if (m->process) TerminateProcess(m->process, 1);
    }
    if (m->worker.joinable()) m->worker.join();
}

#else // POSIX

std::string ExecutableFolder() {
    std::string path;
#if defined(__APPLE__)
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::string buf(size, '\0');
    if (size && _NSGetExecutablePath(&buf[0], &size) == 0) path = buf.c_str();
#else
    char buf[4096];
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n > 0) path.assign(buf, (std::size_t)n);
#endif
    const std::size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? std::string() : path.substr(0, slash);
}

namespace {
void CloseOnExec(int fd) { fcntl(fd, F_SETFD, fcntl(fd, F_GETFD) | FD_CLOEXEC); }
} // namespace

bool ChildProcess::Start(const std::vector<std::string>& argv, const std::string& workDir, std::string& error) {
    if (m->running.load()) { error = "a program is already running"; return false; }
    if (m->worker.joinable()) m->worker.join();
    if (argv.empty()) { error = "no program to start"; return false; }
    { std::lock_guard<std::mutex> lock(m->mu); m->lines.clear(); m->partial[1].clear(); m->partial[2].clear(); }
    m->stopped = false;
    m->exitCode = 0;

    int out[2] = {-1, -1}, err[2] = {-1, -1}, fail[2] = {-1, -1};   // fail: the child writes errno here when execv fails
    auto closeFd = [](int& fd) { if (fd >= 0) { close(fd); fd = -1; } };
    if (pipe(out) != 0 || pipe(err) != 0 || pipe(fail) != 0) {
        error = std::string("pipe: ") + std::strerror(errno);
        for (int* p : {out, err, fail}) { closeFd(p[0]); closeFd(p[1]); }
        return false;
    }
    for (int fd : {out[0], out[1], err[0], err[1], fail[0], fail[1]}) CloseOnExec(fd);
    // everything the child needs is made before fork: after it only async-signal-safe calls run
    std::vector<char*> args;
    for (const std::string& a : argv) args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);
    const char* dir = workDir.empty() ? nullptr : workDir.c_str();

    const pid_t pid = fork();
    if (pid < 0) {
        error = std::string("fork: ") + std::strerror(errno);
        for (int* p : {out, err, fail}) { closeFd(p[0]); closeFd(p[1]); }
        return false;
    }
    if (pid == 0) {
        setpgid(0, 0);   // a process group of its own: Stop ends the program and what it started
        const int devnull = open("/dev/null", O_RDONLY);
        if (devnull >= 0) dup2(devnull, 0);
        dup2(out[1], 1);
        dup2(err[1], 2);
        int e = 0;
        if (dir && chdir(dir) != 0) e = errno;
        else { execv(args[0], args.data()); e = errno; }
        ssize_t w = write(fail[1], &e, sizeof e);
        (void)w;
        _exit(127);
    }
    setpgid(pid, pid);   // also here, so the group exists whichever runs first
    close(out[1]); close(err[1]); close(fail[1]);
    int childErr = 0;
    ssize_t got;
    do got = read(fail[0], &childErr, sizeof childErr); while (got < 0 && errno == EINTR);
    close(fail[0]);
    if (got == (ssize_t)sizeof childErr) {   // execv (or chdir) failed: the child has ended
        int status = 0;
        waitpid(pid, &status, 0);
        close(out[0]); close(err[0]);
        error = (dir && childErr == ENOENT && access(argv[0].c_str(), F_OK) == 0 ? "the working folder " + workDir + " cannot be used: "
                                                                                    : "could not start " + argv[0] + ": ") +
                std::strerror(childErr);
        return false;
    }
    m->pid = pid;
    m->running = true;
    Impl* im = m.get();
    const int outFd = out[0], errFd = err[0];
    m->worker = std::thread([im, outFd, errFd] {
        pollfd fds[2] = {{outFd, POLLIN, 0}, {errFd, POLLIN, 0}};
        int open = 2;
        char buf[4096];
        while (open > 0) {
            if (poll(fds, 2, -1) < 0) { if (errno == EINTR) continue; break; }
            for (int i = 0; i < 2; ++i) {
                if (fds[i].fd < 0 || !(fds[i].revents & (POLLIN | POLLHUP | POLLERR))) continue;
                const ssize_t n = read(fds[i].fd, buf, sizeof buf);
                if (n > 0) im->add(i + 1, buf, (std::size_t)n);
                else if (n == 0 || errno != EINTR) { close(fds[i].fd); fds[i].fd = -1; --open; }
            }
        }
        for (pollfd& f : fds) if (f.fd >= 0) close(f.fd);
        int status = 0;
        while (waitpid(im->pid, &status, 0) < 0 && errno == EINTR) {}
        im->exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : WIFSIGNALED(status) ? 128 + WTERMSIG(status) : -1;
        im->flush();
        im->running = false;
    });
    return true;
}

void ChildProcess::Stop() {
    if (m->running.load() && m->pid > 0) {
        m->stopped = true;
        kill(-m->pid, SIGKILL);   // the group: the program and what it started
        kill(m->pid, SIGKILL);
    }
    if (m->worker.joinable()) m->worker.join();
}

#endif

} // namespace okayproc
