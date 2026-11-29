// OkayLink round 3: the delay-load import table (see okayms/link_delay.hpp for what it is written from). Our own code.

#include "okayms/link_delay.hpp"

#include <algorithm>
#include <string>

namespace okayms {
namespace {

void put32(std::vector<uint8_t>& bytes, size_t at, uint32_t value) {
    for (int i = 0; i < 4; ++i) bytes[at + static_cast<size_t>(i)] = static_cast<uint8_t>(value >> (8 * i));
}

void add_reloc(Section& section, uint32_t offset, uint32_t symbol, uint16_t type) {
    Relocation r;
    r.offset = offset;
    r.symbol = symbol;
    r.type = type;
    section.relocations.push_back(r);
}

// The shared thunk of one DLL. On entry rax holds the address of the delay import address table entry (the load thunk
// put it there) and the stack is as the caller left it: rsp is 8 past a 16-byte boundary. Four pushes and 0x68 bytes
// bring it back to a boundary, with room for the callee's 32-byte home area and the four argument XMM registers.
const uint8_t kTailMerge[] = {
    0x51,                                // push rcx
    0x52,                                // push rdx
    0x41, 0x50,                          // push r8
    0x41, 0x51,                          // push r9
    0x48, 0x83, 0xEC, 0x68,              // sub rsp, 0x68           (end of prologue: offset 10)
    0x66, 0x0F, 0x7F, 0x44, 0x24, 0x20,  // movdqa [rsp+0x20], xmm0
    0x66, 0x0F, 0x7F, 0x4C, 0x24, 0x30,  // movdqa [rsp+0x30], xmm1
    0x66, 0x0F, 0x7F, 0x54, 0x24, 0x40,  // movdqa [rsp+0x40], xmm2
    0x66, 0x0F, 0x7F, 0x5C, 0x24, 0x50,  // movdqa [rsp+0x50], xmm3
    0x48, 0x8B, 0xD0,                    // mov rdx, rax            (second argument: the address table entry)
    0x48, 0x8D, 0x0D, 0, 0, 0, 0,        // lea rcx, [rip+descriptor]  (first argument; REL32 at offset 40)
    0xE8, 0, 0, 0, 0,                    // call __delayLoadHelper2    (REL32 at offset 45)
    0x66, 0x0F, 0x6F, 0x44, 0x24, 0x20,  // movdqa xmm0, [rsp+0x20]
    0x66, 0x0F, 0x6F, 0x4C, 0x24, 0x30,  // movdqa xmm1, [rsp+0x30]
    0x66, 0x0F, 0x6F, 0x54, 0x24, 0x40,  // movdqa xmm2, [rsp+0x40]
    0x66, 0x0F, 0x6F, 0x5C, 0x24, 0x50,  // movdqa xmm3, [rsp+0x50]
    0x48, 0x83, 0xC4, 0x68,              // add rsp, 0x68
    0x41, 0x59,                          // pop r9
    0x41, 0x58,                          // pop r8
    0x5A,                                // pop rdx
    0x59,                                // pop rcx
    0xFF, 0xE0,                          // jmp rax                 (the function, now in the address table)
};
constexpr uint32_t kTailDescriptorField = 40;
constexpr uint32_t kTailHelperField = 45;

// UNWIND_INFO ("x64 exception handling"): version 1, no handler, prologue of 10 bytes, 5 codes, no frame register. The
// codes, last prologue instruction first: at 10 UWOP_ALLOC_SMALL (op 2) of (12 + 1) * 8 = 0x68 bytes; at 6 push r9, at 4
// push r8, at 2 push rdx, at 1 push rcx (UWOP_PUSH_NONVOL, op 0, the register number in the high nibble); then one empty
// slot, as the count of slots must be even.
const uint8_t kTailUnwind[] = {0x01, 0x0A, 0x05, 0x00, 0x0A, 0xC2, 0x06, 0x90, 0x04, 0x80,
                               0x02, 0x20, 0x01, 0x10, 0x00, 0x00};

std::string lower(const std::string& text) {
    std::string out = text;
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

}  // namespace

ObjectFile delay_import_object(const std::vector<ImportedSymbol>& imports) {
    ObjectFile object;
    object.origin = "the linker (delay-load imports)";
    std::vector<std::string> dlls;  // in the order first met; one entry per DLL whatever the case of its name
    for (const ImportedSymbol& symbol : imports) {
        bool seen = false;
        for (const std::string& dll : dlls) seen = seen || lower(dll) == lower(symbol.dll);
        if (!seen) dlls.push_back(symbol.dll);
    }
    const uint32_t rdata = kScnCntInitData | kScnMemRead;
    const uint32_t data = kScnCntInitData | kScnMemRead | kScnMemWrite;
    Section dir, names, hints, dll_names, iat, handles, text, pdata, xdata;
    dir.name = ".rdata$okdl2";
    dir.characteristics = rdata | 0x00300000u;  // 4-byte aligned
    names.name = ".rdata$okdl4";
    names.characteristics = rdata | kScnAlign8;
    hints.name = ".rdata$okdl6";
    hints.characteristics = rdata | 0x00200000u;  // 2-byte aligned
    dll_names.name = ".rdata$okdl7";
    dll_names.characteristics = rdata | kScnAlign1;
    iat.name = ".data$okdl5";
    iat.characteristics = data | kScnAlign8;
    handles.name = ".data$okdl8";
    handles.characteristics = data | kScnAlign8;
    text.name = ".text$okdl";
    text.characteristics = kScnCntCode | kScnMemExecute | kScnMemRead | kScnAlign16;
    pdata.name = ".pdata";
    pdata.characteristics = rdata | 0x00300000u;
    xdata.name = ".xdata";
    xdata.characteristics = rdata | 0x00300000u;
    // Symbols 0..8: one static symbol at the start of each section, so relocations can name a place in it.
    enum { kDir, kNames, kHints, kDllNames, kIat, kHandles, kText, kPdata, kXdata };
    const char* section_names[] = {".rdata", ".rdata", ".rdata", ".rdata", ".data", ".data", ".text", ".pdata", ".xdata"};
    for (int k = 0; k < 9; ++k) {
        Symbol base;
        base.name = section_names[k];
        base.section = static_cast<int16_t>(k + 1);
        base.storage = kClassStatic;
        object.symbols.push_back(base);
    }
    auto add_symbol = [&](const std::string& name, int section, uint32_t value, uint8_t storage) {
        Symbol symbol;
        symbol.name = name;
        symbol.section = static_cast<int16_t>(section + 1);
        symbol.value = value;
        symbol.storage = storage;
        object.symbols.push_back(symbol);
        return static_cast<uint32_t>(object.symbols.size() - 1);
    };
    Symbol helper;
    helper.name = "__delayLoadHelper2";
    helper.storage = kClassExternal;
    object.symbols.push_back(helper);
    const uint32_t helper_index = static_cast<uint32_t>(object.symbols.size() - 1);

    dir.data.assign((dlls.size() + 1) * 32, 0);
    add_symbol("__okay_delay_import_directory", kDir, 0, kClassExternal);
    add_symbol("__okay_delay_import_directory_end", kDir, static_cast<uint32_t>(dir.data.size()), kClassExternal);
    for (size_t d = 0; d < dlls.size(); ++d) {
        const std::string& dll = dlls[d];
        std::vector<const ImportedSymbol*> list;
        for (const ImportedSymbol& symbol : imports)
            if (lower(symbol.dll) == lower(dll)) list.push_back(&symbol);
        const uint32_t entry = static_cast<uint32_t>(d * 32);
        const uint32_t name_table = static_cast<uint32_t>(names.data.size());
        const uint32_t address_table = static_cast<uint32_t>(iat.data.size());
        const uint32_t handle = static_cast<uint32_t>(handles.data.size());
        const uint32_t dll_name = static_cast<uint32_t>(dll_names.data.size());
        dll_names.data.insert(dll_names.data.end(), dll.begin(), dll.end());
        dll_names.data.push_back(0);
        handles.data.resize(handles.data.size() + 8, 0);
        names.data.resize(names.data.size() + (list.size() + 1) * 8, 0);
        iat.data.resize(iat.data.size() + (list.size() + 1) * 8, 0);
        // The directory entry: Attributes 1 (the fields are RVAs), then the RVAs of the name, the module handle, the
        // address table and the name table; no bound or unload table, time stamp 0. The addends are the places in each
        // section (an ADDR32NB relocation adds what the field holds).
        put32(dir.data, entry + 0, 1);
        put32(dir.data, entry + 4, dll_name);
        put32(dir.data, entry + 8, handle);
        put32(dir.data, entry + 12, address_table);
        put32(dir.data, entry + 16, name_table);
        add_reloc(dir, entry + 4, kDllNames, kRelAmd64Addr32Nb);
        add_reloc(dir, entry + 8, kHandles, kRelAmd64Addr32Nb);
        add_reloc(dir, entry + 12, kIat, kRelAmd64Addr32Nb);
        add_reloc(dir, entry + 16, kNames, kRelAmd64Addr32Nb);
        const uint32_t descriptor = add_symbol("__DELAY_IMPORT_DESCRIPTOR_" + dll, kDir, entry, kClassStatic);
        // The shared thunk, 16-byte aligned.
        while (text.data.size() % 16 != 0) text.data.push_back(0xCC);
        const uint32_t tail_at = static_cast<uint32_t>(text.data.size());
        text.data.insert(text.data.end(), kTailMerge, kTailMerge + sizeof kTailMerge);
        add_reloc(text, tail_at + kTailDescriptorField, descriptor, kRelAmd64Rel32);
        add_reloc(text, tail_at + kTailHelperField, helper_index, kRelAmd64Rel32);
        const uint32_t tail = add_symbol("__tailMerge_" + dll, kText, tail_at, kClassStatic);
        // Its exception table entry {begin, end, unwind information} and the unwind information.
        const uint32_t unwind_at = static_cast<uint32_t>(xdata.data.size());
        xdata.data.insert(xdata.data.end(), kTailUnwind, kTailUnwind + sizeof kTailUnwind);
        const uint32_t pdata_at = static_cast<uint32_t>(pdata.data.size());
        pdata.data.resize(pdata.data.size() + 12, 0);
        put32(pdata.data, pdata_at + 0, tail_at);
        put32(pdata.data, pdata_at + 4, tail_at + static_cast<uint32_t>(sizeof kTailMerge));
        put32(pdata.data, pdata_at + 8, unwind_at);
        add_reloc(pdata, pdata_at + 0, kText, kRelAmd64Addr32Nb);
        add_reloc(pdata, pdata_at + 4, kText, kRelAmd64Addr32Nb);
        add_reloc(pdata, pdata_at + 8, kXdata, kRelAmd64Addr32Nb);
        for (size_t i = 0; i < list.size(); ++i) {
            const ImportedSymbol& imported = *list[i];
            const uint32_t slot = address_table + static_cast<uint32_t>(i * 8);
            const uint32_t name_slot = name_table + static_cast<uint32_t>(i * 8);
            if (imported.by_ordinal) {
                // By ordinal: the ordinal with bit 63 set ("PE Format", "Import Lookup Table").
                put32(names.data, name_slot, imported.ordinal);
                put32(names.data, name_slot + 4, 0x80000000u);
            } else {
                const uint32_t hint_at = static_cast<uint32_t>(hints.data.size());
                hints.data.push_back(static_cast<uint8_t>(imported.hint));
                hints.data.push_back(static_cast<uint8_t>(imported.hint >> 8));
                hints.data.insert(hints.data.end(), imported.name.begin(), imported.name.end());
                hints.data.push_back(0);
                if (hints.data.size() % 2 != 0) hints.data.push_back(0);
                put32(names.data, name_slot, hint_at);
                add_reloc(names, name_slot, kHints, kRelAmd64Addr32Nb);
            }
            const uint32_t imp = add_symbol("__imp_" + imported.name, kIat, slot, kClassExternal);
            // The load thunk: lea rax, [rip+__imp_X]; jmp __tailMerge_<dll>. The address table entry starts out holding
            // its address (ADDR64: a full address, so the image gets a base relocation for it).
            while (text.data.size() % 4 != 0) text.data.push_back(0xCC);
            const uint32_t load_at = static_cast<uint32_t>(text.data.size());
            text.data.insert(text.data.end(), {0x48, 0x8D, 0x05, 0, 0, 0, 0, 0xE9, 0, 0, 0, 0});
            add_reloc(text, load_at + 3, imp, kRelAmd64Rel32);
            add_reloc(text, load_at + 8, tail, kRelAmd64Rel32);
            const uint32_t load = add_symbol("__imp_load_" + imported.name, kText, load_at, kClassStatic);
            add_reloc(iat, slot, load, kRelAmd64Addr64);
            if (imported.data) continue;  // a variable has no call stub
            // A direct call to X lands on a stub that jumps through the address table.
            const uint32_t stub_at = static_cast<uint32_t>(text.data.size());
            text.data.insert(text.data.end(), {0xFF, 0x25, 0, 0, 0, 0, 0xCC, 0xCC});
            add_reloc(text, stub_at + 2, imp, kRelAmd64Rel32);
            Symbol stub;
            stub.name = imported.name;
            stub.section = kText + 1;
            stub.value = stub_at;
            stub.storage = kClassExternal;
            stub.type = 0x20;  // a function
            object.symbols.push_back(stub);
        }
    }
    object.sections = {dir, names, hints, dll_names, iat, handles, text, pdata, xdata};
    return object;
}

}  // namespace okayms
