// OkayInstaller stage 5: our providers (Providers.hpp). Detection only. Sources are named per provider in the header;
// nothing was copied from any other tool (vswhere's own code, CMake's Visual Studio finder, or any SDK manager).
#include "okayinstall/sdk/Providers.hpp"

#include <algorithm>

#include "XboxVswhereJson.hpp"   // okay::xbox::ParseVswhereJson (reused)
#include "okayinstall/sdk/MobileSeam.hpp"
#include "okayinstall/win/Registry.hpp"

namespace okayinstall::sdk {

namespace {

using okay::xbox::FsView;

bool Has(const std::vector<std::string>& list, const std::string& s) {
    for (const std::string& x : list)
        if (FsView::EqualNoCase(x, s)) return true;
    return false;
}

std::string Parent(const std::string& p) {
    const std::size_t cut = p.find_last_of('/');
    return cut == std::string::npos ? std::string() : p.substr(0, cut);
}

bool FileThere(const SystemView& v, const std::string& p) { return v.fileExists ? v.fileExists(p) : v.fs.Exists(p); }

/// %NAME% -> its value from the view's environment (REG_EXPAND_SZ values such as "%ProgramFiles(x86)%\Windows Kits\10\").
std::string Expand(const SystemView& v, const std::string& s) {
    std::string out;
    std::size_t i = 0;
    while (i < s.size()) {
        if (s[i] == '%') {
            const std::size_t e = s.find('%', i + 1);
            if (e != std::string::npos) {
                const std::string name = s.substr(i + 1, e - i - 1);
                bool done = false;
                for (const auto& kv : v.env)
                    if (FsView::EqualNoCase(kv.first, name)) { out += kv.second; done = true; break; }
                if (!done) out += s.substr(i, e - i + 1);
                i = e + 1;
                continue;
            }
        }
        out += s[i++];
    }
    return out;
}

std::string EnvOf(const SystemView& v, const std::string& name) {
    for (const auto& kv : v.env)
        if (FsView::EqualNoCase(kv.first, name)) return kv.second;
    return "";
}

void AddUnique(std::vector<std::string>& list, const std::string& s) {
    if (!s.empty() && !Has(list, s)) list.push_back(s);
}

Sdk Base(const std::string& id, const std::string& name) {
    Sdk s;
    s.id = id;
    s.name = name;
    const Pages p = PagesOf(id);
    s.getUrl = p.get ? p.get : "";
    s.licenceUrl = p.licence ? p.licence : "";
    return s;
}

State AgainstMinimum(const std::string& family, const std::string& version) {
    const std::string min = MinimumOf(family);
    if (min.empty()) return State::Found;
    return CompareVersions(version, min) < 0 ? State::TooOld : State::Found;
}

// ---------------------------------------------------------------------------------------------------------------------
class WindowsSdkProvider final : public Provider {
public:
    explicit WindowsSdkProvider(const SystemView& v) : v_(v) {}
    std::vector<Sdk> Detect() const override {
        static const char* kKeys[] = {"SOFTWARE\\Microsoft\\Windows Kits\\Installed Roots",
                                      "SOFTWARE\\WOW6432Node\\Microsoft\\Windows Kits\\Installed Roots"};
        std::vector<std::string> roots, regVersions;
        std::string problem;
        if (v_.registry) {
            for (const char* key : kKeys) {
                win::KeySnapshot snap;
                std::string err;
                if (!v_.registry->Read(win::Hive::LocalMachine, key, snap, err)) { problem = err; continue; }
                if (!snap.exists) continue;
                if (const win::RegValue* kv = win::FindValue(snap.values, "KitsRoot10")) {
                    if ((kv->type == win::RegType::String || kv->type == win::RegType::ExpandString) && !kv->text.empty())
                        AddUnique(roots, CleanPath(Expand(v_, kv->text)));
                }
                std::vector<std::string> subs;
                if (v_.registry->SubKeys(win::Hive::LocalMachine, key, subs, err))
                    for (const std::string& s : subs) AddUnique(regVersions, s);
            }
        }
        const std::string fallback = v_.programFilesX86 + "/Windows Kits/10";
        if (v_.fs.list && !v_.fs.list(fallback + "/Include").empty()) AddUnique(roots, fallback);

        // Every version a root has a folder for, and every version the registry lists.
        std::vector<std::string> versions = regVersions;
        for (const std::string& r : roots)
            for (const std::string& n : v_.fs.list ? v_.fs.list(r + "/Include") : std::vector<std::string>()) AddUnique(versions, n);

        std::vector<Sdk> out;
        for (const std::string& ver : versions) {
            const std::vector<long> parts = okay::xbox::ParseDottedVersion(ver);
            if (parts.size() < 3 || parts[0] != 10) continue;   // not an SDK version folder ("wdf", a broken name)
            std::string root;
            for (const std::string& r : roots)
                if (v_.fs.Exists(r + "/Include/" + ver)) { root = r; break; }
            Sdk s = Base("windows-sdk", "Windows SDK");
            s.version = ver;
            if (root.empty()) {
                s.state = State::Incompatible;
                s.path = roots.empty() ? std::string() : roots[0];
                s.note = "Windows SDK " + ver + " is listed in the registry, but its folder is not there (a broken or half-removed "
                         "install). Repair it in Settings > Apps, or install the SDK again from Microsoft.";
                out.push_back(s);
                continue;
            }
            s.path = root;
            const bool headers = v_.fs.Exists(root + "/Include/" + ver + "/um/windows.h");
            const bool libs = v_.fs.Exists(root + "/Lib/" + ver + "/um/x64/kernel32.lib");
            if (!headers || !libs) {
                s.state = State::Incompatible;
                s.note = "Windows SDK " + ver + " is incomplete: its " + std::string(!headers ? "headers (um/windows.h)" : "") +
                         (!headers && !libs ? " and " : "") + (!libs ? "64-bit libraries (um/x64/kernel32.lib)" : "") +
                         " are missing. Run its installer again, or install a newer SDK from Microsoft.";
            } else {
                s.state = AgainstMinimum("windows-sdk", ver);
                if (s.state == State::TooOld)
                    s.note = "Windows SDK " + ver + " is older than " + MinimumOf("windows-sdk") + ", the oldest OkaySpace asks for. "
                             "Install a newer Windows SDK from Microsoft (the old one can stay).";
            }
            out.push_back(s);
        }
        if (out.empty()) {
            Sdk s = Base("windows-sdk", "Windows SDK");
            s.state = State::Missing;
            s.note = "No Windows SDK was found (the registry's Installed Roots and " + fallback +
                     "). Install it from Microsoft, or tick a Windows SDK in the Visual Studio Installer.";
            if (!problem.empty()) s.note += " (The registry could not be read: " + problem + ".)";
            out.push_back(s);
        }
        return out;
    }

private:
    const SystemView& v_;
};

// ---------------------------------------------------------------------------------------------------------------------
class MsvcProvider final : public Provider {
public:
    explicit MsvcProvider(const SystemView& v) : v_(v) {}
    std::vector<Sdk> Detect() const override {
        std::vector<Sdk> out;
        const char* name = "Visual Studio C++ build tools (MSVC)";
        if (!v_.vswhereFound || v_.vsInstalls.empty()) {
            Sdk s = Base("msvc", name);
            s.state = State::Missing;
            if (!v_.vswhereFound)
                s.note = "No Visual Studio or Build Tools 2017 or newer was found (vswhere.exe is not there). Install the Build Tools "
                         "for Visual Studio with \"Desktop development with C++\".";
            else if (!v_.vswhereProblem.empty())
                s.note = "Visual Studio Installer did not give a usable answer (" + v_.vswhereProblem + "). Open Visual Studio "
                         "Installer once, then check again.";
            else
                s.note = "Visual Studio Installer is here, but no Visual Studio or Build Tools is installed. Install the Build Tools "
                         "with \"Desktop development with C++\".";
            out.push_back(s);
            return out;
        }
        for (const okay::xbox::VsInstall& in : v_.vsInstalls) {
            const std::string p = CleanPath(in.path);
            const std::string label = in.displayName.empty() ? "Visual Studio" : in.displayName;
            Sdk s = Base("msvc", name);
            s.path = p;
            std::string best;
            for (const std::string& n : v_.fs.list ? v_.fs.list(p + "/VC/Tools/MSVC") : std::vector<std::string>()) {
                if (okay::xbox::ParseDottedVersion(n).empty()) continue;
                if (!v_.fs.Exists(p + "/VC/Tools/MSVC/" + n + "/bin/Hostx64/x64/cl.exe")) continue;   // a folder without the compiler
                if (best.empty() || CompareVersions(n, best) > 0) best = n;
            }
            if (best.empty()) {
                s.state = State::Incompatible;
                s.note = label + " is installed without the 64-bit C++ compiler. Open Visual Studio Installer > Modify and tick "
                         "\"Desktop development with C++\".";
            } else {
                s.version = best;
                s.state = AgainstMinimum("msvc", best);
                s.note = s.state == State::TooOld
                             ? "MSVC " + best + " (" + label + ") is older than " + MinimumOf("msvc") +
                                   " (Visual Studio 2022). Install Visual Studio 2022 or newer, or its Build Tools."
                             : label + (in.version.empty() ? "" : " " + in.version) + ", MSVC " + best + ".";
            }
            out.push_back(s);
        }
        return out;
    }

private:
    const SystemView& v_;
};

// ---------------------------------------------------------------------------------------------------------------------
class MingwProvider final : public Provider {
public:
    explicit MingwProvider(const SystemView& v) : v_(v) {}
    std::vector<Sdk> Detect() const override {
        static const char* kExes[] = {"x86_64-w64-mingw32-g++.exe", "g++.exe", "x86_64-w64-mingw32-g++"};
        std::vector<Sdk> out;
        std::vector<std::string> seen;
        std::size_t s = 0;
        const std::string& path = v_.pathEnv;
        while (s <= path.size()) {
            std::size_t e = path.find(v_.pathSep, s);
            if (e == std::string::npos) e = path.size();
            const std::string dir = CleanPath(path.substr(s, e - s));
            s = e + 1;
            if (dir.empty() || Has(seen, dir)) continue;
            seen.push_back(dir);
            std::string exe;
            for (const char* x : kExes)
                if (FileThere(v_, dir + "/" + x)) { exe = x; break; }
            if (exe.empty()) continue;
            out.push_back(Check(dir, exe));
        }
        if (out.empty()) {
            Sdk m = Base("mingw-w64", "MinGW-w64 GCC");
            m.state = State::Missing;
            m.note = "No MinGW-w64 g++ was found on PATH. Install a 64-bit MinGW-w64 GCC and add its bin folder to PATH.";
            out.push_back(m);
        }
        return out;
    }

private:
    Sdk Check(const std::string& dir, const std::string& exe) const {
        Sdk s = Base("mingw-w64", "MinGW-w64 GCC");
        s.path = dir;
        const std::string prefix = Parent(dir);
        const std::string gcc = prefix + "/lib/gcc";
        const std::vector<std::string> triples = v_.fs.list ? v_.fs.list(gcc) : std::vector<std::string>();
        std::string triple64;
        for (const std::string& t : triples)
            if (FsView::EqualNoCase(t, "x86_64-w64-mingw32")) triple64 = t;
        if (!triple64.empty()) {
            std::string best;
            for (const std::string& n : v_.fs.list(gcc + "/" + triple64)) {
                const std::string lv = LeadingVersion(n);
                if (!lv.empty() && (best.empty() || CompareVersions(lv, best) > 0)) best = lv;
            }
            if (best.empty()) {
                s.state = State::Incompatible;
                s.note = exe + " in " + dir + " has no readable GCC version under lib/gcc/" + triple64 + " (a damaged or unusual install).";
                return s;
            }
            s.version = best;
            s.state = AgainstMinimum("mingw-w64", best);
            s.note = s.state == State::TooOld
                         ? "MinGW-w64 GCC " + best + " in " + dir + " is older than GCC " + MinimumOf("mingw-w64") +
                               ", which the release is built with. Install a newer MinGW-w64 GCC."
                         : "MinGW-w64 GCC " + best + " (64-bit). The release uses the \"win32\" thread model; this check does not "
                               "tell which one this copy uses.";
            return s;
        }
        s.state = State::Incompatible;
        if (Has(triples, "i686-w64-mingw32"))
            s.note = exe + " in " + dir + " builds only 32-bit programs (i686). OkaySpace is 64-bit: install the x86_64 MinGW-w64 GCC.";
        else if (!triples.empty())
            s.note = exe + " in " + dir + " is not a MinGW-w64 compiler for 64-bit Windows (it builds for " + triples[0] + ").";
        else
            s.note = exe + " in " + dir + " does not look like MinGW-w64 GCC (no lib/gcc folder next to it).";
        return s;
    }

    const SystemView& v_;
};

// ---------------------------------------------------------------------------------------------------------------------
class GdkProvider final : public Provider {   // detected / not detected ONLY (CLAUDE.md rule 24d)
public:
    explicit GdkProvider(const SystemView& v) : v_(v) {}
    std::vector<Sdk> Detect() const override {
        std::vector<std::string> roots;
        AddUnique(roots, CleanPath(EnvOf(v_, "GameDK")));
        AddUnique(roots, v_.programFilesX86 + "/Microsoft GDK");
        std::vector<Sdk> out;
        for (const std::string& r : roots) {
            for (const std::string& n : v_.fs.list ? v_.fs.list(r) : std::vector<std::string>()) {
                if (okay::xbox::ParseDottedVersionLoose(n).size() != 1) continue;   // editions are folders named by a number, e.g. 241000
                if (!v_.fs.Exists(r + "/" + n + "/GRDK")) continue;
                Sdk s = Base("gdk", "Microsoft GDK");
                s.state = State::Found;
                s.version = n;
                s.path = r + "/" + n;
                s.note = "Detected only. OkaySpace does not use the Microsoft GDK; using it needs the owner's approval.";
                out.push_back(s);
            }
        }
        if (out.empty()) {
            Sdk s = Base("gdk", "Microsoft GDK");
            s.state = State::Missing;
            s.note = "Not detected. Nothing to do: OkaySpace's Xbox export uses the Windows SDK (UWP), not the GDK.";
            out.push_back(s);
        }
        return out;
    }

private:
    const SystemView& v_;
};

// ---------------------------------------------------------------------------------------------------------------------
class EmscriptenProvider final : public Provider {
public:
    explicit EmscriptenProvider(const SystemView& v) : v_(v) {}
    std::vector<Sdk> Detect() const override {
        std::vector<Sdk> out;
        std::vector<std::string> dirs;
        const std::string emsdk = CleanPath(EnvOf(v_, "EMSDK"));
        if (!emsdk.empty()) {
            const std::string up = emsdk + "/upstream/emscripten";
            if (HasEmcc(up)) dirs.push_back(up);
            else {
                Sdk s = Base("emscripten", "Emscripten SDK");
                s.state = State::Incompatible;
                s.path = emsdk;
                s.note = "EMSDK points to " + emsdk + ", but emcc is not in its upstream/emscripten folder. Run \"emsdk install latest\" "
                         "and \"emsdk activate latest\" there.";
                out.push_back(s);
            }
        }
        std::size_t s = 0;
        while (s <= v_.pathEnv.size()) {
            std::size_t e = v_.pathEnv.find(v_.pathSep, s);
            if (e == std::string::npos) e = v_.pathEnv.size();
            const std::string d = CleanPath(v_.pathEnv.substr(s, e - s));
            s = e + 1;
            if (!d.empty() && HasEmcc(d)) AddUnique(dirs, d);
        }
        for (const std::string& d : dirs) {
            Sdk f = Base("emscripten", "Emscripten SDK");
            f.state = State::Found;
            f.path = d;
            f.version = v_.readFile ? LeadingVersion(v_.readFile(d + "/emscripten-version.txt")) : std::string();
            f.note = f.version.empty() ? "Found; its version could not be read (no emscripten-version.txt)." : "";
            out.push_back(f);
        }
        if (out.empty()) {
            Sdk m = Base("emscripten", "Emscripten SDK");
            m.state = State::Missing;
            m.note = "Emscripten was not found (no EMSDK and no emcc on PATH). Install the Emscripten SDK, then run its emsdk_env "
                     "script so build-web.sh finds it.";
            out.push_back(m);
        }
        return out;
    }

private:
    bool HasEmcc(const std::string& d) const { return FileThere(v_, d + "/emcc.bat") || FileThere(v_, d + "/emcc"); }
    const SystemView& v_;
};

// ---------------------------------------------------------------------------------------------------------------------
class AndroidSeamProvider final : public Provider {
public:
    explicit AndroidSeamProvider(const SystemView& v) : v_(v) {}
    std::vector<Sdk> Detect() const override {
        const std::string p = SdksJsonPath(v_.userData);
        const bool present = !v_.userData.empty() && FileThere(v_, p);
        const std::string text = present && v_.readFile ? v_.readFile(p) : std::string();
        return SeamSdks(ReadSdksJson(text, present));
    }

private:
    const SystemView& v_;
};

}  // namespace

std::string CleanPath(const std::string& in) {
    std::string p = in;
    while (!p.empty() && (p.front() == ' ' || p.front() == '"' || p.front() == '\t')) p.erase(p.begin());
    while (!p.empty() && (p.back() == ' ' || p.back() == '"' || p.back() == '\t' || p.back() == '\r' || p.back() == '\n')) p.pop_back();
    for (char& c : p) if (c == '\\') c = '/';
    while (p.size() > 1 && p.back() == '/' && !(p.size() == 3 && p[1] == ':')) p.pop_back();
    return p;
}

void SetVswhereJson(SystemView& v, const std::string& text) {
    v.vsInstalls.clear();
    v.vswhereProblem.clear();
    if (!okay::xbox::ParseVswhereJson(text, v.vsInstalls)) {
        v.vsInstalls.clear();
        v.vswhereProblem = "its answer could not be read";
    }
}

Pages PagesOf(const std::string& family) {
    // From memory; this machine cannot reach these hosts, so the addresses are UNVERIFIED (docs/engine/okayinstaller_app.md).
    if (family == "windows-sdk")   // Microsoft shows the SDK's licence on this page and in its installer
        return {"https://developer.microsoft.com/windows/downloads/windows-sdk/",
                "https://developer.microsoft.com/windows/downloads/windows-sdk/"};
    if (family == "msvc")
        return {"https://visualstudio.microsoft.com/visual-cpp-build-tools/", "https://visualstudio.microsoft.com/license-terms/"};
    if (family == "mingw-w64") return {"https://www.mingw-w64.org/downloads/", "https://www.mingw-w64.org/"};
    // Each vendor's own site, never a code host (CLAUDE.md rule 19b: nothing we ship sends the person to GitHub).
    if (family == "gdk")   // Microsoft Learn's GDK pages; the GDK's licence is shown by its installer
        return {"https://learn.microsoft.com/gaming/gdk/", "https://learn.microsoft.com/gaming/gdk/"};
    if (family == "emscripten")
        return {"https://emscripten.org/docs/getting_started/downloads.html",
                "https://emscripten.org/docs/introducing_emscripten/emscripten_license.html"};
    return {nullptr, nullptr};   // Android: the pages come from sdks.json (the Android tools'), never from us
}

std::unique_ptr<Provider> MakeWindowsSdkProvider(const SystemView& v) { return std::unique_ptr<Provider>(new WindowsSdkProvider(v)); }
std::unique_ptr<Provider> MakeMsvcProvider(const SystemView& v) { return std::unique_ptr<Provider>(new MsvcProvider(v)); }
std::unique_ptr<Provider> MakeMingwProvider(const SystemView& v) { return std::unique_ptr<Provider>(new MingwProvider(v)); }
std::unique_ptr<Provider> MakeGdkProvider(const SystemView& v) { return std::unique_ptr<Provider>(new GdkProvider(v)); }
std::unique_ptr<Provider> MakeEmscriptenProvider(const SystemView& v) { return std::unique_ptr<Provider>(new EmscriptenProvider(v)); }
std::unique_ptr<Provider> MakeAndroidSeamProvider(const SystemView& v) { return std::unique_ptr<Provider>(new AndroidSeamProvider(v)); }

ProviderRegistry MakeStandardRegistry(const SystemView& v) {
    ProviderRegistry r;
    const char* cpp = "building C++ code (the engine from source, native plug-ins). Exporting a Windows game needs nothing extra.";
    r.Add("msvc", "Visual Studio C++ build tools (MSVC)", MakeMsvcProvider(v),
          {{kWindows, false, cpp}, {kXbox, true, "compiling the Xbox (UWP) build; the editor's Xbox page also checks its UWP parts"}});
    r.Add("windows-sdk", "Windows SDK", MakeWindowsSdkProvider(v),
          {{kWindows, false, "building C++ code with Visual Studio. Exporting a Windows game needs nothing extra."},
           {kXbox, true, "the Xbox (UWP) build: headers, libraries and SignTool"}});
    r.Add("mingw-w64", "MinGW-w64 GCC", MakeMingwProvider(v),
          {{kWindows, false, "building OkaySpace from source the way the release is built"}});
    r.Add("emscripten", "Emscripten SDK", MakeEmscriptenProvider(v),
          {{kWeb, true, "turning an exported game into a web page (build-web.sh)"}});
    r.Add("gdk", "Microsoft GDK", MakeGdkProvider(v),
          {{kXbox, false, "only shown: OkaySpace's Xbox export does not use the GDK"}});
    r.Add("android", "Android SDK and NDK", MakeAndroidSeamProvider(v),
          {{kAndroid, true, "Android builds; the Android tools install and manage them"}});
    return r;
}

}  // namespace okayinstall::sdk
