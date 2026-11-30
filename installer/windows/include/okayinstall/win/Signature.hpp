#pragma once
// Authenticode signature checks of downloaded programs, with Windows' own WinVerifyTrust (never our own parser).
//
// CheckSignature asks WinVerifyTrust with WINTRUST_ACTION_GENERIC_VERIFY_V2 for one file (WINTRUST_FILE_INFO), with no
// UI (WTD_UI_NONE), revocation checked for the whole chain (WTD_REVOKE_WHOLECHAIN), and closes the state data afterwards
// (WTD_STATEACTION_VERIFY then WTD_STATEACTION_CLOSE). Written from Microsoft's pages for WinVerifyTrust,
// WINTRUST_DATA, WINTRUST_FILE_INFO and the example "Verifying the Signature of a PE File", and the trust error codes.
//
// It only REPORTS: signed, unsigned or invalid. It never turns any check off, never changes trust settings, and nothing
// is ever installed as a driver (OkayInstaller installs no drivers). The policy (SignaturePolicy) decides what a
// download may do with each answer: an invalid signature is always refused (the file was changed or its certificate is
// revoked or distrusted); an unsigned file is refused only when the policy requires signatures (off until the owner's
// code-signing certificate exists, docs/engine/okayinstaller_plan.md section 9). Every download is also checked against
// its SHA-256 from the manifest; the signature is an extra check, not a replacement.
//
// ClassifyTrust and the download wrapper are pure and tested on Linux. CheckSignature is Windows only: compiled with
// MinGW, run under Wine on an unsigned program, NOT run on Windows (unverified; no signed file to check yet).
#include <cstdint>
#include <functional>
#include <string>

#include "okayinstall/Common.hpp"
#include "okayinstall/Download.hpp"

namespace okayinstall::win {

enum class SignatureState { Signed, Unsigned, Invalid };
const char* SignatureStateName(SignatureState s);   ///< "signed", "unsigned", "invalid"

struct SignatureReport {
    SignatureState state = SignatureState::Invalid;
    std::int32_t status = 0;     ///< WinVerifyTrust's answer (an HRESULT-like LONG)
    std::string reason;          ///< plain words
};

/// What a WinVerifyTrust answer means.
SignatureReport ClassifyTrust(std::int32_t status);

/// Windows: WinVerifyTrust on `file`. Elsewhere: Invalid, "not available".
SignatureReport CheckSignature(const fs::path& file);
using SignatureChecker = std::function<SignatureReport(const fs::path& file)>;

struct SignaturePolicy {
    bool requireSigned = false;  ///< refuse unsigned programs too (needs signed releases first)
};
/// May a program with this report be used? False with a reason.
bool SignatureAllowed(const SignatureReport& r, const SignaturePolicy& p, std::string& why);
/// True for the files whose signature is checked: .exe, .dll, .msi, .sys (by name, any case).
bool NeedsSignatureCheck(const fs::path& file);

/// A transfer that checks the signature of each program it finished downloading: a refused one is deleted and the
/// result is Fatal (trying again would fetch the same file). `onReport` (optional) hears every report.
TransferFn WithSignatureCheck(TransferFn inner, SignatureChecker checker, SignaturePolicy policy,
                              std::function<void(const fs::path&, const SignatureReport&)> onReport = {});

}  // namespace okayinstall::win
