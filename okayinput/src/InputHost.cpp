// The input core's seams and their built-in defaults (okay/Input/InputHost.hpp). Our own code.
#include "okay/Input/InputHost.hpp"
#include "okay/Core/NumberParse.hpp"
#include "okay/Input/ActionSet.hpp"   // GText
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <system_error>
#include <unordered_map>

namespace okay::okayinput {
namespace {

// A tiny lock for the in-memory store (the Windows build has no <mutex>, CLAUDE.md rule 21a).
class Spin {
public:
    void lock() { while (m_flag.test_and_set(std::memory_order_acquire)) {} }
    void unlock() { m_flag.clear(std::memory_order_release); }
private:
    std::atomic_flag m_flag = ATOMIC_FLAG_INIT;
};
struct Hold {
    explicit Hold(Spin& s) : m_s(s) { m_s.lock(); }
    ~Hold() { m_s.unlock(); }
    Spin& m_s;
};

/// Settings kept in memory only, for a program that gives no storage of its own.
class MemoryStorage final : public Storage {
public:
    bool Has(const std::string& key) override { Hold h(m_lock); return m_values.count(key) != 0; }
    std::string GetString(const std::string& key) override {
        Hold h(m_lock);
        auto it = m_values.find(key);
        return it == m_values.end() ? std::string() : it->second;
    }
    void SetString(const std::string& key, const std::string& value) override { Hold h(m_lock); m_values[key] = value; }
    float GetFloat(const std::string& key) override {
        const std::string t = GetString(key);
        float v = 0.0f;   // strtof by our own code (okay/Core/NumberParse.hpp): the same number on every platform
        numparse::ReadFloat(t, v);
        return v;
    }
    void SetFloat(const std::string& key, float value) override {
        SetString(key, GText(value, 9));   // nan and inf spelled the same on every platform
    }
    bool GetBool(const std::string& key) override {
        const std::string t = GetString(key);
        return t == "1" || t == "true";
    }
    void SetBool(const std::string& key, bool value) override { SetString(key, value ? "1" : "0"); }
    void Delete(const std::string& key) override { Hold h(m_lock); m_values.erase(key); }
    std::string UserConfigFile(const std::string&) override { return std::string(); }   // no per-user folder known
    bool EnsureDir(const std::string& dir) override {
        if (dir.empty()) return false;
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::u8path(dir), ec);
        return std::filesystem::is_directory(std::filesystem::u8path(dir), ec);
    }
private:
    Spin m_lock;
    std::unordered_map<std::string, std::string> m_values;
};

class NoAccessibility final : public Accessibility {
public:
    bool AnyToggle() override { return false; }
    bool ToggleFor(const std::string&) override { return false; }
};

struct Seams {
    std::atomic<Storage*> storage{nullptr};
    std::atomic<Accessibility*> access{nullptr};
    std::atomic<DeviceBackend*> backend{nullptr};
    Spin toastLock;
    std::function<void(const std::string&)> toast;
};
Seams& S() { static Seams s; return s; }
MemoryStorage& DefaultStorage() { static MemoryStorage m; return m; }
NoAccessibility& DefaultAccessibility() { static NoAccessibility a; return a; }

} // namespace

void SetStorage(Storage* storage) { S().storage.store(storage); }
Storage& GetStorage() {
    Storage* s = S().storage.load();
    return s ? *s : DefaultStorage();
}

void SetAccessibility(Accessibility* access) { S().access.store(access); }
Accessibility& GetAccessibility() {
    Accessibility* a = S().access.load();
    return a ? *a : DefaultAccessibility();
}

void SetDeviceBackend(DeviceBackend* backend) { S().backend.store(backend); }
DeviceBackend* GetDeviceBackend() { return S().backend.load(); }

std::uint64_t TicksMs() {
    if (DeviceBackend* b = GetDeviceBackend()) return b->TicksMs();
    static const auto start = std::chrono::steady_clock::now();
    return (std::uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
}

void SetHostToast(std::function<void(const std::string& text)> toast) {
    Hold h(S().toastLock);
    S().toast = std::move(toast);
}
bool HostToast(const std::string& text) {
    std::function<void(const std::string&)> fn;
    { Hold h(S().toastLock); fn = S().toast; }
    if (!fn) return false;
    fn(text);
    return true;
}

} // namespace okay::okayinput
