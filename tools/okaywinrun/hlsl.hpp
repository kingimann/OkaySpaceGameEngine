#pragma once
// okay-winrun's own HLSL compiler (a subset of the language), behind D3DCompile (d3dcompiler.cpp): HLSL text in, a
// DXBC container with shader model 4 or 5 code out. See hlsl.cpp for what it was written from and what it accepts.
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace okaywinrun {
namespace hlsl {

struct Define {
    std::string name, value;
};

// Gives the text of an #include'd file (`system`: written <name>); false when it cannot be opened.
using IncludeFn = std::function<bool(const std::string& name, bool system, std::string& text)>;

// Compiles `entry` of `source` for `target` (vs_4_0, vs_4_1, vs_5_0, vs_5_1 and the same for ps). On success returns
// true with the container in `code`; on failure returns false with fxc-style messages ("name(line,col): error X3000:
// ...") in `errors`. Without `include`, #include fails.
bool Compile(const std::string& source, const std::string& sourceName, const std::vector<Define>& defines,
             const std::string& entry, const std::string& target, std::vector<uint8_t>& code, std::string& errors,
             const IncludeFn& include = nullptr);

// The container's 16-byte checksum over bytes 20.. of a container (MD5's rounds with the container's own final block).
void ContainerChecksum(const uint8_t* data, size_t size, uint8_t out[16]);

}  // namespace hlsl
}  // namespace okaywinrun
