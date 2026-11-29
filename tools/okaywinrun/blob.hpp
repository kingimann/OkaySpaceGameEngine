#pragma once
// okay-winrun's ID3DBlob (ID3D10Blob): a buffer handed out by D3DCompile, D3DCreateBlob and
// D3D12SerializeRootSignature (d3dcompiler.cpp has the object).
#include <cstddef>

namespace okaywinrun {

// A new blob with one reference holding a copy of `size` bytes (data may be null: zero-filled).
void* NewBlob(const void* data, size_t size);

}  // namespace okaywinrun
