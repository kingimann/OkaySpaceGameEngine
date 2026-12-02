// okay-cc's front end to OkayCodegen: lower the source to the IR (lower.hpp), then make an x86-64 (or, with
// --target arm64, an AArch64) ELF object or executable of it (tools/okaycodegen/x64 and arm64/linux_elf.hpp). The machine code, the
// ELF writer and the linker were here and in link.cpp; they moved to tools/okaycodegen/ (stage 1
// of docs/scripting/okayscript_systems_design.md).
#include "compile.hpp"

#include "arm64/linux_elf.hpp"
#include "lower.hpp"
#include "target.hpp"
#include "x64/linux_elf.hpp"
#include "x64/listing.hpp"

namespace okaycc {

std::vector<unsigned char> compileToObject(const std::string& source, Diagnostics& diags, const std::string& file,
                                           const std::vector<std::string>& includes) {
    Module m = lowerSource(source, diags, file, includes);
    if (!diags.ok()) return {};
    std::string error;
    std::vector<unsigned char> out = target() == Target::Arm64 ? okaycodegen::arm64::elfObject(m, error)
                                                                    : okaycodegen::x64::elfObject(m, error);
    if (!error.empty()) diags.error(file, 1, 1, error);
    return out;
}

std::vector<unsigned char> compileToElf(const std::string& source, Diagnostics& diags, const std::string& file,
                                        const std::vector<std::string>& includes) {
    Module m = lowerSource(source, diags, file, includes);
    if (!diags.ok()) return {};
    std::string error;
    std::vector<unsigned char> out = target() == Target::Arm64 ? okaycodegen::arm64::elfExecutable(m, error)
                                                                    : okaycodegen::x64::elfExecutable(m, error);
    if (!error.empty()) diags.error(file, 1, 1, error);
    return out;
}

std::string compileToListing(const std::string& source, Diagnostics& diags, const std::string& file,
                             const std::vector<std::string>& includes) {
    Module m = lowerSource(source, diags, file, includes);
    if (!diags.ok()) return {};
    if (target() == Target::Arm64) {
        diags.error(file, 1, 1, "--asm has no listing for ARM64 yet");
        return {};
    }
    return okaycodegen::x64::listing(m);
}

}  // namespace okaycc
