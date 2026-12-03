// The .eh_frame writer (obj/eh_frame.hpp): DWARF 5 chapter 6.4 call frame information in the .eh_frame form of the
// Linux Standard Base. Our own code.
#include "obj/eh_frame.hpp"

#include <algorithm>
#include <cstdint>

namespace okaycodegen {
namespace {

// DWARF call frame instructions (DWARF 5, 6.4.2 and table 7.29).
constexpr unsigned kAdvanceLoc = 0x40;   // high 2 bits 1, delta in the low 6
constexpr unsigned kOffset = 0x80;       // high 2 bits 2, register in the low 6, ULEB128 factored offset
constexpr unsigned kRestore = 0xC0;      // high 2 bits 3, register in the low 6
constexpr unsigned kAdvanceLoc1 = 0x02;
constexpr unsigned kAdvanceLoc2 = 0x03;
constexpr unsigned kAdvanceLoc4 = 0x04;
constexpr unsigned kOffsetExtended = 0x05;
constexpr unsigned kRestoreExtended = 0x06;
constexpr unsigned kDefCfa = 0x0C;
constexpr unsigned kDefCfaRegister = 0x0D;
constexpr unsigned kDefCfaOffset = 0x0E;
constexpr unsigned kOffsetExtendedSf = 0x11;
constexpr unsigned kPcrelSdata4 = 0x1B;  // DW_EH_PE_pcrel (0x10) | DW_EH_PE_sdata4 (0x0B)

void uleb(std::vector<unsigned char>& o, std::uint64_t v) {
    do {
        unsigned char b = v & 0x7f;
        v >>= 7;
        if (v) b |= 0x80;
        o.push_back(b);
    } while (v);
}

void sleb(std::vector<unsigned char>& o, std::int64_t v) {
    bool more = true;
    while (more) {
        unsigned char b = static_cast<unsigned char>(v & 0x7f);
        v >>= 7;  // arithmetic: the sign stays
        more = !((v == 0 && !(b & 0x40)) || (v == -1 && (b & 0x40)));
        if (more) b |= 0x80;
        o.push_back(b);
    }
}

void le32(std::vector<unsigned char>& o, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) o.push_back(static_cast<unsigned char>(v >> (8 * i)));
}

// One entry (CIE or FDE): its length field, then `body`, padded with DW_CFA_nop (0) so the whole entry is a multiple of 8.
std::size_t entry(std::vector<unsigned char>& out, const std::vector<unsigned char>& body) {
    std::size_t at = out.size();
    std::size_t len = body.size();
    while ((4 + len) % 8) ++len;
    le32(out, static_cast<std::uint32_t>(len));
    out.insert(out.end(), body.begin(), body.end());
    out.resize(at + 4 + len, 0);
    return at;
}

struct Machine {
    unsigned codeAlign;
    int dataAlign;
    int returnColumn;
    int sp;        // DWARF number of the stack pointer
    int entryOff;  // the CFA is sp + entryOff at a function's first instruction
};

Machine machineOf(Arch arch) {
    if (arch == Arch::Arm64) return Machine{4, -8, 30, 31, 0};
    return Machine{1, -8, 16, 7, 8};
}

// The rules of one function.
class Rules {
public:
    Rules(const Machine& mc, std::size_t start) : mc_(mc), loc_(start), want_(start) {}
    std::vector<unsigned char> out;
    std::string error;

    // The rules that follow hold from `to` on (written only when a rule follows, so a step that changes no rule costs
    // nothing).
    void advance(std::size_t to) {
        if (to > want_) want_ = to;
    }
    void sync() {
        const std::size_t to = want_;
        if (to <= loc_) return;
        std::size_t bytes = to - loc_;
        if (bytes % mc_.codeAlign) {
            error = "a frame step is not on an instruction boundary";
            return;
        }
        std::uint64_t d = bytes / mc_.codeAlign;
        if (d < 64) {
            out.push_back(static_cast<unsigned char>(kAdvanceLoc | d));
        } else if (d <= 0xff) {
            out.push_back(kAdvanceLoc1);
            out.push_back(static_cast<unsigned char>(d));
        } else if (d <= 0xffff) {
            out.push_back(kAdvanceLoc2);
            out.push_back(static_cast<unsigned char>(d));
            out.push_back(static_cast<unsigned char>(d >> 8));
        } else {
            out.push_back(kAdvanceLoc4);
            le32(out, static_cast<std::uint32_t>(d));
        }
        loc_ = to;
    }
    void defCfaOffset(int off) {
        sync();
        out.push_back(kDefCfaOffset);
        uleb(out, static_cast<std::uint64_t>(off));
    }
    void defCfaRegister(int reg) {
        sync();
        out.push_back(kDefCfaRegister);
        uleb(out, static_cast<std::uint64_t>(reg));
    }
    void defCfa(int reg, int off) {
        sync();
        out.push_back(kDefCfa);
        uleb(out, static_cast<std::uint64_t>(reg));
        uleb(out, static_cast<std::uint64_t>(off));
    }
    // Register `reg` saved at CFA + off.
    void saved(int reg, int off) {
        if (off % mc_.dataAlign) {
            error = "a saved register's place is not a multiple of 8 bytes from the frame address";
            return;
        }
        std::int64_t n = off / mc_.dataAlign;
        sync();
        if (n >= 0 && reg < 64) {
            out.push_back(static_cast<unsigned char>(kOffset | reg));
            uleb(out, static_cast<std::uint64_t>(n));
        } else if (n >= 0) {
            out.push_back(kOffsetExtended);
            uleb(out, static_cast<std::uint64_t>(reg));
            uleb(out, static_cast<std::uint64_t>(n));
        } else {
            out.push_back(kOffsetExtendedSf);
            uleb(out, static_cast<std::uint64_t>(reg));
            sleb(out, n);
        }
        regs_.push_back(reg);
    }
    void restoreAll() {
        sync();
        for (int reg : regs_) {
            if (reg < 64) {
                out.push_back(static_cast<unsigned char>(kRestore | reg));
            } else {
                out.push_back(kRestoreExtended);
                uleb(out, static_cast<std::uint64_t>(reg));
            }
        }
        regs_.clear();
    }

private:
    Machine mc_;
    std::size_t loc_;   // where the rules written so far start to hold
    std::size_t want_;  // where the next rule is to hold
    std::vector<int> regs_;
};

}  // namespace

int dwarfRegister(Arch arch, int reg, bool fp) {
    if (arch == Arch::Arm64) return fp ? 64 + reg : reg;
    if (fp) return 17 + reg;
    // x64/encode.hpp's numbers are the instruction encoding's (rax rcx rdx rbx rsp rbp rsi rdi); DWARF orders them
    // rax rdx rcx rbx rsi rdi rbp rsp.
    static const int kLow[8] = {0, 2, 1, 3, 7, 6, 4, 5};
    return reg < 8 ? kLow[reg] : reg;
}

EhFrame ehFrame(const Image& im) {
    EhFrame eh;
    const Machine mc = machineOf(im.arch);
    // The CIE: id 0, version 1, augmentation "zR", the alignment factors, the return address column, one byte of
    // augmentation data (the FDE pointer encoding), then the rule at a function's entry.
    std::vector<unsigned char> cie;
    le32(cie, 0);
    cie.push_back(1);
    for (char c : {'z', 'R', '\0'}) cie.push_back(static_cast<unsigned char>(c));
    uleb(cie, mc.codeAlign);
    sleb(cie, mc.dataAlign);
    uleb(cie, static_cast<std::uint64_t>(mc.returnColumn));
    uleb(cie, 1);
    cie.push_back(kPcrelSdata4);
    cie.push_back(kDefCfa);
    uleb(cie, static_cast<std::uint64_t>(mc.sp));
    uleb(cie, static_cast<std::uint64_t>(mc.entryOff));
    if (im.arch == Arch::X64) {
        cie.push_back(static_cast<unsigned char>(kOffset | mc.returnColumn));  // the return address at CFA - 8
        uleb(cie, 1);
    }
    const std::size_t cieAt = entry(eh.bytes, cie);

    std::vector<Image::Frame> frames = im.frames;
    std::stable_sort(frames.begin(), frames.end(),
                     [](const Image::Frame& a, const Image::Frame& b) { return a.start < b.start; });
    for (const Image::Frame& f : frames) {
        if (f.end <= f.start) continue;
        Rules r(mc, f.start);
        if (f.outermost) {
            r.out.push_back(0x07);  // DW_CFA_undefined: the return address column
            uleb(r.out, static_cast<std::uint64_t>(mc.returnColumn));
        }
        // The depth of the whole prologue: from the stack pointer it ends with up to the CFA.
        int total = mc.entryOff;
        for (const Image::FrameStep& s : f.prolog) total += s.kind == Image::FrameStep::Push ? 8 : s.kind == Image::FrameStep::Alloc ? s.bytes : 0;
        int depth = mc.entryOff;
        bool onFrameReg = false;
        auto toFrameReg = [&] {
            r.advance(f.frameRegAt);
            r.defCfaRegister(dwarfRegister(im.arch, f.frameReg, false));
            onFrameReg = true;
        };
        for (const Image::FrameStep& s : f.prolog) {
            if (f.frameReg >= 0 && !onFrameReg && f.frameRegAt < s.end) toFrameReg();
            r.advance(s.end);
            switch (s.kind) {
            case Image::FrameStep::Push:
                depth += 8;
                if (!onFrameReg) r.defCfaOffset(depth);
                r.saved(dwarfRegister(im.arch, s.reg, false), -depth);
                break;
            case Image::FrameStep::Alloc:
                depth += s.bytes;
                if (!onFrameReg) r.defCfaOffset(depth);
                break;
            case Image::FrameStep::SaveGp:
            case Image::FrameStep::SaveXmm:
                r.saved(dwarfRegister(im.arch, s.reg, s.kind == Image::FrameStep::SaveXmm), s.bytes - total);
                break;
            }
        }
        if (f.frameReg >= 0 && !onFrameReg) toFrameReg();
        if (!onFrameReg) {
            std::vector<Image::FrameAdjust> adjusts = f.adjusts;
            std::sort(adjusts.begin(), adjusts.end(),
                      [](const Image::FrameAdjust& a, const Image::FrameAdjust& b) { return a.from < b.from; });
            std::size_t at = f.prologEnd;
            for (const Image::FrameAdjust& a : adjusts) {
                if (a.from < at || a.to > f.end || a.to <= a.from) continue;
                r.advance(a.from);
                r.defCfaOffset(total + a.bytes);
                r.advance(a.to);
                r.defCfaOffset(total);
                at = a.to;
            }
        }
        if (f.epilog > f.start && f.epilog < f.end) {
            r.advance(f.epilog);
            r.defCfa(mc.sp, mc.entryOff);
            r.restoreAll();
        }
        if (!r.error.empty()) {
            eh.error = r.error;
            return eh;
        }
        std::vector<unsigned char> fde;
        const std::size_t at = eh.bytes.size();
        le32(fde, static_cast<std::uint32_t>(at + 4 - cieAt));  // CIE pointer: back from this field to the CIE
        le32(fde, 0);                                          // pc_begin, filled in by the relocation
        le32(fde, static_cast<std::uint32_t>(f.end - f.start));
        uleb(fde, 0);  // no augmentation data
        fde.insert(fde.end(), r.out.begin(), r.out.end());
        entry(eh.bytes, fde);
        eh.textRefs.emplace_back(at + 8, f.start);
    }
    return eh;
}

}  // namespace okaycodegen
