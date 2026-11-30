/* D3DCompile and the ID3DBlob it hands out (tools/okayms/tests/test_winrun_d3d.cpp runs this with okay-winrun and with
 * Wine). `compile.exe TAG` compiles every case in cases.h for shader model 4.0 (NAME.TAG.vs, NAME.TAG.ps), 5.0
 * (NAME.TAG5.*) and 5.1 (NAME.TAG51.*), and checks the blob object and the documented failures. Prints "ok N name" /
 * "FAIL N name"; exits with the number of failed checks.
 * Written from Microsoft's documentation of D3DCompile, D3DCreateBlob, ID3D10Blob and ID3DInclude. */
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

/* The "include" case's files, from memory (ID3DInclude: Open, Close). */
static HRESULT STDMETHODCALLTYPE inc_open(ID3DInclude* self, D3D_INCLUDE_TYPE type, LPCSTR name, LPCVOID parent, LPCVOID* data, UINT* bytes) {
    (void)self;
    (void)parent;
    const char* text = 0;
    if (type == D3D_INCLUDE_LOCAL && strcmp(name, "okay_inc.hlsli") == 0) text = INCLUDE_A;
    if (type == D3D_INCLUDE_SYSTEM && strcmp(name, "okay_inc2.hlsli") == 0) text = INCLUDE_B;
    if (!text) return E_FAIL;
    *data = text;
    *bytes = (UINT)strlen(text);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE inc_close(ID3DInclude* self, LPCVOID data) {
    (void)self;
    (void)data;
    return S_OK;
}
static ID3DIncludeVtbl g_incVtbl = {inc_open, inc_close};
static ID3DInclude g_include = {&g_incVtbl};

static int compile_one(const char* text, const char* entry, const char* target, const char* path) {
    ID3DBlob* code = 0;
    ID3DBlob* err = 0;
    HRESULT hr = D3DCompile(text, strlen(text), "case", 0, &g_include, entry, target, 0, 0, &code, &err);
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
    setvbuf(stdout, 0, _IONBF, 0); /* every line out at once, also when a compiler crashes */
    static const char* const kModels[3][3] = {{"", "vs_4_0", "ps_4_0"}, {"5", "vs_5_0", "ps_5_0"}, {"51", "vs_5_1", "ps_5_1"}};
    for (int m = 0; m < 3; ++m)
        for (int i = 0; i < CASE_COUNT; ++i) {
            snprintf(path, sizeof path, "%s.%s%s.vs", kCases[i].name, tag, kModels[m][0]);
            snprintf(what, sizeof what, "%s %s", kCases[i].name, kModels[m][1]);
            check(compile_one(kCases[i].text, "VSMain", kModels[m][1], path), what);
            snprintf(path, sizeof path, "%s.%s%s.ps", kCases[i].name, tag, kModels[m][0]);
            snprintf(what, sizeof what, "%s %s", kCases[i].name, kModels[m][2]);
            check(compile_one(kCases[i].text, "PSMain", kModels[m][2], path), what);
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
