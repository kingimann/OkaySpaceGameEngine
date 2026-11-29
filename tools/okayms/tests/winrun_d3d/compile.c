/* D3DCompile and the ID3DBlob it hands out (tools/okayms/tests/test_winrun_d3d.cpp runs this with okay-winrun and with
 * Wine). `compile.exe TAG` compiles every case in cases.h, writes NAME.TAG.vs and NAME.TAG.ps, and checks the blob
 * object and the documented failures. Prints "ok N name" / "FAIL N name"; exits with the number of failed checks.
 * Written from Microsoft's documentation of D3DCompile, D3DCreateBlob and ID3D10Blob. */
#include <windows.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <string.h>

#include "cases.h"

static int g_failed = 0, g_n = 0;
static void check(int ok, const char* what) {
    ++g_n;
    printf("%s %d %s\n", ok ? "ok" : "FAIL", g_n, what);
    if (!ok) ++g_failed;
}

static int write_blob(ID3DBlob* b, const char* path) {
    FILE* f = fopen(path, "wb");
    if (!f) return 0;
    size_t n = fwrite(b->lpVtbl->GetBufferPointer(b), 1, b->lpVtbl->GetBufferSize(b), f);
    fclose(f);
    return n == b->lpVtbl->GetBufferSize(b);
}

static int compile_one(const char* text, const char* entry, const char* target, const char* path) {
    ID3DBlob* code = 0;
    ID3DBlob* err = 0;
    HRESULT hr = D3DCompile(text, strlen(text), "case", 0, 0, entry, target, 0, 0, &code, &err);
    if (FAILED(hr) || !code) {
        fprintf(stderr, "%s %s: hr %08lx: %s\n", entry, target, (unsigned long)hr,
                err ? (const char*)err->lpVtbl->GetBufferPointer(err) : "(no message)");
        if (err) err->lpVtbl->Release(err);
        return 0;
    }
    const unsigned char* b = (const unsigned char*)code->lpVtbl->GetBufferPointer(code);
    int ok = code->lpVtbl->GetBufferSize(code) > 32 && memcmp(b, "DXBC", 4) == 0 && write_blob(code, path);
    code->lpVtbl->Release(code);
    if (err) err->lpVtbl->Release(err);
    return ok;
}

int main(int argc, char** argv) {
    const char* tag = argc > 1 ? argv[1] : "own";
    char path[256], what[256];
    for (int i = 0; i < CASE_COUNT; ++i) {
        snprintf(path, sizeof path, "%s.%s.vs", kCases[i].name, tag);
        snprintf(what, sizeof what, "%s vs_4_0", kCases[i].name);
        check(compile_one(kCases[i].text, "VSMain", "vs_4_0", path), what);
        snprintf(path, sizeof path, "%s.%s.ps", kCases[i].name, tag);
        snprintf(what, sizeof what, "%s ps_4_0", kCases[i].name);
        check(compile_one(kCases[i].text, "PSMain", "ps_4_0", path), what);
    }

    /* The blob: QueryInterface for ID3D10Blob gives the same object; reference counts. */
    static const char kShader[] = "float4 main(float3 p : POSITION) : SV_POSITION { return float4(p, 1.0); }";
    ID3DBlob* code = 0;
    ID3DBlob* err = 0;
    HRESULT hr = D3DCompile(kShader, sizeof(kShader) - 1, "t", 0, 0, "main", "vs_4_0", 0, 0, &code, &err);
    check(SUCCEEDED(hr) && code && !err, "D3DCompile succeeds without messages");
    if (code) {
        void* same = 0;
        check(SUCCEEDED(code->lpVtbl->QueryInterface(code, &IID_ID3D10Blob, &same)) && same == code, "QueryInterface(ID3D10Blob)");
        check(code->lpVtbl->AddRef(code) == 3 && code->lpVtbl->Release(code) == 2, "AddRef / Release counts");
        code->lpVtbl->Release(code);
        check(code->lpVtbl->Release(code) == 0, "last Release");
    }

    /* A syntax error: E_FAIL, no code, a message blob naming the source and the line. */
    static const char kBroken[] = "float4 main( : SV_POSITION { return 0; }";
    code = 0;
    err = 0;
    hr = D3DCompile(kBroken, sizeof(kBroken) - 1, "broken", 0, 0, "main", "vs_4_0", 0, 0, &code, &err);
    check(FAILED(hr) && !code && err && err->lpVtbl->GetBufferSize(err) > 0, "a syntax error fails with a message");
    if (err) {
        const char* m = (const char*)err->lpVtbl->GetBufferPointer(err);
        check(strncmp(m, "broken(1,", 9) == 0 && strstr(m, "error X") != 0, "the message names the source, line and error");
        err->lpVtbl->Release(err);
    }

    /* A missing entry point. */
    err = 0;
    hr = D3DCompile(kShader, sizeof(kShader) - 1, "t", 0, 0, "nothere", "vs_4_0", 0, 0, &code, &err);
    check(FAILED(hr) && err, "a missing entry point fails");
    if (err) {
        check(strstr((const char*)err->lpVtbl->GetBufferPointer(err), "nothere") != 0, "the message names the entry point");
        err->lpVtbl->Release(err);
    }

    /* Defines: D3D_SHADER_MACRO pairs ended by a null name. */
    static const char kDefined[] = "float4 main(float3 p : POSITION) : SV_POSITION { return float4(p * SCALE, 1.0); }";
    D3D_SHADER_MACRO defs[] = {{"SCALE", "2.0"}, {0, 0}};
    code = 0;
    err = 0;
    hr = D3DCompile(kDefined, sizeof(kDefined) - 1, "t", defs, 0, "main", "vs_4_0", 0, 0, &code, &err);
    check(SUCCEEDED(hr) && code, "a macro from pDefines is used");
    if (code) code->lpVtbl->Release(code);
    if (err) err->lpVtbl->Release(err);
    code = 0;
    err = 0;
    hr = D3DCompile(kDefined, sizeof(kDefined) - 1, "t", 0, 0, "main", "vs_4_0", 0, 0, &code, &err);
    check(FAILED(hr) && !code && err, "without the macro the name is undeclared");
    if (err) err->lpVtbl->Release(err);

    /* D3DCreateBlob. */
    ID3DBlob* made = 0;
    check(SUCCEEDED(D3DCreateBlob(40, &made)) && made && made->lpVtbl->GetBufferSize(made) == 40, "D3DCreateBlob(40)");
    if (made) made->lpVtbl->Release(made);

    printf("%d checks, %d failed\n", g_n, g_failed);
    return g_failed;
}
