// okay-winrun's loader (winrun.hpp says what it is written from). The steps, in the order the PE Format document
// describes a loader's job: check the headers, reserve the image's memory, copy the headers and each section to its
// relative address, apply the base relocations when the image could not sit at its preferred address, fill every import
// address table entry from our own exports (kernel32.cpp), give each section its page protection, prepare the thread
// block that GS points at (with the image's thread-local storage), run the TLS callbacks, then call the entry point.
#include "winrun.hpp"

#include "okay/Core/StringUtil.hpp"

#include <asm/prctl.h>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <memory>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace okaywinrun {
namespace {

// Little-endian reads with a bounds check: a short or damaged file is refused, never read past its end.
struct Reader {
    const std::vector<uint8_t>& b;
    bool ok = true;
    uint64_t at(size_t off, int bytes) {
        if (off > b.size() || b.size() - off < static_cast<size_t>(bytes)) { ok = false; return 0; }
        uint64_t v = 0;
        for (int i = bytes - 1; i >= 0; --i) v = (v << 8) | b[off + i];
        return v;
    }
    uint16_t u16(size_t off) { return static_cast<uint16_t>(at(off, 2)); }
    uint32_t u32(size_t off) { return static_cast<uint32_t>(at(off, 4)); }
    uint64_t u64(size_t off) { return at(off, 8); }
};

// Header facts from the PE Format document.
constexpr uint16_t kMachineAmd64 = 0x8664;
constexpr uint16_t kMagicPe32Plus = 0x20b;
constexpr int kDirExport = 0, kDirImport = 1, kDirException = 3, kDirBaseReloc = 5, kDirTls = 9;
constexpr uint32_t kScnExecute = 0x20000000, kScnRead = 0x40000000, kScnWrite = 0x80000000;
constexpr int kRelAbsolute = 0, kRelDir64 = 10;
constexpr uint64_t kImportByOrdinal = 1ull << 63;

// A crash inside the program: say so in one line (the program's own output is already written), exit like a crash.
void OnCrash(int sig, siginfo_t* info, void* ctx) {
    char line[160];
    const auto* uc = static_cast<const ucontext_t*>(ctx);
    const int n = std::snprintf(line, sizeof line, "okay-winrun: the program crashed (signal %d, address %p, at %p)\n", sig,
                                info ? info->si_addr : nullptr, reinterpret_cast<void*>(uc->uc_mcontext.gregs[REG_RIP]));
    if (n > 0) { ssize_t w = write(2, line, static_cast<size_t>(n)); (void)w; }
    _exit(128 + sig);
}

void CatchCrashes() {
    static char altStack[64 * 1024];
    stack_t ss{};
    ss.ss_sp = altStack;
    ss.ss_size = sizeof altStack;
    sigaltstack(&ss, nullptr);
    struct sigaction sa{};
    sa.sa_sigaction = OnCrash;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE}) sigaction(sig, &sa, nullptr);
}

}  // namespace

namespace {
ExportTable*& Head() {
    static ExportTable* head = nullptr;
    return head;
}

// The trap a missing import points at (lazy mode). Each missing import gets 22 bytes of x64 code of its own:
//   mov rcx, <address of "dll!name">   (48 B9 imm64)
//   mov rax, <MissingCalled>           (48 B8 imm64)
//   jmp rax                            (FF E0)
// so MissingCalled receives the name as its first argument in the Microsoft convention.
[[noreturn]] void __attribute__((ms_abi)) MissingCalled(const char* what) {
    char line[300];
    const int n = std::snprintf(line, sizeof line, "okay-winrun: the program called %s, which okay-winrun does not have yet\n", what);
    if (n > 0) { ssize_t w = write(2, line, static_cast<size_t>(n)); (void)w; }
    _exit(127);
}

void* MakeTrap(const std::string& what) {
    static uint8_t* page = nullptr;
    static size_t used = 0;
    constexpr size_t kPage = 1 << 16, kStub = 24;
    if (!page || used + kStub > kPage) {
        void* p = mmap(nullptr, kPage, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p == MAP_FAILED) return nullptr;
        page = static_cast<uint8_t*>(p);
        used = 0;
    }
    const char* name = strdup(what.c_str());  // kept for the life of the process
    const uint64_t nameAddr = reinterpret_cast<uint64_t>(name), fn = reinterpret_cast<uint64_t>(&MissingCalled);
    uint8_t* c = page + used;
    c[0] = 0x48; c[1] = 0xB9; std::memcpy(c + 2, &nameAddr, 8);
    c[10] = 0x48; c[11] = 0xB8; std::memcpy(c + 12, &fn, 8);
    c[20] = 0xFF; c[21] = 0xE0;
    used += kStub;
    return c;
}
}  // namespace

// Calls a thread's start function `fn(arg)` (Microsoft x64 convention) with defined register values: the volatile
// integer registers and every XMM register zero, RCX = arg, a 32-byte home area above an aligned stack. Our own choice,
// so a program never starts from leftovers of okay-winrun's own code.
extern "C" uint64_t okaywinrun_call_clean(void* fn, void* arg);
__asm__(
    ".text\n"
    ".globl okaywinrun_call_clean\n"
    ".type okaywinrun_call_clean, @function\n"
    "okaywinrun_call_clean:\n"
    "    pushq %rbp\n  movq %rsp, %rbp\n  andq $-16, %rsp\n"
    "    movq %rdi, %r11\n  movq %rsi, %rcx\n"
    "    xorl %eax, %eax\n  xorl %edx, %edx\n  xorl %r8d, %r8d\n  xorl %r9d, %r9d\n  xorl %r10d, %r10d\n"
    "    xorl %esi, %esi\n  xorl %edi, %edi\n"
    "    pxor %xmm0, %xmm0\n  pxor %xmm1, %xmm1\n  pxor %xmm2, %xmm2\n  pxor %xmm3, %xmm3\n"
    "    pxor %xmm4, %xmm4\n  pxor %xmm5, %xmm5\n  pxor %xmm6, %xmm6\n  pxor %xmm7, %xmm7\n"
    "    pxor %xmm8, %xmm8\n  pxor %xmm9, %xmm9\n  pxor %xmm10, %xmm10\n pxor %xmm11, %xmm11\n"
    "    pxor %xmm12, %xmm12\n pxor %xmm13, %xmm13\n pxor %xmm14, %xmm14\n pxor %xmm15, %xmm15\n"
    "    subq $32, %rsp\n  callq *%r11\n"
    "    movq %rbp, %rsp\n  popq %rbp\n  ret\n"
    ".size okaywinrun_call_clean, .-okaywinrun_call_clean\n");

ExportTable::ExportTable(const Export* items_, size_t count_) : items(items_), count(count_), next(Head()) { Head() = this; }

const std::vector<Export>& BuiltinExports() {
    static std::vector<Export> all;
    static size_t seen = 0;
    size_t n = 0;
    for (ExportTable* t = Head(); t; t = t->next) n += t->count;
    if (n != seen) {
        all.clear();
        for (ExportTable* t = Head(); t; t = t->next) all.insert(all.end(), t->items, t->items + t->count);
        seen = n;
    }
    return all;
}

void* FindExport(const std::string& dll, const std::string& name) {
    const std::string d = okay::str::LowerAscii(dll);
    for (ExportTable* t = Head(); t; t = t->next)
        for (size_t i = 0; i < t->count; ++i)
            if (d == t->items[i].dll && name == t->items[i].name) return t->items[i].address;
    return nullptr;
}

std::vector<TlsTemplate>& TlsTemplates() {
    static std::vector<TlsTemplate> t;
    return t;
}
void*& MainImage() {
    static void* base = nullptr;
    return base;
}
void* ProcessBlock() {
    static uint8_t* peb = static_cast<uint8_t*>(std::calloc(1, 0x1000));
    return peb;
}

// A thread block for the calling thread (Microsoft's documented NT_TIB and TEB fields okay-winrun fills): StackBase
// (0x08) and StackLimit (0x10) of this thread's stack, Self (0x30), ClientId (0x40 process, 0x48 thread),
// ThreadLocalStoragePointer (0x58: an array with this thread's copy of each image's TLS template), the PEB (0x60),
// LastErrorValue (0x68, zero), and the 64 TlsSlots of TlsAlloc at 0x1480. Never freed while the thread runs.
void* NewThreadBlock() {
    auto* teb = static_cast<uint8_t*>(std::calloc(1, kTebSize));
    if (!teb) return nullptr;
    pthread_attr_t attr;
    void* stackLow = nullptr;
    size_t stackSize = 0;
    if (pthread_getattr_np(pthread_self(), &attr) == 0) {
        pthread_attr_getstack(&attr, &stackLow, &stackSize);
        pthread_attr_destroy(&attr);
    }
    const auto& templates = TlsTemplates();
    auto** slots = static_cast<void**>(std::calloc(templates.size() + 1, sizeof(void*)));
    for (const TlsTemplate& t : templates) {
        auto* block = static_cast<uint8_t*>(std::calloc(1, (t.end - t.start) + t.zeroFill + 16));
        if (!block || !slots) return nullptr;
        std::memcpy(block, reinterpret_cast<void*>(t.start), t.end - t.start);
        slots[t.index] = block;
    }
    const uint64_t stackBase = reinterpret_cast<uint64_t>(stackLow) + stackSize, stackLimit = reinterpret_cast<uint64_t>(stackLow);
    const uint64_t self = reinterpret_cast<uint64_t>(teb), slotsAddr = reinterpret_cast<uint64_t>(slots),
                   peb = reinterpret_cast<uint64_t>(ProcessBlock());
    const uint64_t pid = static_cast<uint64_t>(getpid()), tid = static_cast<uint64_t>(syscall(SYS_gettid));
    std::memcpy(teb + 0x08, &stackBase, 8);
    std::memcpy(teb + 0x10, &stackLimit, 8);
    std::memcpy(teb + 0x30, &self, 8);
    std::memcpy(teb + 0x40, &pid, 8);
    std::memcpy(teb + 0x48, &tid, 8);
    std::memcpy(teb + 0x58, &slotsAddr, 8);
    std::memcpy(teb + 0x60, &peb, 8);
    return teb;
}

bool EnterThreadBlock(void* teb) {
    return syscall(SYS_arch_prctl, ARCH_SET_GS, reinterpret_cast<uint64_t>(teb)) == 0;
}

void RunTlsCallbacks(uint32_t reason) {
    using TlsCallback = void(__attribute__((ms_abi)) *)(void*, uint32_t, void*);
    for (const TlsTemplate& t : TlsTemplates())
        for (uint64_t fn : t.callbacks) reinterpret_cast<TlsCallback>(fn)(t.module, reason, nullptr);
}

bool ReadImage(const std::vector<uint8_t>& bytes, ImageInfo& info, std::string& error) {
    Reader r{bytes};
    if (bytes.size() < 64 || bytes[0] != 'M' || bytes[1] != 'Z') { error = "not a Windows program (no MZ header)"; return false; }
    const uint32_t pe = r.u32(0x3c);  // e_lfanew: where the PE signature starts
    if (!r.ok || r.u32(pe) != 0x00004550u) { error = "not a PE file (no PE signature)"; return false; }
    const size_t coff = pe + 4;
    if (r.u16(coff) != kMachineAmd64) { error = "not an x64 program (only x64 is supported)"; return false; }
    const uint16_t nSections = r.u16(coff + 2);
    const uint16_t optSize = r.u16(coff + 16);
    info.isDll = (r.u16(coff + 18) & 0x2000) != 0;  // IMAGE_FILE_DLL
    const size_t opt = coff + 20;
    if (r.u16(opt) != kMagicPe32Plus) { error = "not a PE32+ (64-bit) optional header"; return false; }
    info.entryRva = r.u32(opt + 16);
    info.preferredBase = r.u64(opt + 24);
    info.sizeOfImage = r.u32(opt + 56);
    info.sizeOfHeaders = r.u32(opt + 60);
    info.subsystem = r.u16(opt + 68);
    info.dllCharacteristics = r.u16(opt + 70);
    info.stackReserve = r.u64(opt + 72);
    const uint32_t nDirs = r.u32(opt + 108);
    auto dir = [&](int i, uint32_t& rva, uint32_t& size) {
        rva = size = 0;
        if (static_cast<uint32_t>(i) < nDirs) { rva = r.u32(opt + 112 + 8 * i); size = r.u32(opt + 116 + 8 * i); }
    };
    uint32_t importRva, importSize;
    dir(kDirImport, importRva, importSize);
    dir(kDirBaseReloc, info.relocRva, info.relocSize);
    dir(kDirTls, info.tlsRva, info.tlsSize);
    dir(kDirExport, info.exportRva, info.exportSize);
    dir(kDirException, info.pdataRva, info.pdataSize);
    const size_t secTable = opt + optSize;
    for (uint16_t i = 0; i < nSections; ++i) {
        const size_t s = secTable + 40u * i;
        ImageInfo::Section sec;
        for (int k = 0; k < 8 && s + k < bytes.size() && bytes[s + k]; ++k) sec.name += static_cast<char>(bytes[s + k]);
        sec.virtualSize = r.u32(s + 8);
        sec.rva = r.u32(s + 12);
        sec.fileSize = r.u32(s + 16);
        sec.fileOffset = r.u32(s + 20);
        sec.flags = r.u32(s + 36);
        info.sections.push_back(sec);
    }
    if (!r.ok) { error = "the headers are cut short"; return false; }
    if (info.sizeOfImage == 0 || info.sizeOfImage > (1u << 30)) { error = "the image size is not believable"; return false; }
    for (const auto& sec : info.sections) {
        if (static_cast<uint64_t>(sec.rva) + std::max(sec.virtualSize, sec.fileSize) > info.sizeOfImage) {
            error = "section " + sec.name + " lies outside the image";
            return false;
        }
        if (sec.fileSize && static_cast<uint64_t>(sec.fileOffset) + sec.fileSize > bytes.size()) {
            error = "section " + sec.name + " is cut short in the file";
            return false;
        }
    }
    // Imports, read from the file by mapping each RVA to its section (the image is not loaded yet).
    auto fileOff = [&](uint32_t rva, size_t& off) {
        for (const auto& sec : info.sections)
            if (rva >= sec.rva && rva < sec.rva + std::max(sec.virtualSize, sec.fileSize) && rva - sec.rva < sec.fileSize) {
                off = sec.fileOffset + (rva - sec.rva);
                return true;
            }
        if (rva < info.sizeOfHeaders) { off = rva; return true; }
        return false;
    };
    auto cstr = [&](uint32_t rva) {
        size_t off;
        std::string s;
        if (!fileOff(rva, off)) return s;
        while (off < bytes.size() && bytes[off] && s.size() < 512) s += static_cast<char>(bytes[off++]);
        return s;
    };
    if (importRva) {
        size_t d;
        if (!fileOff(importRva, d)) { error = "the import directory is not in any section"; return false; }
        for (;; d += 20) {
            const uint32_t lookup = r.u32(d), nameRva = r.u32(d + 12), iat = r.u32(d + 16);
            if (!r.ok) { error = "the import directory is cut short"; return false; }
            if (lookup == 0 && nameRva == 0 && iat == 0) break;
            const std::string dll = cstr(nameRva);
            size_t t;
            if (!fileOff(lookup ? lookup : iat, t)) { error = "an import table of " + dll + " is not in any section"; return false; }
            for (uint32_t k = 0;; ++k, t += 8) {
                const uint64_t e = r.u64(t);
                if (!r.ok) { error = "an import table of " + dll + " is cut short"; return false; }
                if (e == 0) break;
                ImageInfo::Import imp;
                imp.dll = dll;
                imp.iatRva = iat + 8 * k;
                imp.name = (e & kImportByOrdinal) ? "#" + std::to_string(e & 0xffff) : cstr(static_cast<uint32_t>(e & 0x7fffffff) + 2);
                info.imports.push_back(imp);
            }
        }
    }
    return true;
}

namespace {

std::string& ProgramFolder() {
    static std::string dir;
    return dir;
}
const RunOptions*& CurrentOptions() {
    static const RunOptions* options = nullptr;
    return options;
}

// The file name of `dll` in lower case, with ".dll" added when it has no extension (LoadLibrary's documented rule).
std::string DllFileName(const std::string& dll) {
    std::string n = dll;
    const size_t cut = n.find_last_of("/\\");
    if (cut != std::string::npos) n = n.substr(cut + 1);
    n = okay::str::LowerAscii(n);
    if (n.find('.') == std::string::npos) n += ".dll";
    return n;
}

// Maps, relocates and protects one image and fills its imports (loading the DLL files it names); registers its TLS.
Module* MapImage(const std::vector<uint8_t>& bytes, const std::string& path, std::string& error, std::vector<Module*>& fresh) {
    auto mod = std::make_unique<Module>();
    if (!ReadImage(bytes, mod->info, error)) return nullptr;
    const ImageInfo& info = mod->info;
    mod->path = path;
    mod->name = DllFileName(path);

    // Memory: at the preferred address when it is free, else anywhere (then the relocations must be there).
    const size_t size = (info.sizeOfImage + 0xfffu) & ~size_t{0xfff};
    void* want = reinterpret_cast<void*>(info.preferredBase);
    // OKAY_WINRUN_RELOCATE=1 never takes the preferred address, so the relocation path is tested on every program.
    const char* force = std::getenv("OKAY_WINRUN_RELOCATE");
    void* mem = (force && *force == '1') ? MAP_FAILED
                                         : mmap(want, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (mem == MAP_FAILED) mem = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mem == MAP_FAILED) { error = "could not reserve memory for " + mod->name; return nullptr; }
    auto* base = static_cast<uint8_t*>(mem);
    mod->base = base;
    std::memcpy(base, bytes.data(), std::min<size_t>(info.sizeOfHeaders, std::min(bytes.size(), size)));
    for (const auto& sec : info.sections)
        if (sec.fileSize) std::memcpy(base + sec.rva, bytes.data() + sec.fileOffset, std::min(sec.fileSize, std::max(sec.virtualSize, sec.fileSize)));

    // Base relocations: each block names a 4 KiB page and lists 16-bit entries (type in the top 4 bits, offset below).
    const int64_t delta = static_cast<int64_t>(reinterpret_cast<uint64_t>(base) - info.preferredBase);
    if (delta != 0) {
        if (!info.relocRva) { error = mod->name + " must load at its own address, and that address is taken"; return nullptr; }
        uint32_t at = info.relocRva;
        const uint32_t end = info.relocRva + info.relocSize;
        while (at + 8 <= end && end <= info.sizeOfImage) {
            uint32_t page, blockSize;
            std::memcpy(&page, base + at, 4);
            std::memcpy(&blockSize, base + at + 4, 4);
            if (blockSize < 8 || at + blockSize > end) break;
            for (uint32_t e = at + 8; e + 2 <= at + blockSize; e += 2) {
                uint16_t entry;
                std::memcpy(&entry, base + e, 2);
                const int type = entry >> 12;
                const uint32_t where = page + (entry & 0xfff);
                if (type == kRelAbsolute) continue;
                if (type != kRelDir64 || where + 8 > info.sizeOfImage) { error = "a base relocation of an unsupported kind in " + mod->name; return nullptr; }
                uint64_t v;
                std::memcpy(&v, base + where, 8);
                v += static_cast<uint64_t>(delta);
                std::memcpy(base + where, &v, 8);
            }
            at += blockSize;
        }
    }

    // Registered before its imports are filled, so two DLLs that import from each other find each other.
    Module* m = mod.get();
    Modules().push_back(mod.release());

    // Imports: our own DLLs first, then DLL files (loaded now, with their own imports); a missing one becomes a trap,
    // or refuses the program in strict mode.
    std::string missing;
    for (const auto& imp : info.imports) {
        void* fn = nullptr;
        if (IsBuiltinDll(imp.dll)) {
            fn = FindExport(imp.dll, imp.name);
        } else {
            std::string why;
            Module* dep = LoadDll(imp.dll, why, fresh);
            if (dep) fn = ModuleExport(dep, imp.name);
            else if (CurrentOptions() && CurrentOptions()->strict) { error = why; return nullptr; }
        }
        if (!fn) {
            missing += "\n  " + imp.dll + "!" + imp.name;
            fn = MakeTrap(imp.dll + "!" + imp.name);
            if (!fn) { error = "could not make the trap for a missing import"; return nullptr; }
        }
        const uint64_t addr = reinterpret_cast<uint64_t>(fn);
        std::memcpy(base + imp.iatRva, &addr, 8);
    }
    if (!missing.empty() && CurrentOptions() && CurrentOptions()->strict) {
        error = mod->name + " imports functions okay-winrun does not have:" + missing;
        return nullptr;
    }

    // Thread-local storage (the TLS directory holds addresses, already relocated): this image's template, its index
    // (written to AddressOfIndex) and its callbacks; each thread gets its own copy in NewThreadBlock.
    const uint64_t imageBase = reinterpret_cast<uint64_t>(base);
    if (info.tlsRva) {
        if (info.tlsRva + 40 > info.sizeOfImage) { error = "the TLS directory of " + m->name + " lies outside the image"; return nullptr; }
        TlsTemplate t;
        uint64_t indexVa, callbacksVa;
        std::memcpy(&t.start, base + info.tlsRva, 8);
        std::memcpy(&t.end, base + info.tlsRva + 8, 8);
        std::memcpy(&indexVa, base + info.tlsRva + 16, 8);
        std::memcpy(&callbacksVa, base + info.tlsRva + 24, 8);
        std::memcpy(&t.zeroFill, base + info.tlsRva + 32, 4);
        auto inImage = [&](uint64_t va, uint64_t n) { return va >= imageBase && va - imageBase + n <= info.sizeOfImage; };
        if (t.end < t.start || !inImage(t.start, t.end - t.start) || (indexVa && !inImage(indexVa, 4))) {
            error = "the TLS directory of " + m->name + " points outside the image";
            return nullptr;
        }
        for (uint64_t va = callbacksVa; va && inImage(va, 8); va += 8) {
            uint64_t fn;
            std::memcpy(&fn, reinterpret_cast<void*>(va), 8);
            if (!fn) break;
            if (!inImage(fn, 1)) { error = "a TLS callback of " + m->name + " points outside the image"; return nullptr; }
            t.callbacks.push_back(fn);
        }
        t.module = base;
        t.index = static_cast<uint32_t>(TlsTemplates().size());
        if (indexVa) std::memcpy(reinterpret_cast<void*>(indexVa), &t.index, 4);
        TlsTemplates().push_back(t);
    }

    // Page protection by each section's flags (read, write, execute), when sections start on page boundaries.
    for (const auto& sec : info.sections) {
        if (sec.rva & 0xfff) continue;  // smaller alignment: the image stays read-write, which is enough to run
        int prot = 0;
        if (sec.flags & kScnRead) prot |= PROT_READ;
        if (sec.flags & kScnWrite) prot |= PROT_WRITE;
        if (sec.flags & kScnExecute) prot |= PROT_EXEC | PROT_READ;
        const size_t len = (std::max(sec.virtualSize, sec.fileSize) + 0xfffu) & ~size_t{0xfff};
        if (len) mprotect(base + sec.rva, len, prot ? prot : PROT_READ);
    }
    fresh.push_back(m);
    return m;
}

bool ReadWholeFile(const std::string& path, std::vector<uint8_t>& out) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    out.clear();
    uint8_t buf[1 << 16];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out.insert(out.end(), buf, buf + n);
    std::fclose(f);
    return true;
}

}  // namespace

std::vector<Module*>& Modules() {
    static std::vector<Module*> list;
    return list;
}

Module* ModuleAt(const void* base) {
    for (Module* m : Modules())
        if (m->base == base) return m;
    return nullptr;
}

bool IsBuiltinDll(const std::string& dll) {
    const std::string n = DllFileName(dll);
    for (ExportTable* t = Head(); t; t = t->next)
        for (size_t i = 0; i < t->count; ++i)
            if (n == t->items[i].dll) return true;
    return false;
}

// Our own DLLs get fake handles: distinct, never-mapped addresses (one per DLL name), so GetProcAddress can tell them
// apart from loaded images.
void* BuiltinDllHandle(const std::string& dll) {
    static std::vector<std::string> names;
    const std::string n = DllFileName(dll);
    size_t i = 0;
    while (i < names.size() && names[i] != n) ++i;
    if (i == names.size()) names.push_back(n);
    return reinterpret_cast<void*>(0x7ff000000000ull + 0x10000ull * (i + 1));
}
std::string BuiltinDllName(const void* handle) {
    for (ExportTable* t = Head(); t; t = t->next)
        for (size_t i = 0; i < t->count; ++i)
            if (BuiltinDllHandle(t->items[i].dll) == handle) return t->items[i].dll;
    return std::string();
}

Module* LoadDll(const std::string& dll, std::string& error, std::vector<Module*>& fresh) {
    const std::string name = DllFileName(dll);
    for (Module* m : Modules())
        if (m->name == name) return m;
    // Where to look: the path as given when it has a folder, else next to the program, then the current folder.
    std::vector<std::string> tries;
    std::string given = dll;
    for (char& c : given) if (c == '\\') c = '/';
    if (given.find('/') != std::string::npos) tries.push_back(given);
    if (!ProgramFolder().empty()) tries.push_back(ProgramFolder() + "/" + name);
    tries.push_back(name);
    std::vector<uint8_t> bytes;
    for (const std::string& path : tries) {
        // A file named differently in case (MATH.DLL for math.dll) is found too, as on Windows.
        if (ReadWholeFile(path, bytes)) return MapImage(bytes, path, error, fresh);
        const size_t cut = path.find_last_of('/');
        const std::string folder = cut == std::string::npos ? "." : path.substr(0, cut);
        if (DIR* d = opendir(folder.c_str())) {
            std::string hit;
            while (dirent* e = readdir(d))
                if (okay::str::LowerAscii(e->d_name) == name) hit = folder + "/" + e->d_name;
            closedir(d);
            if (!hit.empty() && ReadWholeFile(hit, bytes)) return MapImage(bytes, hit, error, fresh);
        }
    }
    error = "cannot find " + name + " (looked next to the program and in the current folder)";
    return nullptr;
}

void* ModuleExport(Module* m, const std::string& wanted) {
    std::string name = wanted;
    for (int hops = 0; m && hops < 8; ++hops) {  // forwarders are followed, a few levels at most
        const ImageInfo& info = m->info;
        if (!info.exportRva || info.exportRva + 40 > info.sizeOfImage) return nullptr;
        const uint8_t* dir = m->base + info.exportRva;
        uint32_t ordinalBase, nFunctions, nNames, functionsRva, namesRva, ordinalsRva;
        std::memcpy(&ordinalBase, dir + 16, 4);
        std::memcpy(&nFunctions, dir + 20, 4);
        std::memcpy(&nNames, dir + 24, 4);
        std::memcpy(&functionsRva, dir + 28, 4);
        std::memcpy(&namesRva, dir + 32, 4);
        std::memcpy(&ordinalsRva, dir + 36, 4);
        auto fits = [&](uint32_t rva, uint64_t n) { return static_cast<uint64_t>(rva) + n <= info.sizeOfImage; };
        if (!fits(functionsRva, 4ull * nFunctions) || !fits(namesRva, 4ull * nNames) || !fits(ordinalsRva, 2ull * nNames)) return nullptr;
        int64_t slot = -1;
        if (!name.empty() && name[0] == '#') {
            slot = static_cast<int64_t>(std::strtoul(name.c_str() + 1, nullptr, 10)) - ordinalBase;
        } else {
            for (uint32_t i = 0; i < nNames && slot < 0; ++i) {
                uint32_t nameRva;
                std::memcpy(&nameRva, m->base + namesRva + 4 * i, 4);
                if (nameRva < info.sizeOfImage && std::strncmp(reinterpret_cast<const char*>(m->base + nameRva), name.c_str(), info.sizeOfImage - nameRva) == 0) {
                    uint16_t ord;
                    std::memcpy(&ord, m->base + ordinalsRva + 2 * i, 2);
                    slot = ord;
                }
            }
        }
        if (slot < 0 || slot >= nFunctions) return nullptr;
        uint32_t rva;
        std::memcpy(&rva, m->base + functionsRva + 4 * slot, 4);
        if (!rva || rva >= info.sizeOfImage) return nullptr;
        // An address inside the export directory is a forwarder: "OTHERDLL.Function" or "OTHERDLL.#12".
        if (rva >= info.exportRva && rva < info.exportRva + info.exportSize) {
            const std::string fwd(reinterpret_cast<const char*>(m->base + rva), strnlen(reinterpret_cast<const char*>(m->base + rva), info.sizeOfImage - rva));
            const size_t dot = fwd.find('.');
            if (dot == std::string::npos) return nullptr;
            const std::string target = fwd.substr(0, dot) + ".dll", fn = fwd.substr(dot + 1);
            if (IsBuiltinDll(target)) return FindExport(target, fn);
            std::string why;
            std::vector<Module*> fresh;
            m = LoadDll(target, why, fresh);
            AttachDlls(fresh, why);
            name = fn;  // follow the forwarder with the new name
            continue;
        }
        return m->base + rva;
    }
    return nullptr;
}

bool AttachDlls(const std::vector<Module*>& fresh, std::string& error) {
    using DllMain = int(__attribute__((ms_abi)) *)(void*, uint32_t, void*);
    for (Module* m : fresh) {
        if (!m->info.isDll || m->attached) continue;
        m->attached = true;
        if (m->info.entryRva && !reinterpret_cast<DllMain>(m->base + m->info.entryRva)(m->base, 1, nullptr)) {
            error = "the DllMain of " + m->name + " returned FALSE";
            return false;
        }
    }
    return true;
}

std::vector<std::string>& ProgramArguments() {
    static std::vector<std::string> args;
    return args;
}

namespace {
std::vector<void (*)()>& ExitHooks() {
    static std::vector<void (*)()> hooks;
    return hooks;
}
}  // namespace

void AddProcessExitHook(void (*hook)()) { ExitHooks().push_back(hook); }

void RunProcessExitHooks() {
    static std::atomic<bool> ran{false};
    if (ran.exchange(true)) return;
    for (size_t i = ExitHooks().size(); i-- > 0;) ExitHooks()[i]();
}

int RunImage(const std::vector<uint8_t>& bytes, const std::vector<std::string>& args, std::string& error,
             const RunOptions& options) {
    CurrentOptions() = &options;
    ProgramArguments() = args;
    if (!args.empty()) {
        const size_t cut = args[0].find_last_of('/');
        ProgramFolder() = cut == std::string::npos ? "." : args[0].substr(0, cut);
    }
    std::vector<Module*> fresh;
    Module* main = MapImage(bytes, args.empty() ? "program.exe" : args[0], error, fresh);
    if (!main) return 127;
    MainImage() = main->base;
    const uint64_t imageBase = reinterpret_cast<uint64_t>(main->base);
    std::memcpy(static_cast<uint8_t*>(ProcessBlock()) + 0x10, &imageBase, 8);  // PEB.ImageBaseAddress

    // The program runs on a thread of its own, as on Windows: a fresh, zero-filled stack of the size its header asks
    // for (SizeOfStackReserve; at least 1 MiB), not the loader's used stack.
    struct Start {
        Module* main;
        std::vector<Module*>* fresh;
        std::string* error;
        int code;
    } start{main, &fresh, &error, 127};
    auto body = [](void* arg) -> void* {
        auto* st = static_cast<Start*>(arg);
        void* teb = NewThreadBlock();
        if (!teb || !EnterThreadBlock(teb)) { *st->error = "could not point GS at the thread block"; return nullptr; }
        CatchCrashes();
        RegisterProgramMainThread();  // OpenThread can find the program's main thread by its id
        // The floating-point state a Windows x64 thread starts with (Microsoft, "x64 calling convention": MXCSR 0x1F80,
        // the x87 control word 0x027F, which is 53-bit precision; Linux starts with 0x037F, 64-bit).
        const uint16_t fpcsr = 0x027F;
        const uint32_t mxcsr = 0x1F80;
        __asm__ volatile("fldcw %0\n\tldmxcsr %1" : : "m"(fpcsr), "m"(mxcsr));
        // TLS callbacks with DLL_PROCESS_ATTACH (1), the DLLs' DllMain (dependencies first), then the program's entry
        // point; all in the Microsoft x64 convention.
        RunTlsCallbacks(1);
        if (!AttachDlls(*st->fresh, *st->error)) return nullptr;
        const uint32_t code = static_cast<uint32_t>(okaywinrun_call_clean(st->main->base + st->main->info.entryRva, ProcessBlock()));
        RunProcessExitHooks();
        st->code = static_cast<int>(code);
        return nullptr;
    };
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    const uint64_t want = main->info.stackReserve > (1u << 20) ? main->info.stackReserve : (1u << 20);
    const size_t stackSize = static_cast<size_t>(want < (1ull << 30) ? want : (1ull << 30));
    pthread_attr_setstacksize(&attr, stackSize);
    pthread_t t;
    if (pthread_create(&t, &attr, body, &start) != 0) { pthread_attr_destroy(&attr); error = "could not start the program's thread"; return 127; }
    pthread_attr_destroy(&attr);
    pthread_join(t, nullptr);
    const int code = start.code;
    return code;  // an entry point that returns ends the process with its value, as ExitProcess does
}

}  // namespace okaywinrun
