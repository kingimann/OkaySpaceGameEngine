// The pure half of Signature.hpp: what WinVerifyTrust's answers mean, the policy, and the download wrapper. The codes
// are from Microsoft's WinVerifyTrust page and the WinTrust / certificate error code list. Our own code.
#include "okayinstall/win/Signature.hpp"

#include "okay/Core/StringUtil.hpp"
#include "okayinstall/LongPath.hpp"

namespace okayinstall::win {

const char* SignatureStateName(SignatureState s) {
    switch (s) {
    case SignatureState::Signed: return "signed";
    case SignatureState::Unsigned: return "unsigned";
    case SignatureState::Invalid: return "invalid";
    }
    return "invalid";
}

SignatureReport ClassifyTrust(std::int32_t status) {
    SignatureReport r;
    r.status = status;
    const std::uint32_t u = static_cast<std::uint32_t>(status);
    switch (u) {
    case 0x00000000u: r.state = SignatureState::Signed; r.reason = "signed, and Windows trusts the signature"; break;
    case 0x800B0100u:   // TRUST_E_NOSIGNATURE
        r.state = SignatureState::Unsigned; r.reason = "not signed"; break;
    case 0x800B0003u:   // TRUST_E_SUBJECT_FORM_UNKNOWN
        r.state = SignatureState::Unsigned; r.reason = "not a kind of file that carries a signature"; break;
    case 0x800B0001u:   // TRUST_E_PROVIDER_UNKNOWN
        r.state = SignatureState::Unsigned; r.reason = "no signature of a kind Windows knows"; break;
    case 0x80096010u:   // TRUST_E_BAD_DIGEST
        r.state = SignatureState::Invalid; r.reason = "the file was changed after it was signed"; break;
    case 0x800B0111u:   // TRUST_E_EXPLICIT_DISTRUST
        r.state = SignatureState::Invalid; r.reason = "the signer is distrusted on this computer"; break;
    case 0x800B0004u:   // TRUST_E_SUBJECT_NOT_TRUSTED
        r.state = SignatureState::Invalid; r.reason = "Windows does not trust this signature"; break;
    case 0x80092026u:   // CRYPT_E_SECURITY_SETTINGS
        r.state = SignatureState::Invalid; r.reason = "this computer's security settings do not allow this signature"; break;
    case 0x800B0101u:   // CERT_E_EXPIRED
        r.state = SignatureState::Invalid; r.reason = "the signing certificate had expired (and the signature has no time stamp)"; break;
    case 0x800B010Cu:   // CERT_E_REVOKED
        r.state = SignatureState::Invalid; r.reason = "the signing certificate was revoked"; break;
    case 0x800B0109u:   // CERT_E_UNTRUSTEDROOT
        r.state = SignatureState::Invalid; r.reason = "the certificate chain ends in a root this computer does not trust"; break;
    case 0x800B010Au:   // CERT_E_CHAINING
        r.state = SignatureState::Invalid; r.reason = "the certificate chain could not be built"; break;
    case 0x80096004u:   // TRUST_E_CERT_SIGNATURE
        r.state = SignatureState::Invalid; r.reason = "a certificate's own signature is wrong"; break;
    case 0x800B010Eu:   // CERT_E_REVOCATION_FAILURE
        r.state = SignatureState::Invalid; r.reason = "whether the certificate was revoked could not be checked (offline?)"; break;
    default: {
        static const char* hex = "0123456789ABCDEF";
        std::string code = "0x";
        for (int i = 7; i >= 0; --i) code += hex[(u >> (i * 4)) & 15];
        r.state = SignatureState::Invalid;
        r.reason = "the signature could not be checked (" + code + ")";
    }
    }
    return r;
}

bool SignatureAllowed(const SignatureReport& r, const SignaturePolicy& p, std::string& why) {
    switch (r.state) {
    case SignatureState::Signed: return true;
    case SignatureState::Unsigned:
        if (!p.requireSigned) return true;
        why = "the program is not signed, and this installer only accepts signed programs";
        return false;
    case SignatureState::Invalid:
        why = "the program's signature is not valid: " + r.reason;
        return false;
    }
    why = "unknown signature state";
    return false;
}

bool NeedsSignatureCheck(const fs::path& file) {
    const std::string ext = okay::str::LowerAscii(file.extension().u8string());
    return ext == ".exe" || ext == ".dll" || ext == ".msi" || ext == ".sys";
}

TransferFn WithSignatureCheck(TransferFn inner, SignatureChecker checker, SignaturePolicy policy,
                              std::function<void(const fs::path&, const SignatureReport&)> onReport) {
    return [inner = std::move(inner), checker = std::move(checker), policy,
            onReport = std::move(onReport)](const TransferRequest& q) -> TransferResult {
        TransferResult r = inner(q);
        if (r.status != TransferStatus::Ok) return r;
        // The queue names the destination by the file's real name or by its SHA-256 (staging); the URL's last part
        // says what kind of file it is when the destination does not.
        fs::path named = q.dest;
        if (!NeedsSignatureCheck(named)) {
            std::string u = q.url.substr(0, q.url.find_first_of("?#"));
            named = fs::u8path(u.substr(u.rfind('/') + 1));
        }
        if (!NeedsSignatureCheck(named)) return r;
        const SignatureReport rep = checker ? checker(q.dest) : SignatureReport{SignatureState::Invalid, 0, "no checker"};
        if (onReport) onReport(q.dest, rep);
        std::string why;
        if (!SignatureAllowed(rep, policy, why)) {
            std::error_code ec;
            fs::remove(SysPath(q.dest), ec);
            r.status = TransferStatus::Fatal;
            r.message = why;
        }
        return r;
    };
}

#if !defined(_WIN32)
SignatureReport CheckSignature(const fs::path&) {
    SignatureReport r;
    r.state = SignatureState::Invalid;
    r.reason = "signature checks are only available on Windows";
    return r;
}
#endif

}  // namespace okayinstall::win
