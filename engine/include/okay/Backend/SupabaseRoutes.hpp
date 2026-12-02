// OkayBackend: the Supabase provider's Storage and Functions route texts, and nothing else (docs/platform/okay_backend.md,
// section 17). Pure string functions with no dependencies beyond <string>, so the updater (launcher/VersionsManager.cpp,
// which is also built into the editor and several small tests) can use the releases address without the account service.
//
// Written from Supabase's publicly documented HTTP routes for Storage (an object at /storage/v1/object/<bucket>/<path>, its
// public read at /storage/v1/object/public/<bucket>/<path>, a signed-in read of a private object at
// /storage/v1/object/authenticated/<bucket>/<path>, a listing at POST /storage/v1/object/list/<bucket>, a removal of
// several objects at DELETE /storage/v1/object/<bucket>) and Edge Functions (POST /functions/v1/<name>; our own okay-gateway
// function's /v1/ routes are under it). These routes are an
// interface we call; no Supabase client library or source code is used.
//
// Paths and names are written as given: the caller encodes them (the programs always did; see okay/Backend/Storage.hpp).
#pragma once

#include <string>

namespace okay::backend::supabase::routes {

/// The start every Storage object route shares ("/storage/v1/object/"). Also how the launcher recognises a link to a stored
/// file in a chat message.
inline const char* StorageObjectRoot() { return "/storage/v1/object/"; }
/// One object, for an upload or a single removal: "/storage/v1/object/<bucket>/<path>".
inline std::string StorageObject(const std::string& bucket, const std::string& path) {
    return StorageObjectRoot() + bucket + "/" + path;
}
/// The bucket itself, for removing several objects in one request: "/storage/v1/object/<bucket>".
inline std::string StorageBucket(const std::string& bucket) { return StorageObjectRoot() + bucket; }
/// A public read: "/storage/v1/object/public/<bucket>/<path>" (with `path` "", the bucket's public folder, ending in "/").
inline std::string StoragePublic(const std::string& bucket, const std::string& path) {
    return StorageObjectRoot() + std::string("public/") + bucket + "/" + path;
}
/// A signed-in read of an object in a PRIVATE bucket (the storage rules decide who may): "/storage/v1/object/authenticated/
/// <bucket>/<path>".
inline std::string StorageAuthenticated(const std::string& bucket, const std::string& path) {
    return StorageObjectRoot() + std::string("authenticated/") + bucket + "/" + path;
}
/// Is `url` a public object in `bucket` on our own server `serverUrl` ("<serverUrl>/storage/v1/object/public/<bucket>/<path>",
/// path not empty)? No "..", no backslash, no spaces, quotes, angle brackets or control characters, and never when the
/// server is unknown or not http(s). Pure. Workshop links (Workshop::IsOwnStorageUrl) and avatars (Friends::IsOwnAvatarUrl).
inline bool IsServerPublicObjectUrl(std::string serverUrl, const std::string& bucket, const std::string& url) {
    while (!serverUrl.empty() && serverUrl.back() == '/') serverUrl.pop_back();
    if (serverUrl.empty() || bucket.empty() || (serverUrl.rfind("https://", 0) != 0 && serverUrl.rfind("http://", 0) != 0)) return false;
    const std::string prefix = serverUrl + StoragePublic(bucket, "");
    if (url.size() <= prefix.size() || url.compare(0, prefix.size(), prefix) != 0) return false;
    if (url.find("..") != std::string::npos || url.find('\\') != std::string::npos) return false;
    for (unsigned char c : url) if (c <= ' ' || c == '"' || c == '\'' || c == '<' || c == '>' || c == 0x7F) return false;
    return true;
}
/// A listing: "/storage/v1/object/list/<bucket>".
inline std::string StorageList(const std::string& bucket) { return StorageObjectRoot() + std::string("list/") + bucket; }
/// An Edge Function: "/functions/v1/<name>".
inline std::string Function(const std::string& name) { return "/functions/v1/" + name; }
/// OkayGateway, our own API gateway function (docs/online/okay_gateway.md): "/functions/v1/okay-gateway/v1/<route>",
/// for example Gateway("admin/users/ban").
inline std::string Gateway(const std::string& route) { return Function("okay-gateway") + "/v1/" + route; }
/// A 404 from Supabase itself (the gateway is not deployed on this server yet), not from the gateway: every answer the
/// gateway gives to a refused request names it ("api":"okay-gateway").
inline bool GatewayMissing(long status, const std::string& body) {
    return status == 404 && body.find("okay-gateway") == std::string::npos;
}

} // namespace okay::backend::supabase::routes
