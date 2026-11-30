#pragma once
// OkayInstaller's Windows backend (docs/engine/okayinstaller_plan.md, stage 2): the registry, behind an interface.
//
// Everything stage 2 writes to the registry goes through `Registry`: the real one (RegistryWin32.cpp, Windows only,
// written from Microsoft's pages for RegCreateKeyExW, RegOpenKeyExW, RegSetValueExW, RegQueryValueExW, RegEnumValueW,
// RegEnumKeyExW, RegDeleteValueW, RegDeleteKeyExW and "Registry Value Types", and "Accessing an Alternate Registry View"
// for KEY_WOW64_64KEY) and an in-memory one (FakeRegistry) for the Linux tests. A key is named by its hive and a path
// with backslashes ("Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\X"); text is UTF-8 here and UTF-16 in the
// real registry. Key names compare without case, as the registry does.
//
// Only the value types the installer writes or must keep are handled: REG_SZ, REG_EXPAND_SZ, REG_DWORD, REG_QWORD and
// REG_BINARY. A key holding any other type, or subkeys, is reported as "cannot be kept exactly", and nothing that
// would need to put it back is done to it. The real backend is compiled with MinGW but NOT run on Windows (unverified).
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace okayinstall::win {

enum class Hive { CurrentUser, LocalMachine };   ///< HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE (64-bit view)
const char* HiveName(Hive h);                    ///< "HKCU", "HKLM"
bool ParseHive(const std::string& text, Hive& out);

enum class RegType { String, ExpandString, Dword, Qword, Binary };
const char* RegTypeName(RegType t);              ///< "sz", "expand_sz", "dword", "qword", "binary"

struct RegValue {
    std::string name;            ///< "" is the key's default value
    RegType type = RegType::String;
    std::string text;            ///< String / ExpandString: UTF-8. Binary: the raw bytes
    std::uint64_t number = 0;    ///< Dword (low 32 bits) / Qword
    bool operator==(const RegValue& o) const {
        return LowerName() == o.LowerName() && type == o.type && text == o.text && number == o.number;
    }
    std::string LowerName() const;
};
using RegValues = std::vector<RegValue>;

RegValue Sz(std::string name, std::string text);
RegValue Dword(std::string name, std::uint32_t v);
/// The value named `name` (any case), or null.
const RegValue* FindValue(const RegValues& values, const std::string& name);
/// The same values, whatever their order and the case of their names.
bool SameValues(const RegValues& a, const RegValues& b);

/// What a key looks like now: whether it exists, its values, and whether it can be put back exactly from them.
struct KeySnapshot {
    bool exists = false;
    RegValues values;
    bool exact = true;           ///< false: it has subkeys or values of another type (see the top of the file)
};
/// Snapshots as JSON text, for a transaction step's arguments (Transaction.hpp keeps them in the journal on the disk).
std::string SnapshotToJson(const KeySnapshot& s);
bool SnapshotFromJson(const std::string& text, KeySnapshot& out, std::string& err);

class Registry {
public:
    virtual ~Registry() = default;
    /// Read a key. A key that does not exist is not an error (exists = false). False with a reason when it cannot be read.
    virtual bool Read(Hive hive, const std::string& path, KeySnapshot& out, std::string& err) = 0;
    /// Make the key hold exactly `values`: create it (and its parents) when missing, set every value, delete values
    /// not in the list. Safe to run again.
    virtual bool Write(Hive hive, const std::string& path, const RegValues& values, std::string& err) = 0;
    /// Delete a key that has no subkeys. A key that is not there is success. Refuses a key with subkeys.
    virtual bool Delete(Hive hive, const std::string& path, std::string& err) = 0;
    /// The names of the subkeys of a key (none when it does not exist).
    virtual bool SubKeys(Hive hive, const std::string& path, std::vector<std::string>& out, std::string& err) = 0;
};

/// Put a key back to a snapshot: delete it when it did not exist, write its values when it did. Refuses a snapshot that
/// is not exact.
bool Restore(Registry& reg, Hive hive, const std::string& path, const KeySnapshot& before, std::string& err);

/// An in-memory registry for tests. `failWrites` makes every change fail (to test roll-backs).
class FakeRegistry final : public Registry {
public:
    bool Read(Hive hive, const std::string& path, KeySnapshot& out, std::string& err) override;
    bool Write(Hive hive, const std::string& path, const RegValues& values, std::string& err) override;
    bool Delete(Hive hive, const std::string& path, std::string& err) override;
    bool SubKeys(Hive hive, const std::string& path, std::vector<std::string>& out, std::string& err) override;
    /// Test helper: give a key a subkey or an unsupported value, so it is no longer "exact".
    void MarkInexact(Hive hive, const std::string& path);
    bool failWrites = false;
    std::size_t KeyCount() const { return keys_.size(); }

private:
    struct Key { std::string name; RegValues values; bool inexact = false; };
    std::map<std::string, Key> keys_;   // by "<hive>\\<lower-case path>"
};

/// The registry of this machine (Windows), or null elsewhere.
std::unique_ptr<Registry> MakeHostRegistry();

}  // namespace okayinstall::win
