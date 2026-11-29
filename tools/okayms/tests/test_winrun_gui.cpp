// okay-winrun (tools/okaywinrun) with a MinGW program that uses the desktop: monitors and display modes, the clipboard,
// WindowFromPoint and GetAncestor, FlashWindowEx, DIB sections, bitmaps and icons (WM_SETICON / WM_GETICON),
// StretchDIBits, HDROP reading, and the services okay-winrun reports as not available (raw input, HID, the input
// method, Direct3D 11 and 12, the shader compiler, WinHTTP sending, SetSystemTime). Wine has its own monitors,
// clipboard and Direct3D, so it is no fair comparison here: tests/winrun_gui/desktop.c checks Microsoft's documented
// results itself and exits with the number of failed checks. It needs an X display: the test starts Xvfb (1280x800)
// on a free display number and stops it afterwards. Without MinGW or Xvfb it is skipped.
#include "check.hpp"
#include "winrun_check.hpp"

#include <climits>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

using namespace okayms_test;

namespace {

const std::string kDir = "/tmp/okayms-winrun-gui";

}  // namespace

int main() {
    Tally tally;
    std::printf("okay-winrun: a MinGW program using the desktop and absent services, on Xvfb\n");
    if (Shell("command -v x86_64-w64-mingw32-gcc >/dev/null && command -v Xvfb >/dev/null") != 0) {
        std::printf("skipping: MinGW or Xvfb is not installed\n");
        return tally.finish(0);
    }
    const std::string runner = OwnRunnerPath();
    CHECK(tally, !runner.empty());
    Shell("rm -rf " + kDir + " && mkdir -p " + kDir);
    const std::string disp = StartXvfb(kDir, "1280x800x24");

    int tests = 1;
    const std::string exe = kDir + "/desktop.exe";
    const int built = Shell("x86_64-w64-mingw32-gcc -w -o " + exe + " tests/winrun_gui/desktop.c -lgdi32 -luser32 -lshell32 -limm32 -ld3d11 "
                            "-ld3d12 -ld3dcompiler_47 -lwinhttp -lhid -luuid -ldxguid 2>" + kDir + "/desktop.log");
    CHECK(tally, built == 0);
    if (built == 0) {
        const int rc = Shell("cd " + kDir + " && DISPLAY=" + disp + " timeout 60 " + runner + " " + exe + " >desktop.out 2>desktop.err");
        const std::string out = Slurp(kDir + "/desktop.out");
        CHECK(tally, rc == 0);
        CHECK(tally, out.find("57 of 57 checks passed") != std::string::npos);
        if (rc != 0) std::fprintf(stderr, "  desktop.exe exit %d:\n%s%s", rc, out.c_str(), Slurp(kDir + "/desktop.err").c_str());
        else std::printf("%s", out.c_str());
    }
    StopXvfb(kDir);
    return tally.finish(tests);
}
