#pragma once
// A program started by one of our apps with its output read while it runs (the Script Editor's Run of an OkayScript
// program: `okayscript run file.okay`). The program's standard output and standard error come back line by line through
// Take(), read on a worker thread so the window never waits for it; Stop() ends the program and every program it started.
//
// No shell is involved: the program and its arguments are passed as they are (POSIX fork + execv, Windows CreateProcessW
// with each argument quoted by the CommandLineToArgvW rules), so nothing in a file name can start another program.
// Standard input is the null device. The worker thread is joined by Stop and by the destructor.
//
// Our own code, written from the POSIX documentation (fork, execv, pipe, poll, setpgid, kill, waitpid: the Linux man pages)
// and Microsoft's documentation (CreateProcessW, CreatePipe, ReadFile, job objects, "Parsing C++ command-line arguments").
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace okayproc {

/// One line the program wrote. stream: 1 standard output, 2 standard error. The line ends are not kept ("\r\n" and "\n"
/// both end a line); a last line with no line end comes when the program ends.
struct OutputLine {
    int stream = 1;
    std::string text;
};

class ChildProcess {
public:
    ChildProcess();
    ~ChildProcess();   ///< stops the program when it still runs, then joins the worker
    ChildProcess(const ChildProcess&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;

    /// Start `argv[0]` (a path to a program, not looked up on PATH) with the arguments argv[1..], in `workDir` ("" = this
    /// process's folder). False with a plain reason when it could not be started (then nothing runs).
    bool Start(const std::vector<std::string>& argv, const std::string& workDir, std::string& error);
    /// The lines written since the last call, in the order they were read (standard output and standard error keep their own
    /// order; between the two the order is the order they arrived in).
    std::vector<OutputLine> Take();
    /// True from a successful Start until the program has ended and all its output was read.
    bool Running() const;
    /// The program's exit code once Running() is false (POSIX: 128 + the signal's number when a signal ended it, as shells
    /// show it; Windows: 1 after Stop).
    int ExitCode() const;
    /// End the program and everything it started (POSIX: SIGKILL to its process group; Windows: the job object), then wait
    /// for the worker. Nothing happens when it does not run.
    void Stop();
    /// Stop was asked while it ran.
    bool Stopped() const;
    /// Wait up to `ms` milliseconds for the program to end (tests and hosts that need the result now). True when it ended.
    bool Wait(int ms);

    struct Impl;

private:
    std::unique_ptr<Impl> m;
};

/// The folder of the running program (with no trailing separator; "" when unknown): Linux /proc/self/exe, Windows
/// GetModuleFileNameW, macOS _NSGetExecutablePath.
std::string ExecutableFolder();
/// Every folder of the PATH environment variable, in order.
std::vector<std::string> PathFolders();
/// The CommandLineToArgvW quoting of one argument (Windows command lines; written from Microsoft's "Parsing C++
/// command-line arguments": backslashes are literal unless they come before a quote).
std::string QuoteWindowsArgument(const std::string& arg);

} // namespace okayproc
