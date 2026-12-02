/* Draws every case of cases.h with Direct3D 11 from compiled shader files and prints the pixels
 * (tools/okayms/tests/test_winrun_d3d.cpp runs it under Wine, whose Direct3D 11 is the judge of okay-winrun's
 * bytecode). `draw.exe TAG` reads NAME.TAG.vs / NAME.TAG.ps, draws one triangle covering an 8x8 RGBA float target
 * (cleared to 0.9 0.1 0.9 0.5 first, so a discarded pixel shows), and prints "NAME row y: r g b a ..." for each row.
 * A case whose files are missing or are refused by CreateVertexShader / CreatePixelShader prints "NAME refused".
 * The device is feature level 11_0 when it can be (shader model 5.0 blobs need it), else 10_0. Besides the 2x2
 * texture at t0 it binds a Texture1D (t1), a Texture2DArray (t2), a Texture3D (t3), a TextureCube (t4) and a uint
 * Texture2D (t5).
 * Written from Microsoft's Direct3D 11 documentation (D3D11CreateDevice, the resource and view descriptions, the
 * pipeline state calls, Map of a staging texture). */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include <stdlib.h>

#include "files.h"

#include "cases.h"


int main(int argc, char** argv) {
    const char* tag = argc > 1 ? argv[1] : "own";
    ID3D11Device* dev = 0;
    ID3D11DeviceContext* ctx = 0;
    D3D_FEATURE_LEVEL want[2] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0}, got;
    HRESULT hr = D3D11CreateDevice(0, D3D_DRIVER_TYPE_HARDWARE, 0, 0, want, 2, D3D11_SDK_VERSION, &dev, &got, &ctx);
    if (FAILED(hr)) {
        printf("no device %08lx\n", (unsigned long)hr);
        return 2;
    }
    D3D11_TEXTURE2D_DESC td = {8, 8, 1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
    ID3D11Texture2D* target = 0;
    ID3D11Device_CreateTexture2D(dev, &td, 0, &target);
    ID3D11RenderTargetView* rtv = 0;
    ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource*)target, 0, &rtv);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* staging = 0;
    ID3D11Device_CreateTexture2D(dev, &td, 0, &staging);

    /* Constant buffer b0: 64 floats, value i * 0.03125 - 0.5, except floats 40-41 (int 1, uint 6). */
    float k[64];
    for (int i = 0; i < 64; ++i) k[i] = i * 0.03125f - 0.5f;
    ((int*)k)[40] = 1;
    ((unsigned*)k)[41] = 6u;
    D3D11_BUFFER_DESC bd = {sizeof k, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
    D3D11_SUBRESOURCE_DATA sd = {k, 0, 0};
    ID3D11Buffer* cb = 0;
    ID3D11Device_CreateBuffer(dev, &bd, &sd, &cb);

    /* Vertex buffer for LAYOUT_POSITION: one triangle covering the target. */
    float tri[9] = {-1, 1, 0, 3, 1, 0, -1, -3, 0};
    D3D11_BUFFER_DESC vbd = {sizeof tri, D3D11_USAGE_DEFAULT, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0};
    D3D11_SUBRESOURCE_DATA vsd = {tri, 0, 0};
    ID3D11Buffer* vb = 0;
    ID3D11Device_CreateBuffer(dev, &vbd, &vsd, &vb);

    /* A 2x2 texture: red, green / blue, white-ish, and a point sampler. */
    unsigned char texels[16] = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 200, 150, 100, 50};
    D3D11_TEXTURE2D_DESC xd = {2, 2, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 0};
    D3D11_SUBRESOURCE_DATA xs = {texels, 8, 0};
    ID3D11Texture2D* tex = 0;
    ID3D11Device_CreateTexture2D(dev, &xd, &xs, &tex);
    ID3D11ShaderResourceView* srv = 0;
    ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource*)tex, 0, &srv);
    D3D11_SAMPLER_DESC smp = {D3D11_FILTER_MIN_MAG_MIP_POINT, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP,
                              D3D11_TEXTURE_ADDRESS_CLAMP, 0, 1, D3D11_COMPARISON_NEVER, {0, 0, 0, 0}, 0, D3D11_FLOAT32_MAX};
    ID3D11SamplerState* sampler = 0;
    ID3D11Device_CreateSamplerState(dev, &smp, &sampler);
    /* The other texture types, each texel a different colour: texel n of a texture holds bytes
     * (n * 37 + base) & 255, (n * 91 + base) & 255, (n * 53 + base) & 255, 255 - n * 16. */
    unsigned char many[4 * 32];
    ID3D11ShaderResourceView* views[6] = {srv, 0, 0, 0, 0, 0};
    for (int kind = 1; kind <= 5; ++kind) {
        for (int n = 0; n < 32; ++n) {
            many[n * 4 + 0] = (unsigned char)((n * 37 + kind * 11) & 255);
            many[n * 4 + 1] = (unsigned char)((n * 91 + kind * 29) & 255);
            many[n * 4 + 2] = (unsigned char)((n * 53 + kind * 7) & 255);
            many[n * 4 + 3] = (unsigned char)(255 - n * 4);
        }
        ID3D11Resource* res = 0;
        if (kind == 1) {
            D3D11_TEXTURE1D_DESC d1 = {4, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 0};
            D3D11_SUBRESOURCE_DATA s1 = {many, 16, 0};
            ID3D11Device_CreateTexture1D(dev, &d1, &s1, (ID3D11Texture1D**)&res);
        } else if (kind == 2 || kind == 4 || kind == 5) {
            /* 2: a 2x2 array of 2; 4: a 1x1 cube (6 faces); 5: a 2x2 uint texture. */
            const UINT side = kind == 4 ? 1 : 2, layers = kind == 2 ? 2 : kind == 4 ? 6 : 1;
            D3D11_TEXTURE2D_DESC d2 = {side, side, 1, layers, kind == 5 ? DXGI_FORMAT_R8G8B8A8_UINT : DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0},
                                       D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, kind == 4 ? D3D11_RESOURCE_MISC_TEXTURECUBE : 0};
            D3D11_SUBRESOURCE_DATA s2[6];
            for (UINT l = 0; l < layers; ++l) {
                s2[l].pSysMem = many + l * side * side * 4;
                s2[l].SysMemPitch = side * 4;
                s2[l].SysMemSlicePitch = side * side * 4;
            }
            ID3D11Device_CreateTexture2D(dev, &d2, s2, (ID3D11Texture2D**)&res);
        } else {
            D3D11_TEXTURE3D_DESC d3 = {2, 2, 2, 1, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 0};
            D3D11_SUBRESOURCE_DATA s3 = {many, 8, 16};
            ID3D11Device_CreateTexture3D(dev, &d3, &s3, (ID3D11Texture3D**)&res);
        }
        if (!res || FAILED(ID3D11Device_CreateShaderResourceView(dev, res, 0, &views[kind]))) printf("texture kind %d not made\n", kind);
    }
    D3D11_RASTERIZER_DESC rd = {D3D11_FILL_SOLID, D3D11_CULL_NONE, FALSE, 0, 0, 0, TRUE, FALSE, FALSE, FALSE};
    ID3D11RasterizerState* rs = 0;
    ID3D11Device_CreateRasterizerState(dev, &rd, &rs);

    for (int c = 0; c < CASE_COUNT; ++c) {
        char path[256];
        size_t vsSize = 0, psSize = 0;
        snprintf(path, sizeof path, "%s.%s.vs", kCases[c].name, tag);
        void* vsCode = slurp(path, &vsSize);
        snprintf(path, sizeof path, "%s.%s.ps", kCases[c].name, tag);
        void* psCode = slurp(path, &psSize);
        ID3D11VertexShader* vs = 0;
        ID3D11PixelShader* ps = 0;
        ID3D11InputLayout* il = 0;
        if (!vsCode || !psCode || FAILED(ID3D11Device_CreateVertexShader(dev, vsCode, vsSize, 0, &vs)) ||
            FAILED(ID3D11Device_CreatePixelShader(dev, psCode, psSize, 0, &ps))) {
            printf("%s refused\n", kCases[c].name);
            continue;
        }
        if (kCases[c].layout == LAYOUT_POSITION) {
            D3D11_INPUT_ELEMENT_DESC e = {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0};
            if (FAILED(ID3D11Device_CreateInputLayout(dev, &e, 1, vsCode, vsSize, &il))) {
                printf("%s refused (input layout)\n", kCases[c].name);
                continue;
            }
            UINT stride = 12, offset = 0;
            ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &offset);
        }
        ID3D11DeviceContext_IASetInputLayout(ctx, il);
        ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ID3D11DeviceContext_VSSetShader(ctx, vs, 0, 0);
        ID3D11DeviceContext_PSSetShader(ctx, ps, 0, 0);
        ID3D11DeviceContext_VSSetConstantBuffers(ctx, 0, 1, &cb);
        ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &cb);
        ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 6, views);
        ID3D11DeviceContext_PSSetSamplers(ctx, 0, 1, &sampler);
        ID3D11DeviceContext_RSSetState(ctx, rs);
        D3D11_VIEWPORT vp = {0, 0, 8, 8, 0, 1};
        ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
        ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, 0);
        const float clear[4] = {0.9f, 0.1f, 0.9f, 0.5f};
        ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, clear);
        ID3D11DeviceContext_Draw(ctx, 3, 0);
        ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource*)staging, (ID3D11Resource*)target);
        D3D11_MAPPED_SUBRESOURCE m;
        if (FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource*)staging, 0, D3D11_MAP_READ, 0, &m))) {
            printf("%s map failed\n", kCases[c].name);
            continue;
        }
        for (int y = 0; y < 8; ++y) {
            const float* row = (const float*)((const char*)m.pData + y * m.RowPitch);
            printf("%s row %d:", kCases[c].name, y);
            for (int i = 0; i < 32; ++i) printf(" %.5f", row[i]);
            printf("\n");
        }
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource*)staging, 0);
        if (il) ID3D11InputLayout_Release(il);
        ID3D11VertexShader_Release(vs);
        ID3D11PixelShader_Release(ps);
        free(vsCode);
        free(psCode);
    }
    return 0;
}
