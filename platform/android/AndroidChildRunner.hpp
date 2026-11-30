#pragma once
// AndroidPackage.hpp's ProcessRunner on top of the engine's one process starter, okaycli::Child (tools/okay-cli/Process.hpp:
// no shell, no thread, read once a frame). Used by okay-apk and the editor's Build window.
#include "AndroidPackage.hpp"
#include "Process.hpp"

namespace okay::android {

class ChildRunner : public ProcessRunner {
public:
    bool Start(const Command& cmd, const std::string& cwd, std::string& err) override {
        child_.reset(new okaycli::Child());
        if (!child_->Start(cmd, cwd, err)) {
            if (err.empty()) err = "could not start " + (cmd.empty() ? std::string("?") : cmd[0]);
            return false;
        }
        return true;
    }
    bool Poll(std::string& out) override {
        if (!child_) return false;
        std::string o, e;
        const bool more = child_->Poll(o, e);
        out += o;
        out += e;
        return more;
    }
    int ExitCode() const override { return child_ ? child_->ExitCode() : -1; }
    void Stop() override { if (child_) child_->Stop(); }

private:
    std::unique_ptr<okaycli::Child> child_;
};

/// Run one command to its end and return its output (adb devices, adb shell pidof). `code` gets the exit code (-1: not started).
inline std::string RunToEnd(const Command& cmd, int* code = nullptr) {
    const okaycli::RunResult r = okaycli::Run(cmd, "", true);
    if (code) *code = r.started ? r.exitCode : -1;
    return r.out + r.err;
}

} // namespace okay::android
