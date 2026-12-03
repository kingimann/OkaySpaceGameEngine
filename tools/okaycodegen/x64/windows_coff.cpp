// A whole module as an x86-64 Windows COFF object: the selection of every function with the Microsoft x64
// calling convention, the data, and the COFF writer (obj/coff.hpp). Same shape as x64/linux_elf.cpp.
#include "x64/windows_coff.hpp"

#include "obj/coff.hpp"
#include "obj/elf.hpp"  // resolveLocal: the jumps between labels of one Image
#include "x64/select.hpp"

namespace okaycodegen {
namespace x64 {

std::vector<unsigned char> coffObject(const Module& m, std::string& error) {
    Image im;
    for (const Function& f : m.funcs) selectFunction(im, f, Target::Win64);
    if (im.bad) {
        error = im.why;
        return {};
    }
    im.textEnd = im.bytes.size();
    layoutData(im, m);
    if (!resolveLocal(im)) {
        error = im.why;
        return {};
    }
    return writeCoffObject(im);
}

}  // namespace x64
}  // namespace okaycodegen
