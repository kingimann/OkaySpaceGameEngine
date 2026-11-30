// The real registry (Registry.hpp), Windows only. Written from Microsoft's pages for RegOpenKeyExW, RegCreateKeyExW,
// RegQueryInfoKeyW, RegEnumValueW, RegEnumKeyExW, RegSetValueExW, RegDeleteValueW, RegDeleteKeyExW, RegCloseKey,
// "Registry Value Types" (REG_SZ and REG_EXPAND_SZ hold UTF-16 text with its terminating null, REG_DWORD and REG_QWORD
// little-endian numbers) and "Accessing an Alternate Registry View" (KEY_WOW64_64KEY: the 64-bit view, where the
// Uninstall key that Settings reads lives). Compiled with MinGW; run under Wine and okay-winrun by the probe; NOT run on
// Windows (unverified). Our own code.
#include "okayinstall/win/WinText.hpp"
#include "okayinstall/win/Registry.hpp"

#include <cstring>
#include <vector>

namespace okayinstall::win {

using detail::ErrorText;
using detail::Utf8;
using detail::Wide;

namespace {

HKEY RootOf(Hive h) { return h == Hive::LocalMachine ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER; }
constexpr REGSAM kView = KEY_WOW64_64KEY;

struct Key {
    HKEY h = nullptr;
    ~Key() { if (h) RegCloseKey(h); }
};

std::string Where(Hive hive, const std::string& path) { return std::string(HiveName(hive)) + "\\" + path; }

bool SetOne(HKEY k, const RegValue& v, std::string& err) {
    const std::wstring name = Wide(v.name);
    LONG rc = ERROR_SUCCESS;
    switch (v.type) {
    case RegType::String:
    case RegType::ExpandString: {
        const std::wstring w = Wide(v.text);
        rc = RegSetValueExW(k, name.c_str(), 0, v.type == RegType::String ? REG_SZ : REG_EXPAND_SZ,
                            reinterpret_cast<const BYTE*>(w.c_str()), DWORD((w.size() + 1) * sizeof(wchar_t)));
        break;
    }
    case RegType::Dword: {
        const DWORD d = DWORD(v.number);
        rc = RegSetValueExW(k, name.c_str(), 0, REG_DWORD, reinterpret_cast<const BYTE*>(&d), sizeof d);
        break;
    }
    case RegType::Qword: {
        const unsigned long long q = v.number;
        rc = RegSetValueExW(k, name.c_str(), 0, REG_QWORD, reinterpret_cast<const BYTE*>(&q), sizeof q);
        break;
    }
    case RegType::Binary:
        rc = RegSetValueExW(k, name.c_str(), 0, REG_BINARY, reinterpret_cast<const BYTE*>(v.text.data()), DWORD(v.text.size()));
        break;
    }
    if (rc != ERROR_SUCCESS) { err = "could not set the value \"" + v.name + "\": " + ErrorText(DWORD(rc)); return false; }
    return true;
}

class Win32Registry final : public Registry {
public:
    bool Read(Hive hive, const std::string& path, KeySnapshot& out, std::string& err) override {
        out = KeySnapshot();
        Key k;
        LONG rc = RegOpenKeyExW(RootOf(hive), Wide(path).c_str(), 0, KEY_READ | kView, &k.h);
        if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND) return true;
        if (rc != ERROR_SUCCESS) { err = "could not open " + Where(hive, path) + ": " + ErrorText(DWORD(rc)); return false; }
        out.exists = true;
        DWORD subKeys = 0, values = 0, maxName = 0, maxData = 0;
        rc = RegQueryInfoKeyW(k.h, nullptr, nullptr, nullptr, &subKeys, nullptr, nullptr, &values, &maxName, &maxData, nullptr, nullptr);
        if (rc != ERROR_SUCCESS) { err = "could not read " + Where(hive, path) + ": " + ErrorText(DWORD(rc)); return false; }
        if (subKeys) out.exact = false;
        std::vector<wchar_t> name(maxName + 2);
        std::vector<BYTE> data(maxData + 4);
        for (DWORD i = 0;; ++i) {
            DWORD nameLen = DWORD(name.size()), dataLen = DWORD(data.size()), type = 0;
            rc = RegEnumValueW(k.h, i, name.data(), &nameLen, nullptr, &type, data.data(), &dataLen);
            if (rc == ERROR_NO_MORE_ITEMS) break;
            if (rc == ERROR_MORE_DATA) {   // the key changed while we read it: grow and read this one again
                name.resize(name.size() * 2 + 64);
                data.resize(data.size() * 2 + 64);
                --i;
                continue;
            }
            if (rc != ERROR_SUCCESS) { err = "could not read " + Where(hive, path) + ": " + ErrorText(DWORD(rc)); return false; }
            RegValue v;
            v.name = Utf8(name.data(), nameLen);
            if (type == REG_SZ || type == REG_EXPAND_SZ) {
                std::size_t chars = dataLen / sizeof(wchar_t);
                const wchar_t* w = reinterpret_cast<const wchar_t*>(data.data());
                while (chars && w[chars - 1] == L'\0') --chars;   // the stored terminating null(s)
                v.type = type == REG_SZ ? RegType::String : RegType::ExpandString;
                v.text = Utf8(w, chars);
            } else if (type == REG_DWORD && dataLen == 4) {
                DWORD d = 0;
                memcpy(&d, data.data(), 4);
                v.type = RegType::Dword;
                v.number = d;
            } else if (type == REG_QWORD && dataLen == 8) {
                unsigned long long q = 0;
                memcpy(&q, data.data(), 8);
                v.type = RegType::Qword;
                v.number = q;
            } else if (type == REG_BINARY) {
                v.type = RegType::Binary;
                v.text.assign(reinterpret_cast<const char*>(data.data()), dataLen);
            } else {
                out.exact = false;   // a type we do not keep (REG_MULTI_SZ, ...): the key cannot be put back exactly
                continue;
            }
            out.values.push_back(std::move(v));
        }
        return true;
    }

    bool Write(Hive hive, const std::string& path, const RegValues& values, std::string& err) override {
        Key k;
        LONG rc = RegCreateKeyExW(RootOf(hive), Wide(path).c_str(), 0, nullptr, REG_OPTION_NON_VOLATILE,
                                  KEY_READ | KEY_WRITE | kView, nullptr, &k.h, nullptr);
        if (rc != ERROR_SUCCESS) { err = "could not create " + Where(hive, path) + ": " + ErrorText(DWORD(rc)); return false; }
        for (const RegValue& v : values)
            if (!SetOne(k.h, v, err)) return false;
        // Values that are not in the list go (collected first: deleting while enumerating shifts the indexes).
        std::vector<std::wstring> extra;
        std::vector<wchar_t> name(16384 + 1);
        for (DWORD i = 0;; ++i) {
            DWORD len = DWORD(name.size());
            rc = RegEnumValueW(k.h, i, name.data(), &len, nullptr, nullptr, nullptr, nullptr);
            if (rc != ERROR_SUCCESS) break;
            const std::string n = Utf8(name.data(), len);
            if (!FindValue(values, n)) extra.emplace_back(name.data(), len);
        }
        for (const std::wstring& n : extra) {
            rc = RegDeleteValueW(k.h, n.c_str());
            if (rc != ERROR_SUCCESS && rc != ERROR_FILE_NOT_FOUND) {
                err = "could not remove an old value of " + Where(hive, path) + ": " + ErrorText(DWORD(rc));
                return false;
            }
        }
        return true;
    }

    bool Delete(Hive hive, const std::string& path, std::string& err) override {
        {
            Key k;
            LONG rc = RegOpenKeyExW(RootOf(hive), Wide(path).c_str(), 0, KEY_READ | kView, &k.h);
            if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND) return true;
            if (rc != ERROR_SUCCESS) { err = "could not open " + Where(hive, path) + ": " + ErrorText(DWORD(rc)); return false; }
            DWORD subKeys = 0;
            RegQueryInfoKeyW(k.h, nullptr, nullptr, nullptr, &subKeys, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
            if (subKeys) { err = Where(hive, path) + " has subkeys; it is left alone"; return false; }
        }
        const LONG rc = RegDeleteKeyExW(RootOf(hive), Wide(path).c_str(), kView, 0);
        if (rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND) return true;
        err = "could not delete " + Where(hive, path) + ": " + ErrorText(DWORD(rc));
        return false;
    }

    bool SubKeys(Hive hive, const std::string& path, std::vector<std::string>& out, std::string& err) override {
        out.clear();
        Key k;
        LONG rc = RegOpenKeyExW(RootOf(hive), Wide(path).c_str(), 0, KEY_READ | kView, &k.h);
        if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND) return true;
        if (rc != ERROR_SUCCESS) { err = "could not open " + Where(hive, path) + ": " + ErrorText(DWORD(rc)); return false; }
        std::vector<wchar_t> name(256);   // key names are at most 255 characters
        for (DWORD i = 0;; ++i) {
            DWORD len = DWORD(name.size());
            rc = RegEnumKeyExW(k.h, i, name.data(), &len, nullptr, nullptr, nullptr, nullptr);
            if (rc == ERROR_NO_MORE_ITEMS) break;
            if (rc != ERROR_SUCCESS) { err = "could not list " + Where(hive, path) + ": " + ErrorText(DWORD(rc)); return false; }
            out.push_back(Utf8(name.data(), len));
        }
        return true;
    }
};

}  // namespace

std::unique_ptr<Registry> MakeHostRegistry() { return std::make_unique<Win32Registry>(); }

}  // namespace okayinstall::win
