/* Reads compiled shaders back with D3DReflect (tools/okayms/tests/test_winrun_d3d.cpp runs it under Wine on the files
 * okay-winrun's D3DCompile wrote, and on Wine's own). `reflect.exe FILE...` prints, per file: its bound resources, its
 * constant buffers with each variable's offset, size and type, and its input and output signatures.
 * Written from Microsoft's documentation of D3DReflect, ID3D11ShaderReflection and the D3D11_* descriptions. */
#include <windows.h>
#include <d3dcompiler.h>
#include <d3d11shader.h>
#include <stdio.h>
#include <stdlib.h>

#include "files.h"


int main(int argc, char** argv) {
    int bad = 0;
    for (int a = 1; a < argc; ++a) {
        size_t n = 0;
        void* code = slurp(argv[a], &n);
        ID3D11ShaderReflection* r = 0;
        if (!code || FAILED(D3DReflect(code, n, &IID_ID3D11ShaderReflection, (void**)&r))) {
            printf("%s: D3DReflect failed\n", argv[a]);
            ++bad;
            continue;
        }
        D3D11_SHADER_DESC d;
        r->lpVtbl->GetDesc(r, &d);
        printf("%s: version %x, %u constant buffers, %u bound resources, %u inputs, %u outputs\n", argv[a], d.Version,
               d.ConstantBuffers, d.BoundResources, d.InputParameters, d.OutputParameters);
        for (UINT i = 0; i < d.BoundResources; ++i) {
            D3D11_SHADER_INPUT_BIND_DESC b;
            r->lpVtbl->GetResourceBindingDesc(r, i, &b);
            printf("  bind %s type %d point %u count %u return %d dimension %d\n", b.Name, b.Type, b.BindPoint, b.BindCount,
                   b.ReturnType, b.Dimension);
        }
        for (UINT i = 0; i < d.ConstantBuffers; ++i) {
            ID3D11ShaderReflectionConstantBuffer* cb = r->lpVtbl->GetConstantBufferByIndex(r, i);
            D3D11_SHADER_BUFFER_DESC bd;
            cb->lpVtbl->GetDesc(cb, &bd);
            printf("  cbuffer %s size %u variables %u\n", bd.Name, bd.Size, bd.Variables);
            for (UINT v = 0; v < bd.Variables; ++v) {
                ID3D11ShaderReflectionVariable* var = cb->lpVtbl->GetVariableByIndex(cb, v);
                D3D11_SHADER_VARIABLE_DESC vd;
                var->lpVtbl->GetDesc(var, &vd);
                ID3D11ShaderReflectionType* t = var->lpVtbl->GetType(var);
                D3D11_SHADER_TYPE_DESC td;
                t->lpVtbl->GetDesc(t, &td);
                /* A struct's type is not printed: Wine's D3DReflect says "float" for an array of structs. */
                printf("    %s offset %u size %u class %d type %d rows %u columns %u elements %u\n", vd.Name, vd.StartOffset,
                       vd.Size, td.Class, td.Class == D3D_SVC_STRUCT ? -1 : (int)td.Type, td.Rows, td.Columns, td.Elements);
                for (UINT m = 0; m < td.Members; ++m) {  /* a struct's members */
                    ID3D11ShaderReflectionType* mt = t->lpVtbl->GetMemberTypeByIndex(t, m);
                    D3D11_SHADER_TYPE_DESC md;
                    mt->lpVtbl->GetDesc(mt, &md);
                    printf("      member %s offset %u class %d type %d rows %u columns %u\n", t->lpVtbl->GetMemberTypeName(t, m),
                           md.Offset, md.Class, md.Type, md.Rows, md.Columns);
                }
            }
        }
        for (UINT i = 0; i < d.InputParameters + d.OutputParameters; ++i) {
            D3D11_SIGNATURE_PARAMETER_DESC p;
            const int in = i < d.InputParameters;
            if (in) r->lpVtbl->GetInputParameterDesc(r, i, &p);
            else r->lpVtbl->GetOutputParameterDesc(r, i - d.InputParameters, &p);
            printf("  %s %s%u system %d component %d mask %x\n", in ? "in" : "out", p.SemanticName, p.SemanticIndex,
                   p.SystemValueType, p.ComponentType, p.Mask);
        }
        r->lpVtbl->Release(r);
        free(code);
    }
    return bad;
}
