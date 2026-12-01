#pragma once
// The browser's own HTTP and storage, for the Emscripten (WebAssembly) build only: a web page has no sockets, so the HTTP seam
// (NativeFetch.hpp) has no client there, and requests go through the page's XMLHttpRequest instead. Implemented in
// engine/src/Platform/WebBackend.cpp (our own JavaScript glue, written from the WHATWG XMLHttpRequest and Web Storage
// specifications). The account service is pointed at Fetch with AccountService::SetTransport (engine/src/CApi/Account.cpp).
// Our own code.
#include "okay/Platform/NativeHttp.hpp"   // okay::http::Result

#include <string>
#include <vector>

namespace okay::platform::web {

#if defined(__EMSCRIPTEN__)
/// One request, answered before it returns (a synchronous XMLHttpRequest: the page waits, as the seam's callers expect).
/// Any status is an answer; no answer (offline, a refused cross-origin request) is reached = false with the reason.
okay::http::Result Fetch(const std::string& method, const std::string& url, const std::vector<std::string>& headers,
                         const std::string& body);
/// The page's localStorage: the value of `key` ("" when it is not there or storage is off), and a write ("" removes it).
std::string StorageGet(const std::string& key);
void StorageSet(const std::string& key, const std::string& value);
#endif

}  // namespace okay::platform::web
