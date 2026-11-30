// OkayInstaller core: SystemFacts from okay::hw (HardwareFacts.hpp). A mapping only; the detection is okay::hw's.
#include "okayinstall/HardwareFacts.hpp"

#include "okay/Platform/Hardware.hpp"

namespace okayinstall {

SystemFacts ProbeSystemFacts() {
    okay::hw::DetectOptions opt;
    opt.gpus = false;
    const okay::hw::Snapshot s = okay::hw::Detect(opt);
    SystemFacts f;
    f.osFamily = s.os.family;
    f.osName = s.os.name;
    f.osMajor = s.os.major;
    f.osMinor = s.os.minor;
    f.osBuild = s.os.build;
    f.os64Known = !s.os.family.empty();
    f.os64 = s.os.is64Bit;
    f.ramBytes = s.memory.totalBytes;
    f.logicalCpus = s.cpu.logicalThreads;
    return f;
}

}  // namespace okayinstall
