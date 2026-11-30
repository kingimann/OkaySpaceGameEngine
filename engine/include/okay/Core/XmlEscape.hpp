#pragma once
// Text for an XML element or attribute value: & < > " ' as entities, and the control characters XML 1.0 does not allow
// (everything below 0x20 but tab, newline and carriage return) dropped. The one copy for the manifests and property lists
// the platform code writes (platform/xbox_uwp/XboxManifest.hpp, platform/ios/IosInfoPlist.hpp). Written from the XML 1.0
// specification (section 2.2 Characters, 2.4 Character Data).
#include <string>

namespace okay::xml {

inline std::string Escape(const std::string& s) {
    std::string o;
    o.reserve(s.size());
    for (char c : s) {
        switch (c) {
            case '&': o += "&amp;"; break;
            case '<': o += "&lt;"; break;
            case '>': o += "&gt;"; break;
            case '"': o += "&quot;"; break;
            case '\'': o += "&apos;"; break;
            default:
                if ((unsigned char)c < 0x20 && c != '\t' && c != '\n' && c != '\r') break;
                o += c;
        }
    }
    return o;
}

} // namespace okay::xml
