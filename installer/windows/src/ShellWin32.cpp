// The real shell (Shortcuts.hpp), Windows only. Written from Microsoft's pages: "Shell Links", CoInitializeEx (S_FALSE
// and RPC_E_CHANGED_MODE), CoCreateInstance with CLSID_ShellLink, IShellLinkW (SetPath, SetArguments,
// SetWorkingDirectory, SetIconLocation, SetDescription, GetPath with SLGP_RAWPATH, GetArguments, GetWorkingDirectory,
// GetIconLocation, GetDescription), IPersistFile (Save, Load with STGM_READ), and SHGetKnownFolderPath with
// FOLDERID_Programs, FOLDERID_CommonPrograms, FOLDERID_Desktop and FOLDERID_PublicDesktop. Compiled with MinGW; run under
// Wine and okay-winrun by the probe; NOT run on Windows (unverified). Our own code.
// Long paths (stage 8): the .lnk file itself is saved and loaded through SysPath (IPersistFile opens it like any file);
// the target, working folder and icon written inside it are the ordinary form (StoredLinkSpec): the shell reads them back
// and opens them the ordinary way, so it is given nothing it may not understand.
#include "okayinstall/win/WinText.hpp"
#include "okayinstall/win/Shortcuts.hpp"
#include "okayinstall/LongPath.hpp"

#include <knownfolders.h>
#include <objbase.h>
#include <objidl.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <vector>

namespace okayinstall::win {

using detail::Utf8;
using detail::Wide;

namespace {

fs::path Known(REFKNOWNFOLDERID id) {
    PWSTR raw = nullptr;
    fs::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &raw)) && raw) out = fs::path(raw);
    if (raw) CoTaskMemFree(raw);
    return out;
}

std::string Hr(HRESULT hr) {
    static const char* d = "0123456789ABCDEF";
    std::string s = "0x";
    for (int i = 7; i >= 0; --i) s += d[(static_cast<unsigned long>(hr) >> (i * 4)) & 15];
    return s;
}

// COM for the current thread while it lives: CoUninitialize only when our CoInitializeEx succeeded (S_OK or S_FALSE).
struct ComScope {
    bool mine = false;
    bool ok = false;
    ComScope() {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        mine = SUCCEEDED(hr);
        ok = mine || hr == RPC_E_CHANGED_MODE;   // already initialised another way: still usable
    }
    ~ComScope() { if (mine) CoUninitialize(); }
};

template <typename T>
struct Ptr {
    T* p = nullptr;
    ~Ptr() { if (p) p->Release(); }
};

class ComShell final : public Shell {
public:
    bool WriteLink(const fs::path& link, const LinkSpec& spec, std::string& err) override {
        ComScope com;
        if (!com.ok) { err = "COM could not start"; return false; }
        Ptr<IShellLinkW> sl;
        HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, reinterpret_cast<void**>(&sl.p));
        if (FAILED(hr)) { err = "the Shell Link object could not be made (" + Hr(hr) + ")"; return false; }
        const LinkSpec stored = StoredLinkSpec(spec);
        const std::wstring args = Wide(stored.args), desc = Wide(stored.description);
        if (FAILED(hr = sl.p->SetPath(stored.target.c_str())) || FAILED(hr = sl.p->SetArguments(args.c_str())) ||
            FAILED(hr = sl.p->SetWorkingDirectory(stored.workDir.c_str())) ||
            (!stored.icon.empty() && FAILED(hr = sl.p->SetIconLocation(stored.icon.c_str(), stored.iconIndex))) ||
            FAILED(hr = sl.p->SetDescription(desc.c_str()))) {
            err = "the shortcut's fields could not be set (" + Hr(hr) + ")";
            return false;
        }
        Ptr<IPersistFile> pf;
        if (FAILED(hr = sl.p->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&pf.p)))) {
            err = "the Shell Link object cannot be saved (" + Hr(hr) + ")";
            return false;
        }
        if (FAILED(hr = pf.p->Save(SysPath(link).c_str(), TRUE))) {
            err = "the shortcut " + PathText(link) + " could not be saved (" + Hr(hr) + ")";
            return false;
        }
        return true;
    }

    bool ReadLink(const fs::path& link, LinkSpec& out, std::string& err) override {
        out = LinkSpec();
        ComScope com;
        if (!com.ok) { err = "COM could not start"; return false; }
        Ptr<IShellLinkW> sl;
        HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, reinterpret_cast<void**>(&sl.p));
        if (FAILED(hr)) { err = "the Shell Link object could not be made (" + Hr(hr) + ")"; return false; }
        Ptr<IPersistFile> pf;
        if (FAILED(hr = sl.p->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&pf.p))) ||
            FAILED(hr = pf.p->Load(SysPath(link).c_str(), STGM_READ))) {
            err = "the shortcut " + PathText(link) + " could not be read (" + Hr(hr) + ")";
            return false;
        }
        std::vector<wchar_t> buf(32768);
        const int n = int(buf.size());
        buf[0] = 0;
        if (SUCCEEDED(sl.p->GetPath(buf.data(), n, nullptr, SLGP_RAWPATH))) out.target = fs::path(buf.data());
        buf[0] = 0;
        if (SUCCEEDED(sl.p->GetArguments(buf.data(), n))) out.args = Utf8(std::wstring(buf.data()));
        buf[0] = 0;
        if (SUCCEEDED(sl.p->GetWorkingDirectory(buf.data(), n))) out.workDir = fs::path(buf.data());
        buf[0] = 0;
        int index = 0;
        if (SUCCEEDED(sl.p->GetIconLocation(buf.data(), n, &index))) { out.icon = fs::path(buf.data()); out.iconIndex = index; }
        buf[0] = 0;
        if (SUCCEEDED(sl.p->GetDescription(buf.data(), n))) out.description = Utf8(std::wstring(buf.data()));
        return true;
    }
};

}  // namespace

ShellFolders HostShellFolders() {
    ShellFolders f;
    f.userPrograms = Known(FOLDERID_Programs);
    f.commonPrograms = Known(FOLDERID_CommonPrograms);
    f.userDesktop = Known(FOLDERID_Desktop);
    f.publicDesktop = Known(FOLDERID_PublicDesktop);
    return f;
}

std::unique_ptr<Shell> MakeHostShell() { return std::make_unique<ComShell>(); }

}  // namespace okayinstall::win
