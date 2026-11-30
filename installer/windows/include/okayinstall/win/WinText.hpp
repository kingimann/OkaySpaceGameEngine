#pragma once
// Windows only: UTF-8 <-> UTF-16 for the Win32 files of the backend (MultiByteToWideChar / WideCharToMultiByte with
// CP_UTF8, from Microsoft's pages for those two functions). Our own code.
#if defined(_WIN32)
#  if !defined(_WIN32_WINNT) || _WIN32_WINNT < 0x0601
#    undef _WIN32_WINNT
#    define _WIN32_WINNT 0x0601   // Windows 7 API set: RegDeleteKeyExW, the Restart Manager, KNOWNFOLDERID
#  endif
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  include <string>

namespace okayinstall::win::detail {

inline std::wstring Wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(std::size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), &w[0], n);
    return w;
}

inline std::string Utf8(const wchar_t* w, std::size_t len) {
    if (!w || len == 0) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, int(len), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string s(std::size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, int(len), &s[0], n, nullptr, nullptr);
    return s;
}
inline std::string Utf8(const std::wstring& w) { return Utf8(w.data(), w.size()); }

/// A Windows error code as text ("5: Access is denied.").
inline std::string ErrorText(DWORD code) {
    wchar_t* buf = nullptr;
    const DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                                   nullptr, code, 0, reinterpret_cast<wchar_t*>(&buf), 0, nullptr);
    std::string text = std::to_string(code);
    if (n && buf) {
        std::string m = Utf8(buf, n);
        while (!m.empty() && (m.back() == '\n' || m.back() == '\r' || m.back() == ' ')) m.pop_back();
        text += ": " + m;
    }
    if (buf) LocalFree(buf);
    return text;
}

}  // namespace okayinstall::win::detail
#endif
