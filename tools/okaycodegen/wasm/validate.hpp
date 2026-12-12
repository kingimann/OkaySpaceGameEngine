#pragma once
// Our own WebAssembly validator (OkayCodegen's wasm32 target, for its tests): reads a module's bytes and checks them as
// the WebAssembly Core Specification 2.0 says a module must be (chapter 5 for the binary format, chapter 3 for
// validation; every function body type-checked with the algorithm of appendix 7.3). It covers the MVP instruction set
// plus the 2.0 additions OkayCodegen writes (sign extension, saturating truncation, bulk memory, multiple results) and
// refuses anything else with a message, so a module that passes here uses nothing it does not check. Our own code.
#include <cstdint>
#include <string>
#include <vector>

namespace okaycodegen {
namespace wasm {

struct WasmSummary {
    std::size_t types = 0, imports = 0, functions = 0, exports = 0, dataSegments = 0;
    std::size_t codeBytes = 0;  // the code section's size
    std::size_t dataBytes = 0;  // the data segments' bytes
    std::uint64_t memoryPages = 0;
    std::vector<std::string> exportNames;
    std::vector<std::string> importNames;  // "module.name"
};

// True when `bytes` is a valid module; otherwise false with `error` saying where (a byte offset) and why.
bool validateModule(const std::vector<unsigned char>& bytes, std::string& error, WasmSummary* summary = nullptr);

}  // namespace wasm
}  // namespace okaycodegen
