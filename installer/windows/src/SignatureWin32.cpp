// The Authenticode check (Signature.hpp), Windows only. Written from Microsoft's pages for WinVerifyTrust,
// WINTRUST_DATA (WTD_UI_NONE, WTD_REVOKE_WHOLECHAIN, WTD_CHOICE_FILE, WTD_STATEACTION_VERIFY then
// WTD_STATEACTION_CLOSE to free the state, WTD_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT), WINTRUST_FILE_INFO, the action
// WINTRUST_ACTION_GENERIC_VERIFY_V2, and the example "Verifying the Signature of a PE File" (INVALID_HANDLE_VALUE as the
// window: no interactive user). Nothing here changes a trust setting. Compiled with MinGW; run under Wine on an unsigned
// program by the probe; NOT run on Windows (unverified). Our own code.
#include "okayinstall/win/WinText.hpp"
#include "okayinstall/win/Signature.hpp"
#include "okayinstall/LongPath.hpp"

#include <softpub.h>
#include <wintrust.h>

namespace okayinstall::win {

SignatureReport CheckSignature(const fs::path& file) {
    const std::wstring path = SysPath(file).wstring();   // WinVerifyTrust opens the file itself: the long form (LongPath.hpp)
    WINTRUST_FILE_INFO fi;
    ZeroMemory(&fi, sizeof fi);
    fi.cbStruct = sizeof fi;
    fi.pcwszFilePath = path.c_str();
    WINTRUST_DATA wd;
    ZeroMemory(&wd, sizeof wd);
    wd.cbStruct = sizeof wd;
    wd.dwUIChoice = WTD_UI_NONE;
    wd.fdwRevocationChecks = WTD_REVOKE_WHOLECHAIN;
    wd.dwUnionChoice = WTD_CHOICE_FILE;
    wd.pFile = &fi;
    wd.dwStateAction = WTD_STATEACTION_VERIFY;
    wd.dwProvFlags = WTD_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const LONG status = WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &wd);
    wd.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &wd);
    return ClassifyTrust(static_cast<std::int32_t>(status));
}

}  // namespace okayinstall::win
