#pragma once
// The mobile seam (docs/engine/okayinstaller_plan.md section 8): OkayInstaller READS <user data>/OkaySpace/sdks.json and
// nothing else about Android. The file belongs to the mobile tools (claude/mobile-1); its format is PENDING Agree from
// claude/mobile-1. Until they agree, this reader accepts only the minimal format below (version 1) and treats anything
// else as "managed by the Android tools": a missing file, a damaged one, or another format version.
//
//   {
//     "format": "okayspace-sdks",          required, exactly this
//     "version": 1,                        required, a whole number; any other number -> managed by the Android tools
//     "writer": "any text",                optional, ignored
//     "sdks": [                            required, an array (may be empty)
//       { "id": "android-sdk",             required, [a-z0-9-], 1..64 characters
//         "name": "Android SDK",           optional (defaults to the id)
//         "version": "34.0.0",             optional
//         "path": "C:/Android/Sdk",        optional
//         "state": "found",                required: found | missing | too-old | incompatible
//         "note": "one sentence",          optional
//         "licenceUrl": "https://...",     optional, https only (anything else is dropped)
//         "getUrl": "https://..." }        optional, https only
//     ]
//   }
//
// Unknown fields are ignored (so the mobile lane can add some without breaking this reader). At most 64 entries and 64 KB.
// No Android, NDK or iOS code here: the reader only shows what the Android tools wrote. Our own design.
#include <string>
#include <vector>

#include "okayinstall/sdk/Sdk.hpp"

namespace okayinstall::sdk {

constexpr int kSdksJsonVersion = 1;
constexpr const char* kManagedByAndroidTools = "android-tools";

struct SeamRead {
    enum class Kind { Good, NoFile, UnknownVersion, Damaged } kind = Kind::NoFile;
    int version = 0;            ///< the file's version (UnknownVersion, Good)
    std::string problem;        ///< Damaged: what is wrong, in plain words
    std::vector<Sdk> sdks;      ///< Good: the entries
};

/// Read the file's text. `present` = the file exists.
SeamRead ReadSdksJson(const std::string& text, bool present);
/// What the Android rows show: the entries (Good), or one row "Android: managed by the Android tools" with the reason.
std::vector<Sdk> SeamSdks(const SeamRead& r);
/// Where the file is: <userData>/OkaySpace/sdks.json ('/' separators).
std::string SdksJsonPath(const std::string& userData);

}  // namespace okayinstall::sdk
