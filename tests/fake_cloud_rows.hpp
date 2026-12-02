#pragma once
// The rows a fake server answers for the cloud tables (docs/sql/project_sync.sql cloud_project_files, docs/sql/test_sessions.sql
// test_session_files), written once for the tests that fake them (test_mobile_backend, test_capi). Paths and device names
// come in already quoted as JSON strings. Our own code.
#include <cstdint>
#include <string>

namespace fakecloud {

inline std::string FileRow(const std::string& quotedPath, const std::string& sha, std::uint64_t size, bool deleted, long long rev,
                           const std::string& quotedDevice) {
    return "{\"path\":" + quotedPath + ",\"sha256\":\"" + sha + "\",\"size\":" + std::to_string(size) + ",\"deleted\":" +
           (deleted ? "true" : "false") + ",\"revision\":" + std::to_string(rev) + ",\"device\":" + quotedDevice + "}";
}

inline std::string SessionFileRow(const std::string& quotedPath, const std::string& sha, std::uint64_t size, const std::string& objectPath) {
    return "{\"path\":" + quotedPath + ",\"sha256\":\"" + sha + "\",\"size\":" + std::to_string(size) + ",\"object_path\":\"" + objectPath + "\"}";
}

}  // namespace fakecloud
