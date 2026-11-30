// okay-winrun's own wintrust.dll: WinVerifyTrust for a file, answered only where the answer is certain without
// checking a signature. okay-winrun has no certificate store and no Authenticode verifier, so it never says a file is
// trusted:
//
//   - WTD_STATEACTION_CLOSE (2): ERROR_SUCCESS (there is no state to free).
//   - an action other than WINTRUST_ACTION_GENERIC_VERIFY_V2, or a choice other than WTD_CHOICE_FILE (1):
//     TRUST_E_PROVIDER_UNKNOWN (0x800B0001).
//   - a file that cannot be read: the Win32 error as an HRESULT (0x80070000 | code, e.g. 0x80070002 for a missing file).
//   - a file that is not a PE image: TRUST_E_SUBJECT_FORM_UNKNOWN (0x800B0003).
//   - a PE image with no certificate table (data directory 4 empty): TRUST_E_NOSIGNATURE (0x800B0100), which is what
//     Windows answers for an unsigned program.
//   - a PE image with a certificate table: TRUST_E_PROVIDER_UNKNOWN (the signature is there but cannot be checked here;
//     never "trusted", never "bad signature").
//
// Written from Microsoft's documentation of WinVerifyTrust, WINTRUST_DATA (x64: cbStruct 0, pPolicyCallbackData 8,
// pSIPClientData 16, dwUIChoice 24, fdwRevocationChecks 28, dwUnionChoice 32, the union pointer 40, dwStateAction 48,
// hWVTStateData 56, ...), WINTRUST_FILE_INFO (cbStruct 0, pcwszFilePath 8, hFile 16, pgKnownSubject 24), the action GUID
// WINTRUST_ACTION_GENERIC_VERIFY_V2 {00AAC56B-CD44-11D0-8CC2-00C04FC295EE}, the TRUST_E_* values, and "PE Format" (the
// optional header's data directories; the certificate table is entry 4). Our own code.
#include "files.hpp"
#include "handles.hpp"
#include "paths.hpp"
#include "winrun.hpp"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

#define WINAPI __attribute__((ms_abi))

namespace okaywinrun {
namespace {

constexpr int32_t kProviderUnknown = static_cast<int32_t>(0x800B0001u);
constexpr int32_t kSubjectFormUnknown = static_cast<int32_t>(0x800B0003u);
constexpr int32_t kNoSignature = static_cast<int32_t>(0x800B0100u);

const uint8_t kGenericVerifyV2[16] = {0x6B, 0xC5, 0xAA, 0x00, 0x44, 0xCD, 0xD0, 0x11,
                                      0x8C, 0xC2, 0x00, 0xC0, 0x4F, 0xC2, 0x95, 0xEE};

int32_t FromErrno(int e) {
    const uint32_t code = e == ENOENT ? 2 : e == ENOTDIR ? 3 : e == EACCES ? 5 : 31;  // ERROR_GEN_FAILURE otherwise
    return static_cast<int32_t>(0x80070000u | code);
}

// What the certificate table of the PE file on `fd` says: 1 present, 0 absent, -1 not a PE image.
int CertificateTable(int fd) {
    uint8_t dos[64];
    if (pread(fd, dos, sizeof dos, 0) != static_cast<ssize_t>(sizeof dos) || dos[0] != 'M' || dos[1] != 'Z') return -1;
    uint32_t peAt = 0;
    std::memcpy(&peAt, dos + 0x3C, 4);
    uint8_t hdr[24 + 240];
    const ssize_t n = pread(fd, hdr, sizeof hdr, peAt);
    if (n < 24 + 2 || std::memcmp(hdr, "PE\0\0", 4) != 0) return -1;
    uint16_t magic = 0;
    std::memcpy(&magic, hdr + 24, 2);
    // The data directories start at 96 (PE32) or 112 (PE32+) bytes into the optional header; entry 4, 8 bytes each.
    const size_t dirs = magic == 0x20B ? 112 : magic == 0x10B ? 96 : 0;
    if (!dirs) return -1;
    uint32_t count = 0;
    std::memcpy(&count, hdr + 24 + dirs - 4, 4);  // NumberOfRvaAndSizes
    const size_t at = 24 + dirs + 4 * 8;
    if (count <= 4 || n < static_cast<ssize_t>(at + 8)) return 0;
    uint32_t offset = 0, size = 0;
    std::memcpy(&offset, hdr + at, 4);
    std::memcpy(&size, hdr + at + 4, 4);
    return offset != 0 && size != 0 ? 1 : 0;
}

int32_t WINAPI WinVerifyTrust(void* /*window*/, const uint8_t* action, const uint8_t* data) {
    if (!action || !data) return kProviderUnknown;
    uint32_t stateAction = 0, choice = 0;
    std::memcpy(&stateAction, data + 48, 4);
    if (stateAction == 2) return 0;  // WTD_STATEACTION_CLOSE
    if (std::memcmp(action, kGenericVerifyV2, 16) != 0) return kProviderUnknown;
    std::memcpy(&choice, data + 32, 4);
    if (choice != 1) return kProviderUnknown;  // WTD_CHOICE_FILE only
    const uint8_t* file = nullptr;
    std::memcpy(&file, data + 40, 8);
    if (!file) return kProviderUnknown;
    const char16_t* name = nullptr;
    void* handle = nullptr;
    std::memcpy(&name, file + 8, 8);
    std::memcpy(&handle, file + 16, 8);
    int fd = -1;
    bool own = false;
    if (handle && handle != reinterpret_cast<void*>(static_cast<intptr_t>(-1))) fd = FdOfHandle(handle);
    if (fd < 0) {
        if (!name) return kProviderUnknown;
        fd = open(LinuxPathFromWide(name).c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) return FromErrno(errno);
        own = true;
    }
    const int table = CertificateTable(fd);
    if (own) close(fd);
    if (table < 0) return kSubjectFormUnknown;
    return table == 0 ? kNoSignature : kProviderUnknown;
}

const Export kTrustExports[] = {{"wintrust.dll", "WinVerifyTrust", reinterpret_cast<void*>(&WinVerifyTrust)}};
const RegisterExports<1> gTrustExports(kTrustExports);

}  // namespace
}  // namespace okaywinrun
