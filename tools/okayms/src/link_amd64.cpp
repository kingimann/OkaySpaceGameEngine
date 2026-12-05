// OkayLink's AMD64 machine table (include/okayms/link_target.hpp). The relocation numbers and their meanings are the
// "x64 Processors" list of relocation types in Microsoft's "PE Format" document; the import stub is the x64
// instruction `jmp qword ptr [rip+disp32]` (FF 25 disp32) from the Intel/AMD instruction set manuals. Our own code.

#include "okayms/coff.hpp"
#include "okayms/link_target.hpp"

namespace okayms {
namespace {

uint32_t get32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}
uint64_t get64(const uint8_t* p) {
    uint64_t value = 0;
    for (int i = 0; i < 8; ++i) value |= static_cast<uint64_t>(p[i]) << (8 * i);
    return value;
}
void put32(uint8_t* p, uint32_t value) {
    for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(value >> (8 * i));
}
void put64(uint8_t* p, uint64_t value) {
    for (int i = 0; i < 8; ++i) p[i] = static_cast<uint8_t>(value >> (8 * i));
}
bool fits_signed32(int64_t value) {
    return value >= -2147483647LL - 1 && value <= 2147483647LL;
}

const char* amd64_name(uint16_t type) {
    static const char* const names[] = {
        "IMAGE_REL_AMD64_ABSOLUTE", "IMAGE_REL_AMD64_ADDR64",   "IMAGE_REL_AMD64_ADDR32",  "IMAGE_REL_AMD64_ADDR32NB",
        "IMAGE_REL_AMD64_REL32",    "IMAGE_REL_AMD64_REL32_1",  "IMAGE_REL_AMD64_REL32_2", "IMAGE_REL_AMD64_REL32_3",
        "IMAGE_REL_AMD64_REL32_4",  "IMAGE_REL_AMD64_REL32_5",  "IMAGE_REL_AMD64_SECTION", "IMAGE_REL_AMD64_SECREL",
        "IMAGE_REL_AMD64_SECREL7",  "IMAGE_REL_AMD64_TOKEN",    "IMAGE_REL_AMD64_SREL32",  "IMAGE_REL_AMD64_PAIR",
        "IMAGE_REL_AMD64_SSPAN32"};
    return type < sizeof names / sizeof names[0] ? names[type] : nullptr;
}

uint32_t amd64_width(uint16_t type) {
    if (type == kRelAmd64Addr64) return 8;
    if (type == kRelAmd64Section) return 2;
    if (type == kRelAmd64Addr32 || type == kRelAmd64Addr32Nb || type == kRelAmd64Secrel) return 4;
    if (type >= kRelAmd64Rel32 && type <= kRelAmd64Rel32 + 5) return 4;
    return 0;
}

RelocationResult amd64_apply(uint16_t type, uint8_t* field, const RelocationValue& v) {
    switch (type) {
        case kRelAmd64Absolute:
            return RelocationResult::done;
        case kRelAmd64Addr64:
            put64(field, get64(field) + v.target_va);
            return v.absolute ? RelocationResult::done : RelocationResult::done_absolute;
        // ADDR32 and ADDR32NB: the 32 bits already in the field are a signed addend (MSVC writes `table[i - 1]` with an
        // RVA as `imagerel table - 4`, the field holding 0xFFFFFFFC). The result, the address or RVA plus that addend,
        // must be a 32-bit unsigned value.
        case kRelAmd64Addr32: {
            const int64_t sum = static_cast<int64_t>(static_cast<int32_t>(get32(field))) + static_cast<int64_t>(v.target_va);
            if ((sum < 0 || sum > 0xFFFFFFFFLL) && !v.truncate) return RelocationResult::overflow;
            put32(field, static_cast<uint32_t>(static_cast<uint64_t>(sum)));
            return RelocationResult::done;
        }
        case kRelAmd64Addr32Nb: {
            if (v.absolute) return RelocationResult::bad_target;
            const int64_t sum = static_cast<int64_t>(static_cast<int32_t>(get32(field))) + static_cast<int64_t>(v.target_rva);
            if (sum < 0 || sum > 0xFFFFFFFFLL) return RelocationResult::overflow;
            put32(field, static_cast<uint32_t>(sum));
            return RelocationResult::done;
        }
        case kRelAmd64Secrel:
            // The target's offset from the start of its image section (a thread_local's place in .tls).
            if (v.absolute) return RelocationResult::bad_target;
            put32(field, get32(field) + v.target_section_offset);
            return RelocationResult::done;
        case kRelAmd64Section: {
            if (v.absolute) return RelocationResult::bad_target;
            const uint32_t sum = static_cast<uint32_t>(field[0] | (field[1] << 8)) + v.target_section;
            field[0] = static_cast<uint8_t>(sum);
            field[1] = static_cast<uint8_t>(sum >> 8);
            return RelocationResult::done;
        }
        default:
            break;
    }
    if (type >= kRelAmd64Rel32 && type <= kRelAmd64Rel32 + 5) {
        // REL32 is from the byte after the field; REL32_1 .. REL32_5 from 1 .. 5 bytes beyond that.
        const int extra = static_cast<int>(type - kRelAmd64Rel32);
        const int64_t addend = static_cast<int32_t>(get32(field));
        const int64_t result =
            addend + (static_cast<int64_t>(v.target_va) - (static_cast<int64_t>(v.site_va) + 4 + extra));
        if (!fits_signed32(result) && !v.truncate) return RelocationResult::overflow;
        put32(field, static_cast<uint32_t>(static_cast<uint64_t>(result)));
        return RelocationResult::done;
    }
    return RelocationResult::unsupported;
}

bool amd64_thunk(uint8_t* at, uint64_t thunk_va, uint64_t iat_va) {
    const int64_t disp = static_cast<int64_t>(iat_va) - (static_cast<int64_t>(thunk_va) + 6);
    if (!fits_signed32(disp)) return false;
    at[0] = 0xFF;
    at[1] = 0x25;
    put32(at + 2, static_cast<uint32_t>(static_cast<int32_t>(disp)));
    return true;
}

const Machine kAmd64 = {kMachineAmd64, "AMD64", amd64_name, amd64_width, amd64_apply, 6, amd64_thunk};

}  // namespace

const Machine* machine_for(uint16_t coff_machine) {
    if (coff_machine == kMachineAmd64) return &kAmd64;
    return nullptr;
}

std::string relocation_type_name(const Machine& machine, uint16_t type) {
    const char* name = machine.relocation_name(type);
    return name != nullptr ? std::string(name) : "relocation type " + std::to_string(type);
}

}  // namespace okayms
