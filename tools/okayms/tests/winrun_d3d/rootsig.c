/* D3D12SerializeRootSignature (tools/okayms/tests/test_winrun_d3d.cpp runs this with okay-winrun and with Wine and
 * compares the bytes). Serializes root signatures of every parameter kind and prints each blob in hex, then the
 * documented failures. Written from Microsoft's documentation of D3D12SerializeRootSignature and the
 * D3D12_ROOT_SIGNATURE_DESC structures. */
#include <windows.h>
#include <d3d12.h>
#include <stdio.h>

static void dump(const char* name, const D3D12_ROOT_SIGNATURE_DESC* d) {
    ID3DBlob* blob = 0;
    ID3DBlob* err = 0;
    HRESULT hr = D3D12SerializeRootSignature(d, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err);
    printf("%s: hr %08lx blob %s err %s\n", name, (unsigned long)hr, blob ? "yes" : "no", err ? "yes" : "no");
    if (blob) {
        const unsigned char* p = (const unsigned char*)blob->lpVtbl->GetBufferPointer(blob);
        SIZE_T n = blob->lpVtbl->GetBufferSize(blob);
        printf("  %u bytes:", (unsigned)n);
        for (SIZE_T i = 0; i < n; ++i) printf("%s%02x", i % 32 ? "" : "\n  ", p[i]);
        printf("\n");
        blob->lpVtbl->Release(blob);
    }
    if (err) err->lpVtbl->Release(err);
}

int main(void) {
    D3D12_ROOT_SIGNATURE_DESC empty = {0, 0, 0, 0, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
    dump("empty", &empty);

    D3D12_DESCRIPTOR_RANGE ranges[3] = {
        {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 4, 0, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND},
        {D3D12_DESCRIPTOR_RANGE_TYPE_CBV, 1, 2, 1, 7},
        {D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER, 2, 3, 0, 0},
    };
    D3D12_ROOT_PARAMETER params[5];
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[0].DescriptorTable.NumDescriptorRanges = 2;
    params[0].DescriptorTable.pDescriptorRanges = ranges;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[1].Constants.ShaderRegister = 5;
    params[1].Constants.RegisterSpace = 2;
    params[1].Constants.Num32BitValues = 16;
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    params[2].Descriptor.ShaderRegister = 1;
    params[2].Descriptor.RegisterSpace = 0;
    params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
    params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
    params[3].Descriptor.ShaderRegister = 9;
    params[3].Descriptor.RegisterSpace = 3;
    params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_GEOMETRY;
    params[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[4].DescriptorTable.NumDescriptorRanges = 1;
    params[4].DescriptorTable.pDescriptorRanges = &ranges[2];
    params[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC samplers[2] = {
        {D3D12_FILTER_MIN_MAG_MIP_LINEAR, D3D12_TEXTURE_ADDRESS_MODE_WRAP, D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
         D3D12_TEXTURE_ADDRESS_MODE_MIRROR, 0.5f, 8, D3D12_COMPARISON_FUNC_LESS_EQUAL, D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE,
         0.0f, D3D12_FLOAT32_MAX, 0, 0, D3D12_SHADER_VISIBILITY_PIXEL},
        {D3D12_FILTER_COMPARISON_MIN_MAG_MIP_POINT, D3D12_TEXTURE_ADDRESS_MODE_BORDER, D3D12_TEXTURE_ADDRESS_MODE_BORDER,
         D3D12_TEXTURE_ADDRESS_MODE_BORDER, 0.0f, 1, D3D12_COMPARISON_FUNC_GREATER, D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK,
         1.0f, 4.0f, 7, 1, D3D12_SHADER_VISIBILITY_ALL},
    };
    D3D12_ROOT_SIGNATURE_DESC full = {5, params, 2, samplers,
                                      D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT |
                                          D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS};
    dump("full", &full);
    D3D12_ROOT_SIGNATURE_DESC constants = {1, &params[1], 0, 0, 0};
    dump("constants", &constants);

    /* Failures: no output pointer; an unknown version. */
    ID3DBlob* blob = 0;
    HRESULT hr = D3D12SerializeRootSignature(&empty, D3D_ROOT_SIGNATURE_VERSION_1, 0, 0);
    printf("null blob pointer: %s\n", FAILED(hr) ? "fails" : "succeeds");
    hr = D3D12SerializeRootSignature(&empty, (D3D_ROOT_SIGNATURE_VERSION)7, &blob, 0);
    printf("unknown version: %s, blob %s\n", FAILED(hr) ? "fails" : "succeeds", blob ? "yes" : "no");
    if (blob) blob->lpVtbl->Release(blob);
    return 0;
}
