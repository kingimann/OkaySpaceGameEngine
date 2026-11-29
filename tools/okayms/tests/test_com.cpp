// okay-ms's COM support and its own COM headers for DirectX and Windows audio (CLAUDE.md rule 24e). Each program returns
// 0 when all of its checks hold, or the number of the first check that failed; it is built by okay-cl at /O0, /O1 and
// /O2 and run under Wine.
//
// - com_objects: a program with its own COM-style interfaces (no Windows header at all), an object that implements two
//   of them, and a table of function pointers built by hand in C style. MinGW g++ builds the same text and must agree,
//   so the table layout (the table pointer first, one slot per virtual function in declaration order, a derived
//   interface's slots after its base's) and the calls through it are checked against a second compiler. Also
//   #pragma pack.
// - com_guids, the *_slots programs and com_layouts: okay-ms's own headers only (no g++ half: those headers are not
//   compared with another project's, rule 24e). The identifiers are checked against their text as Microsoft's reference
//   pages print it, the slot of every method the engine calls against a table of slot numbers written by hand, and the
//   structure sizes and offsets against numbers worked out by hand from the members the reference pages list and the
//   x64 alignment rules (each member at a multiple of its own alignment, the structure padded to its largest one).
//   The slot numbers come from the order of each interface's methods in the documented API (the reference pages list
//   them alphabetically, so that order is our knowledge of the documented API, not something a page prints).
// - com_wine_calls: real calls into Wine's ole32, mmdevapi and d3dcompiler_47 DLLs through our headers (Wine implements
//   the same interfaces; this is not Windows).
//
// Written from ISO/IEC 14882 ([class.virtual], [class.mi]), Microsoft's public "x64 calling convention", "__uuidof
// Operator", "uuid (C++)", "pack pragma" and "COM Coding Practices" pages and the reference pages of the interfaces.
// No code from other compilers, SDKs or libraries.

#include "program_check.hpp"

#include <string>

namespace {
using okayms_test::Tally;
const okayms_test::ProgramRun kRun{"com", {}};
const okayms_test::ProgramRun kRunOkay{"com", {}, false, false, true};

// The fake object of the slot programs: its table has 128 entries, entry n sets g_slot to n. A call through an
// interface pointer to it tells which slot the call used. The functions take only `this`: on x64 the caller passes the
// other arguments in registers and its own stack space and cleans up after, so a function that ignores them is safe.
std::string slot_table() {
    std::string s = "static int g_slot = -1;\n";
    for (int i = 0; i < 128; ++i)
        s += "static long long slot_" + std::to_string(i) + "(void* self) { (void)self; g_slot = " + std::to_string(i) +
             "; return 0; }\n";
    s += "typedef long long (*SlotFn)(void*);\nstatic SlotFn g_table[128] = {";
    for (int i = 0; i < 128; ++i) s += (i ? ", slot_" : "slot_") + std::to_string(i);
    s += "};\nstruct FakeObject { SlotFn* table; };\nstatic FakeObject g_fake = {g_table};\n"
         "#define F(T) ((T*)&g_fake)\n"
         "#define AT(id, call, n) g_slot = -1; call; if (g_slot != (n)) return id;\n";
    return s;
}
}  // namespace

// COM-style interfaces with no Windows header: two interfaces on one object (QueryInterface hands out each, with the
// `this` adjustment of the second base, [class.mi]), arguments in registers and on the stack, float and double
// arguments, a structure passed by value and one returned through a pointer the caller passes, and a C-style table built
// by hand called through the C++ interface and the other way round. Then #pragma pack (Microsoft's "pack pragma" page):
// the 18- and 40-byte wave-format shapes, push and pop.
static void com_objects(Tally& tally) {
    std::printf("com_objects\n");
    okayms_test::run_both(kRun, tally, "com_objects", R"OKMS(
struct Guid { unsigned int d1; unsigned short d2; unsigned short d3; unsigned char d4[8]; };
static bool same(const Guid& a, const Guid& b) {
  if (a.d1 != b.d1 || a.d2 != b.d2 || a.d3 != b.d3) return false;
  for (int i = 0; i < 8; ++i) if (a.d4[i] != b.d4[i]) return false;
  return true;
}
static const Guid kUnknown = {0x00000000, 0x0000, 0x0000, {0xC0, 0, 0, 0, 0, 0, 0, 0x46}};
static const Guid kCounter = {0x12345678, 0x9abc, 0xdef0, {1, 2, 3, 4, 5, 6, 7, 8}};
static const Guid kNamer = {0x87654321, 0x0fed, 0xcba9, {8, 7, 6, 5, 4, 3, 2, 1}};
struct Handle { unsigned long long ptr; };
struct Unknown {
  virtual long QueryInterface(const Guid& iid, void** out) = 0;
  virtual unsigned int AddRef() = 0;
  virtual unsigned int Release() = 0;
};
struct Counter : Unknown {
  virtual long Add(int by) = 0;
  virtual int Get() = 0;
  virtual double Mix(float f, double d, int i, float g, long long big, short s) = 0;
  virtual Handle* Start(Handle* result) = 0;
  virtual long Take(Handle h, int k) = 0;
};
struct Namer : Unknown {
  virtual const char* Name() = 0;
  virtual int Length() = 0;
};
class Thing : public Counter, public Namer {
public:
  int refs = 1;
  int value = 0;
  long QueryInterface(const Guid& iid, void** out) {
    if (same(iid, kUnknown) || same(iid, kCounter)) { *out = static_cast<Counter*>(this); AddRef(); return 0; }
    if (same(iid, kNamer)) { *out = static_cast<Namer*>(this); AddRef(); return 0; }
    *out = 0;
    return (long)0x80004002u;
  }
  unsigned int AddRef() { return (unsigned int)++refs; }
  unsigned int Release() { return (unsigned int)--refs; }
  long Add(int by) { value += by; return value; }
  int Get() { return value; }
  double Mix(float f, double d, int i, float g, long long big, short s) { return f + d * 2 + i * 3 + g * 4 + (double)big + s; }
  Handle* Start(Handle* result) { result->ptr = 0x1000u + (unsigned long long)value; return result; }
  long Take(Handle h, int k) { return (long)(h.ptr * 10u) + k; }
  const char* Name() { return "thing"; }
  int Length() { return 5 + value; }
};
// The same interface as a C table: `this` first, then the arguments as written.
struct CounterTable {
  long (*query)(void* self, const Guid& iid, void** out);
  unsigned int (*add_ref)(void* self);
  unsigned int (*release)(void* self);
  long (*add)(void* self, int by);
  int (*get)(void* self);
  double (*mix)(void* self, float f, double d, int i, float g, long long big, short s);
  Handle* (*start)(void* self, Handle* result);
  long (*take)(void* self, Handle h, int k);
};
struct CThing { const CounterTable* table; int value; };
static long c_query(void* self, const Guid& iid, void** out) { *out = same(iid, kCounter) ? self : 0; return *out ? 0 : 1; }
static unsigned int c_add_ref(void* self) { (void)self; return 2; }
static unsigned int c_release(void* self) { (void)self; return 1; }
static long c_add(void* self, int by) { ((CThing*)self)->value += by; return ((CThing*)self)->value; }
static int c_get(void* self) { return ((CThing*)self)->value; }
static double c_mix(void* self, float f, double d, int i, float g, long long big, short s) { (void)self; return f - d + i - g + (double)big - s; }
static Handle* c_start(void* self, Handle* result) { result->ptr = 0x2000u + (unsigned long long)((CThing*)self)->value; return result; }
static long c_take(void* self, Handle h, int k) { (void)self; return (long)h.ptr - k; }
static const CounterTable kTable = {c_query, c_add_ref, c_release, c_add, c_get, c_mix, c_start, c_take};
#pragma pack(push, 1)
struct WaveA { unsigned short tag; unsigned short channels; unsigned int rate; unsigned int bytes; unsigned short align; unsigned short bits; unsigned short extra; };
struct WaveB { WaveA format; union { unsigned short valid; unsigned short per_block; } samples; unsigned int mask; Guid sub; };
#pragma pack(push, 2)
struct Two { char c; int i; double d; };
#pragma pack(pop)
struct One { char c; int i; double d; };
#pragma pack(pop)
struct Natural { char c; int i; double d; };
#pragma pack(4)
struct Four { char c; double d; };
#pragma pack()
struct Eight { char c; double d; };
#define OFF(T, m) ((int)((char*)&((T*)0x1000)->m - (char*)0x1000))
int entry(void) {
  Thing t;
  Counter* c = &t;
  CK(1, c->Add(4) == 4 && c->Add(3) == 7 && c->Get() == 7);
  void* got = 0;
  CK(2, c->QueryInterface(kNamer, &got) == 0 && got != 0 && t.refs == 2);
  Namer* n = (Namer*)got;
  CK(3, (void*)n != (void*)c && n->Length() == 12 && n->Name()[0] == 't');
  CK(4, n->Release() == 1 && n->AddRef() == 2 && c->Release() == 1);
  void* back = 0;
  CK(5, n->QueryInterface(kCounter, &back) == 0 && back == (void*)c);
  CK(6, c->QueryInterface(kUnknown, &back) == 0 && back == (void*)c && t.refs == 3);
  CK(7, c->QueryInterface(kUnknown, &back) == 0 && n->QueryInterface(Guid{1, 2, 3, {0}}, &back) == (long)0x80004002u && back == 0);
  CK(8, c->Mix(1.5f, 2.25, 3, 0.5f, 1000000000000ll, 7) == 1.5 + 4.5 + 9 + 2 + 1000000000000.0 + 7);
  Handle h = {0};
  CK(9, c->Start(&h) == &h && h.ptr == 0x1007u);
  Handle k = {12};
  CK(10, c->Take(k, 5) == 125);
  // The C table called through the C++ interface: slot order and `this`.
  CThing ct = {&kTable, 10};
  Counter* cc = (Counter*)&ct;
  CK(11, cc->Add(5) == 15 && cc->Get() == 15 && cc->AddRef() == 2 && cc->Release() == 1);
  CK(12, cc->Mix(8.0f, 2.0, 3, 1.0f, 100, 4) == 8.0 - 2.0 + 3 - 1.0 + 100 - 4);
  CK(13, cc->Start(&h) == &h && h.ptr == 0x200fu && cc->Take(k, 2) == 10);
  CK(14, cc->QueryInterface(kCounter, &got) == 0 && got == (void*)&ct && cc->QueryInterface(kNamer, &got) == 1);
  // The C++ object's own table read as the C table.
  const CounterTable* tab = *(const CounterTable**)static_cast<Counter*>(&t);
  void* self = static_cast<Counter*>(&t);
  CK(15, tab->add(self, 1) == 8 && tab->get(self) == 8 && tab->take(self, k, 3) == 123);
  CK(16, tab->start(self, &h) == &h && h.ptr == 0x1008u);
  CK(17, sizeof(WaveA) == 18 && OFF(WaveA, rate) == 4 && OFF(WaveA, extra) == 16);
  CK(18, sizeof(WaveB) == 40 && OFF(WaveB, samples) == 18 && OFF(WaveB, mask) == 20 && OFF(WaveB, sub) == 24);
  CK(19, sizeof(Two) == 14 && OFF(Two, i) == 2 && OFF(Two, d) == 6);
  CK(20, sizeof(One) == 13 && OFF(One, i) == 1 && OFF(One, d) == 5);
  CK(21, sizeof(Natural) == 16 && OFF(Natural, d) == 8 && sizeof(Four) == 12 && OFF(Four, d) == 4 && sizeof(Eight) == 16);
  WaveB w;
  w.format.extra = 22;
  w.samples.valid = 16;
  w.mask = 3;
  w.sub.d1 = 1;
  WaveA* a = (WaveA*)&w;
  CK(22, a->extra == 22 && ((unsigned short*)&w)[9] == 16 && *(unsigned int*)((char*)&w + 20) == 3);
  return 0;
}
)OKMS", 0);
}

// __uuidof, __declspec(uuid) and DEFINE_GUID with <initguid.h>, and the identifiers of our headers: each one formatted
// as text must equal the text written here (from the interface's reference page), and __uuidof of the interface (read
// from its __declspec(uuid) string) must equal the IID_ constant (written as numbers).
static void com_guids(Tally& tally) {
    std::printf("com_guids\n");
    const okayms_test::ProgramRun run{"com", {"ole32.dll:CoTaskMemFree"}, false, false, true};
    okayms_test::run_both(run, tally, "com_guids", R"OKMS(
#include <windows.h>
#include <initguid.h>
#include <d3d11.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
DEFINE_GUID(kMine, 0x01020304, 0x0506, 0x0708, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x10);
struct __declspec(uuid("{AABBCCDD-EEFF-0011-2233-445566778899}")) Braced;
static char hex(int v) { return (char)(v < 10 ? '0' + v : 'a' + v - 10); }
static void put(char*& o, unsigned long long v, int digits) { for (int i = digits - 1; i >= 0; --i) *o++ = hex((int)((v >> (i * 4)) & 15)); }
static bool is(const GUID& g, const char* text) {
  char buf[40];
  char* o = buf;
  put(o, g.Data1, 8); *o++ = '-'; put(o, g.Data2, 4); *o++ = '-'; put(o, g.Data3, 4); *o++ = '-';
  put(o, g.Data4[0], 2); put(o, g.Data4[1], 2); *o++ = '-';
  for (int i = 2; i < 8; ++i) put(o, g.Data4[i], 2);
  *o = 0;
  for (int i = 0; i < 36; ++i) {
    char t = text[i];
    if (t >= 'A' && t <= 'F') t = (char)(t - 'A' + 'a');
    if (t != buf[i]) return false;
  }
  return text[36] == 0;
}
int entry(void) {
  CK(1, is(IID_IUnknown, "00000000-0000-0000-C000-000000000046") && IsEqualGUID(__uuidof(IUnknown), IID_IUnknown));
  CK(2, is(kMine, "01020304-0506-0708-090a-0b0c0d0e0f10") && is(__uuidof(Braced), "aabbccdd-eeff-0011-2233-445566778899"));
  IUnknown* p = 0;
  CK(3, IsEqualGUID(__uuidof(p), IID_IUnknown) && &__uuidof(IUnknown) == &__uuidof(IUnknown));
  CK(4, is(IID_ID3D10Blob, "8BA5FB08-5195-40e2-AC58-0D989C3A0102") && IsEqualGUID(__uuidof(ID3DBlob), IID_ID3D10Blob));
  CK(5, is(IID_ID3D11Texture2D, "6f15aaf2-d208-4e89-9ab4-489535d34f9c") && IsEqualGUID(__uuidof(ID3D11Texture2D), IID_ID3D11Texture2D));
  CK(6, is(IID_ID3D11Device, "db6f6ddb-ac77-4e88-8253-819df9bbf140") && IsEqualGUID(__uuidof(ID3D11Device), IID_ID3D11Device));
  CK(7, is(IID_ID3D11DeviceContext, "c0bfa96c-e089-44fb-8eaf-26f8796190da") && IsEqualGUID(__uuidof(ID3D11DeviceContext), IID_ID3D11DeviceContext));
  CK(8, is(IID_ID3D11Resource, "dc8e63f3-d12b-4952-b47b-5e45026a862d") && is(IID_ID3D11Buffer, "48570b85-d1ee-4fcd-a250-eb350722b037"));
  CK(9, is(IID_ID3D11DeviceChild, "1841e5c8-16b0-489b-bcc8-44cfb0d5deae") && IsEqualGUID(__uuidof(ID3D11Resource), IID_ID3D11Resource));
  CK(10, is(IID_ID3D12Device, "189819f1-1db6-4b57-be54-1821339b85f7") && IsEqualGUID(__uuidof(ID3D12Device), IID_ID3D12Device));
  CK(11, is(IID_ID3D12CommandQueue, "0ec870a6-5d7e-4c22-8cfc-5baae07616ed") && IsEqualGUID(__uuidof(ID3D12CommandQueue), IID_ID3D12CommandQueue));
  CK(12, is(IID_ID3D12CommandAllocator, "6102dee4-af59-4b09-b999-b44d73f09b24") && IsEqualGUID(__uuidof(ID3D12CommandAllocator), IID_ID3D12CommandAllocator));
  CK(13, is(IID_ID3D12GraphicsCommandList, "5b160d0f-ac1b-4185-8ba8-b3ae42a5a455") && IsEqualGUID(__uuidof(ID3D12GraphicsCommandList), IID_ID3D12GraphicsCommandList));
  CK(14, is(IID_ID3D12Fence, "0a753dcf-c4d8-4b91-adf6-be5a60d95a76") && IsEqualGUID(__uuidof(ID3D12Fence), IID_ID3D12Fence));
  CK(15, is(IID_ID3D12Resource, "696442be-a72e-4059-bc79-5b5c98040fad") && IsEqualGUID(__uuidof(ID3D12Resource), IID_ID3D12Resource));
  CK(16, is(IID_ID3D12RootSignature, "c54a6b66-72df-4ee8-8be5-a946a1429214") && IsEqualGUID(__uuidof(ID3D12RootSignature), IID_ID3D12RootSignature));
  CK(17, is(IID_ID3D12PipelineState, "765a30f3-f624-4c6f-a828-ace948622445") && IsEqualGUID(__uuidof(ID3D12PipelineState), IID_ID3D12PipelineState));
  CK(18, is(IID_ID3D12DescriptorHeap, "8efb471d-616c-4f49-90f7-127bb763fa51") && IsEqualGUID(__uuidof(ID3D12DescriptorHeap), IID_ID3D12DescriptorHeap));
  CK(19, is(IID_ID3D12CommandList, "7116d91c-e7e4-47ce-b8c6-ec8168f437e5") && IsEqualGUID(__uuidof(ID3D12CommandList), IID_ID3D12CommandList));
  CK(20, is(IID_ID3D12Object, "c4fec28f-7966-4e95-9f94-f431cb56c3b8") && is(IID_ID3D12DeviceChild, "905db94b-a00c-4140-9df5-2b64ca9ea357") &&
         is(IID_ID3D12Pageable, "63ee58fb-1268-4835-86da-f008ce62f0d6") && IsEqualGUID(__uuidof(ID3D12Pageable), IID_ID3D12Pageable));
  CK(21, is(CLSID_MMDeviceEnumerator, "BCDE0395-E52F-467C-8E3D-C4579291692E") && IsEqualGUID(__uuidof(MMDeviceEnumerator), CLSID_MMDeviceEnumerator));
  CK(22, is(IID_IMMDeviceEnumerator, "A95664D2-9614-4F35-A746-DE8DB63617E6") && IsEqualGUID(__uuidof(IMMDeviceEnumerator), IID_IMMDeviceEnumerator));
  CK(23, is(IID_IMMDevice, "D666063F-1587-4E43-81F1-B948E807363F") && IsEqualGUID(__uuidof(IMMDevice), IID_IMMDevice) &&
         is(IID_IMMDeviceCollection, "0BD7A1BE-7A1A-44DB-8397-CC5392387B5E") && IsEqualGUID(__uuidof(IMMDeviceCollection), IID_IMMDeviceCollection));
  CK(24, is(IID_IAudioClient, "1CB9AD4C-DBFA-4c32-B178-C2F568A703B2") && IsEqualGUID(__uuidof(IAudioClient), IID_IAudioClient));
  CK(25, is(IID_IAudioRenderClient, "F294ACFC-3146-4483-A7BF-ADDCA7C260E2") && IsEqualGUID(__uuidof(IAudioRenderClient), IID_IAudioRenderClient));
  CK(26, is(IID_IAudioCaptureClient, "C8ADBD64-E71E-48a0-A4DE-185C395CD317") && IsEqualGUID(__uuidof(IAudioCaptureClient), IID_IAudioCaptureClient));
  CK(27, is(IID_IPropertyStore, "886d8eeb-8cf2-4446-8d02-cdba1dbdcf99") && IsEqualGUID(__uuidof(IPropertyStore), IID_IPropertyStore));
  CK(28, is(PKEY_Device_FriendlyName.fmtid, "a45c254e-df1c-4efd-8020-67d146a850e0") && PKEY_Device_FriendlyName.pid == 14);
  return 0;
}
)OKMS", 0);
}

// The slot of every Direct3D 11 method the engine calls (D3D11Renderer.cpp, RHI/D3D11Device.cpp), and the last slot of
// each table, written by hand.
static void com_d3d11_slots(Tally& tally) {
    std::printf("com_d3d11_slots\n");
    okayms_test::run_both(kRunOkay, tally, "com_d3d11_slots", "#include <windows.h>\n#include <d3d11.h>\n" + slot_table() + R"OKMS(
int entry(void) {
  ID3D11DeviceContext* c = F(ID3D11DeviceContext);
  D3D11_VIEWPORT vp;
  AT(1, c->QueryInterface(IID_IUnknown, 0), 0) AT(2, c->AddRef(), 1) AT(3, c->Release(), 2)
  AT(4, c->GetDevice(0), 3) AT(5, c->SetPrivateDataInterface(IID_IUnknown, 0), 6)
  AT(6, c->VSSetConstantBuffers(0, 0, 0), 7) AT(7, c->PSSetShaderResources(0, 0, 0), 8) AT(8, c->PSSetShader(0, 0, 0), 9)
  AT(9, c->PSSetSamplers(0, 0, 0), 10) AT(10, c->VSSetShader(0, 0, 0), 11) AT(11, c->DrawIndexed(0, 0, 0), 12)
  AT(12, c->Draw(3, 0), 13) AT(13, c->Map(0, 0, D3D11_MAP_READ, 0, 0), 14) AT(14, c->Unmap(0, 0), 15)
  AT(15, c->PSSetConstantBuffers(0, 0, 0), 16) AT(16, c->IASetInputLayout(0), 17) AT(17, c->IASetVertexBuffers(0, 0, 0, 0, 0), 18)
  AT(18, c->IASetIndexBuffer(0, DXGI_FORMAT_R16_UINT, 0), 19) AT(19, c->GSSetShader(0, 0, 0), 23)
  AT(20, c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST), 24) AT(21, c->OMSetRenderTargets(0, 0, 0), 33)
  AT(22, c->OMSetBlendState(0, 0, 0xffffffff), 35) AT(23, c->OMSetDepthStencilState(0, 0), 36) AT(24, c->RSSetState(0), 43)
  AT(25, c->RSSetViewports(1, &vp), 44) AT(26, c->RSSetScissorRects(0, 0), 45) AT(27, c->CopySubresourceRegion(0, 0, 0, 0, 0, 0, 0, 0), 46)
  AT(28, c->CopyResource(0, 0), 47) AT(29, c->UpdateSubresource(0, 0, 0, 0, 0, 0), 48) AT(30, c->ClearRenderTargetView(0, 0), 50)
  AT(31, c->ClearDepthStencilView(0, D3D11_CLEAR_DEPTH, 1.0f, 0), 53) AT(32, c->ResolveSubresource(0, 0, 0, 0, DXGI_FORMAT_UNKNOWN), 57)
  AT(33, c->VSGetConstantBuffers(0, 0, 0), 72) AT(34, c->PSGetShaderResources(0, 0, 0), 73) AT(35, c->PSGetShader(0, 0, 0), 74)
  AT(36, c->PSGetSamplers(0, 0, 0), 75) AT(37, c->VSGetShader(0, 0, 0), 76) AT(38, c->PSGetConstantBuffers(0, 0, 0), 77)
  AT(39, c->IAGetInputLayout(0), 78) AT(40, c->IAGetVertexBuffers(0, 0, 0, 0, 0), 79) AT(41, c->IAGetIndexBuffer(0, 0, 0), 80)
  AT(42, c->GSGetShader(0, 0, 0), 82) AT(43, c->IAGetPrimitiveTopology(0), 83) AT(44, c->OMGetRenderTargets(0, 0, 0), 89)
  AT(45, c->OMGetBlendState(0, 0, 0), 91) AT(46, c->OMGetDepthStencilState(0, 0), 92) AT(47, c->RSGetState(0), 94)
  AT(48, c->RSGetViewports(0, 0), 95) AT(49, c->RSGetScissorRects(0, 0), 96) AT(50, c->ClearState(), 110)
  AT(51, c->Flush(), 111) AT(52, c->FinishCommandList(0, 0), 114)
  ID3D11Device* d = F(ID3D11Device);
  AT(60, d->CreateBuffer(0, 0, 0), 3) AT(61, d->CreateTexture2D(0, 0, 0), 5) AT(62, d->CreateShaderResourceView(0, 0, 0), 7)
  AT(63, d->CreateRenderTargetView(0, 0, 0), 9) AT(64, d->CreateDepthStencilView(0, 0, 0), 10)
  AT(65, d->CreateInputLayout(0, 0, 0, 0, 0), 11) AT(66, d->CreateVertexShader(0, 0, 0, 0), 12)
  AT(67, d->CreatePixelShader(0, 0, 0, 0), 15) AT(68, d->CreateBlendState(0, 0), 20) AT(69, d->CreateDepthStencilState(0, 0), 21)
  AT(70, d->CreateRasterizerState(0, 0), 22) AT(71, d->CreateSamplerState(0, 0), 23)
  AT(72, d->CheckMultisampleQualityLevels(DXGI_FORMAT_R8G8B8A8_UNORM, 4, 0), 30) AT(73, d->GetFeatureLevel(), 37)
  AT(74, d->GetImmediateContext(0), 40) AT(75, d->GetExceptionMode(), 42)
  AT(80, F(ID3D11Texture2D)->GetDesc(0), 10) AT(81, F(ID3D11Buffer)->GetDesc(0), 10) AT(82, F(ID3D11Resource)->GetType(0), 7)
  AT(83, F(ID3D11ShaderResourceView)->GetResource(0), 7) AT(84, F(ID3D11ShaderResourceView)->GetDesc(0), 8)
  AT(85, F(ID3D11RenderTargetView)->GetDesc(0), 8) AT(86, F(ID3D11DepthStencilView)->GetDesc(0), 8)
  AT(87, F(ID3D11SamplerState)->GetDesc(0), 7) AT(88, F(ID3D11BlendState)->GetDesc(0), 7)
  AT(89, F(ID3D11ClassInstance)->GetTypeName(0, 0), 10) AT(90, F(ID3D11ClassInstance)->Release(), 2)
  AT(91, F(ID3DBlob)->GetBufferPointer(), 3) AT(92, F(ID3DBlob)->GetBufferSize(), 4)
  return 0;
}
)OKMS", 0);
}

// The slot of every Direct3D 12 method the engine calls (D3D12Renderer.cpp), and the last slot of each table. A method
// that returns a structure takes the place for it after `this` and returns its address (Microsoft's "x64 calling
// convention" page; d3d12.h): slot 9 of the descriptor heap is a real function here that fills the place.
static void com_d3d12_slots(Tally& tally) {
    std::printf("com_d3d12_slots\n");
    okayms_test::run_both(kRunOkay, tally, "com_d3d12_slots", "#include <windows.h>\n#include <d3d12.h>\n" + slot_table() + R"OKMS(
static D3D12_CPU_DESCRIPTOR_HANDLE* cpu_start(void* self, D3D12_CPU_DESCRIPTOR_HANDLE* result) {
  result->ptr = (SIZE_T)self + 0x40;
  g_slot = 9;
  return result;
}
static LUID* adapter_luid(void* self, LUID* result) { (void)self; result->LowPart = 77; result->HighPart = -3; g_slot = 43; return result; }
int entry(void) {
  D3D12_CPU_DESCRIPTOR_HANDLE h = {0};
  D3D12_GPU_DESCRIPTOR_HANDLE g = {0};
  ID3D12Device* d = F(ID3D12Device);
  AT(1, d->SetName(0), 6) AT(2, d->GetNodeCount(), 7) AT(3, d->CreateCommandQueue(0, IID_ID3D12CommandQueue, 0), 8)
  AT(4, d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_ID3D12CommandAllocator, 0), 9)
  AT(5, d->CreateGraphicsPipelineState(0, IID_ID3D12PipelineState, 0), 10)
  AT(6, d->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, 0, 0, IID_ID3D12GraphicsCommandList, 0), 12)
  AT(7, d->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, 0, 0), 13)
  AT(8, d->CreateDescriptorHeap(0, IID_ID3D12DescriptorHeap, 0), 14)
  AT(9, d->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV), 15)
  AT(10, d->CreateRootSignature(0, 0, 0, IID_ID3D12RootSignature, 0), 16) AT(11, d->CreateShaderResourceView(0, 0, h), 18)
  AT(12, d->CreateRenderTargetView(0, 0, h), 20) AT(13, d->CreateDepthStencilView(0, 0, h), 21)
  AT(14, d->CopyDescriptorsSimple(1, h, h, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV), 24)
  AT(15, d->CreateCommittedResource(0, D3D12_HEAP_FLAG_NONE, 0, D3D12_RESOURCE_STATE_COMMON, 0, IID_ID3D12Resource, 0), 27)
  AT(16, d->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_ID3D12Fence, 0), 36)
  AT(17, d->GetCopyableFootprints(0, 0, 1, 0, 0, 0, 0, 0), 38)
  g_table[43] = (SlotFn)adapter_luid;
  LUID l = {0, 0};
  AT(18, l = d->GetAdapterLuid(), 43)
  CK(19, l.LowPart == 77 && l.HighPart == -3);
  g_table[43] = slot_43;
  ID3D12GraphicsCommandList* c = F(ID3D12GraphicsCommandList);
  D3D12_VIEWPORT vp;
  AT(20, c->GetType(), 8) AT(21, c->Close(), 9) AT(22, c->Reset(0, 0), 10) AT(23, c->DrawInstanced(3, 1, 0, 0), 12)
  AT(24, c->CopyTextureRegion(0, 0, 0, 0, 0, 0), 16) AT(25, c->ResolveSubresource(0, 0, 0, 0, DXGI_FORMAT_UNKNOWN), 19)
  AT(26, c->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST), 20) AT(27, c->RSSetViewports(1, &vp), 21)
  AT(28, c->RSSetScissorRects(0, 0), 22) AT(29, c->SetPipelineState(0), 25) AT(30, c->ResourceBarrier(0, 0), 26)
  AT(31, c->SetDescriptorHeaps(0, 0), 28) AT(32, c->SetGraphicsRootSignature(0), 30)
  AT(33, c->SetGraphicsRootDescriptorTable(1, g), 32) AT(34, c->SetGraphicsRootConstantBufferView(0, 0), 38)
  AT(35, c->IASetVertexBuffers(0, 0, 0), 44) AT(36, c->OMSetRenderTargets(0, 0, FALSE, 0), 46)
  AT(37, c->ClearDepthStencilView(h, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, 0), 47) AT(38, c->ClearRenderTargetView(h, 0, 0, 0), 48)
  AT(39, c->ExecuteIndirect(0, 0, 0, 0, 0, 0), 59)
  ID3D12CommandQueue* q = F(ID3D12CommandQueue);
  AT(40, q->ExecuteCommandLists(0, 0), 10) AT(41, q->Signal(0, 1), 14) AT(42, q->GetDesc(), 18)
  AT(43, F(ID3D12Fence)->GetCompletedValue(), 8) AT(44, F(ID3D12Fence)->SetEventOnCompletion(1, 0), 9)
  AT(45, F(ID3D12CommandAllocator)->Reset(), 8)
  ID3D12Resource* r = F(ID3D12Resource);
  AT(46, r->Map(0, 0, 0), 8) AT(47, r->Unmap(0, 0), 9) AT(48, r->GetDesc(), 10) AT(49, r->GetGPUVirtualAddress(), 11)
  AT(50, r->GetHeapProperties(0, 0), 14) AT(51, r->Release(), 2)
  ID3D12DescriptorHeap* dh = F(ID3D12DescriptorHeap);
  AT(52, dh->GetGPUDescriptorHandleForHeapStart(), 10) AT(53, dh->GetDesc(), 8)
  g_table[9] = (SlotFn)cpu_start;
  AT(54, h = dh->GetCPUDescriptorHandleForHeapStart(), 9)
  CK(55, h.ptr == (SIZE_T)&g_fake + 0x40);
  g_table[9] = slot_9;
  AT(56, F(ID3D12PipelineState)->GetCachedBlob(0), 8) AT(57, F(ID3D12RootSignature)->GetDevice(IID_ID3D12Device, 0), 7)
  return 0;
}
)OKMS", 0);
}

// The slot of every Windows audio method the engine calls (Platform/OwnWin32Audio.cpp), and the last slot of each table.
static void com_audio_slots(Tally& tally) {
    std::printf("com_audio_slots\n");
    okayms_test::run_both(kRunOkay, tally, "com_audio_slots",
                          "#include <windows.h>\n#include <mmdeviceapi.h>\n#include <audioclient.h>\n#include <functiondiscoverykeys_devpkey.h>\n" + slot_table() + R"OKMS(
int entry(void) {
  IMMDeviceEnumerator* e = F(IMMDeviceEnumerator);
  AT(1, e->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, 0), 3) AT(2, e->GetDefaultAudioEndpoint(eRender, eConsole, 0), 4)
  AT(3, e->GetDevice(0, 0), 5) AT(4, e->UnregisterEndpointNotificationCallback(0), 7)
  AT(5, F(IMMDeviceCollection)->GetCount(0), 3) AT(6, F(IMMDeviceCollection)->Item(0, 0), 4)
  IMMDevice* d = F(IMMDevice);
  AT(7, d->Activate(IID_IAudioClient, CLSCTX_ALL, 0, 0), 3) AT(8, d->OpenPropertyStore(STGM_READ, 0), 4) AT(9, d->GetState(0), 6)
  AT(10, F(IPropertyStore)->GetValue(PKEY_Device_FriendlyName, 0), 5) AT(11, F(IPropertyStore)->Commit(), 7)
  IAudioClient* c = F(IAudioClient);
  AT(12, c->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 0, 0, 0, 0), 3) AT(13, c->GetBufferSize(0), 4)
  AT(14, c->GetCurrentPadding(0), 6) AT(15, c->GetMixFormat(0), 8) AT(16, c->Start(), 10) AT(17, c->Stop(), 11)
  AT(18, c->Reset(), 12) AT(19, c->SetEventHandle(0), 13) AT(20, c->GetService(IID_IAudioRenderClient, 0), 14)
  AT(21, F(IAudioRenderClient)->GetBuffer(0, 0), 3) AT(22, F(IAudioRenderClient)->ReleaseBuffer(0, 0), 4)
  IAudioCaptureClient* k = F(IAudioCaptureClient);
  AT(23, k->GetBuffer(0, 0, 0, 0, 0), 3) AT(24, k->ReleaseBuffer(0), 4) AT(25, k->GetNextPacketSize(0), 5)
  return 0;
}
)OKMS", 0);
}

// Sizes and offsets of the structures the engine fills, worked out by hand from the members the reference pages list
// (x64: a member at a multiple of its alignment, the structure padded to its largest member's), and documented values.
static void com_layouts(Tally& tally) {
    std::printf("com_layouts\n");
    okayms_test::run_both(kRunOkay, tally, "com_layouts", R"OKMS(
#include <windows.h>
#include <d3d11.h>
#include <d3d12.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <propidl.h>
#define OFF(T, m) ((int)((char*)&((T*)0x1000)->m - (char*)0x1000))
int entry(void) {
  CK(1, sizeof(D3D11_BUFFER_DESC) == 24 && sizeof(D3D11_TEXTURE2D_DESC) == 44 && OFF(D3D11_TEXTURE2D_DESC, SampleDesc) == 20 &&
        OFF(D3D11_TEXTURE2D_DESC, MiscFlags) == 40);
  CK(2, sizeof(D3D11_SUBRESOURCE_DATA) == 16 && sizeof(D3D11_MAPPED_SUBRESOURCE) == 16 && sizeof(D3D11_BOX) == 24 &&
        sizeof(D3D11_VIEWPORT) == 24);
  CK(3, sizeof(D3D11_INPUT_ELEMENT_DESC) == 32 && OFF(D3D11_INPUT_ELEMENT_DESC, SemanticIndex) == 8 &&
        OFF(D3D11_INPUT_ELEMENT_DESC, InstanceDataStepRate) == 28);
  CK(4, sizeof(D3D11_SAMPLER_DESC) == 52 && OFF(D3D11_SAMPLER_DESC, BorderColor) == 28 && OFF(D3D11_SAMPLER_DESC, MaxLOD) == 48);
  CK(5, sizeof(D3D11_RASTERIZER_DESC) == 40 && sizeof(D3D11_DEPTH_STENCIL_DESC) == 52 && OFF(D3D11_DEPTH_STENCIL_DESC, StencilWriteMask) == 17 &&
        OFF(D3D11_DEPTH_STENCIL_DESC, FrontFace) == 20 && OFF(D3D11_DEPTH_STENCIL_DESC, BackFace) == 36);
  CK(6, sizeof(D3D11_RENDER_TARGET_BLEND_DESC) == 32 && sizeof(D3D11_BLEND_DESC) == 264 && OFF(D3D11_BLEND_DESC, RenderTarget[1].SrcBlend) == 44);
  CK(7, sizeof(D3D11_SHADER_RESOURCE_VIEW_DESC) == 24 && OFF(D3D11_SHADER_RESOURCE_VIEW_DESC, Texture2D.MipLevels) == 12 &&
        sizeof(D3D11_RENDER_TARGET_VIEW_DESC) == 20 && sizeof(D3D11_DEPTH_STENCIL_VIEW_DESC) == 24 &&
        OFF(D3D11_DEPTH_STENCIL_VIEW_DESC, Texture2D.MipSlice) == 12);
  CK(8, sizeof(D3D12_RESOURCE_DESC) == 56 && OFF(D3D12_RESOURCE_DESC, Alignment) == 8 && OFF(D3D12_RESOURCE_DESC, DepthOrArraySize) == 28 &&
        OFF(D3D12_RESOURCE_DESC, Format) == 32 && OFF(D3D12_RESOURCE_DESC, Layout) == 44 && OFF(D3D12_RESOURCE_DESC, Flags) == 48);
  CK(9, sizeof(D3D12_HEAP_PROPERTIES) == 20 && sizeof(D3D12_CLEAR_VALUE) == 20 && OFF(D3D12_CLEAR_VALUE, DepthStencil.Stencil) == 8 &&
        sizeof(D3D12_RANGE) == 16 && sizeof(D3D12_CPU_DESCRIPTOR_HANDLE) == 8);
  CK(10, sizeof(D3D12_PLACED_SUBRESOURCE_FOOTPRINT) == 32 && sizeof(D3D12_TEXTURE_COPY_LOCATION) == 48 &&
         OFF(D3D12_TEXTURE_COPY_LOCATION, PlacedFootprint) == 16 && OFF(D3D12_TEXTURE_COPY_LOCATION, SubresourceIndex) == 16);
  CK(11, sizeof(D3D12_RESOURCE_BARRIER) == 32 && OFF(D3D12_RESOURCE_BARRIER, Transition.pResource) == 8 &&
         OFF(D3D12_RESOURCE_BARRIER, Transition.StateAfter) == 24);
  CK(12, sizeof(D3D12_DESCRIPTOR_RANGE) == 20 && sizeof(D3D12_ROOT_PARAMETER) == 32 && OFF(D3D12_ROOT_PARAMETER, DescriptorTable.pDescriptorRanges) == 16 &&
         OFF(D3D12_ROOT_PARAMETER, ShaderVisibility) == 24);
  CK(13, sizeof(D3D12_STATIC_SAMPLER_DESC) == 52 && sizeof(D3D12_ROOT_SIGNATURE_DESC) == 40 && OFF(D3D12_ROOT_SIGNATURE_DESC, Flags) == 32);
  CK(14, sizeof(D3D12_RENDER_TARGET_BLEND_DESC) == 40 && sizeof(D3D12_BLEND_DESC) == 328 && sizeof(D3D12_RASTERIZER_DESC) == 44 &&
         sizeof(D3D12_DEPTH_STENCIL_DESC) == 52 && sizeof(D3D12_STREAM_OUTPUT_DESC) == 32);
  CK(15, sizeof(D3D12_GRAPHICS_PIPELINE_STATE_DESC) == 656 && OFF(D3D12_GRAPHICS_PIPELINE_STATE_DESC, BlendState) == 120 &&
         OFF(D3D12_GRAPHICS_PIPELINE_STATE_DESC, SampleMask) == 448 && OFF(D3D12_GRAPHICS_PIPELINE_STATE_DESC, InputLayout) == 552 &&
         OFF(D3D12_GRAPHICS_PIPELINE_STATE_DESC, RTVFormats) == 580 && OFF(D3D12_GRAPHICS_PIPELINE_STATE_DESC, SampleDesc) == 616 &&
         OFF(D3D12_GRAPHICS_PIPELINE_STATE_DESC, CachedPSO) == 632 && OFF(D3D12_GRAPHICS_PIPELINE_STATE_DESC, Flags) == 648);
  CK(16, sizeof(D3D12_SHADER_RESOURCE_VIEW_DESC) == 40 && OFF(D3D12_SHADER_RESOURCE_VIEW_DESC, Texture2D) == 16 &&
         sizeof(D3D12_RENDER_TARGET_VIEW_DESC) == 24 && sizeof(D3D12_DEPTH_STENCIL_VIEW_DESC) == 24);
  CK(17, sizeof(D3D12_DESCRIPTOR_HEAP_DESC) == 16 && sizeof(D3D12_COMMAND_QUEUE_DESC) == 16 && sizeof(D3D12_VERTEX_BUFFER_VIEW) == 16 &&
         sizeof(D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS) == 16 && sizeof(D3D12_INPUT_ELEMENT_DESC) == 32);
  CK(18, sizeof(WAVEFORMATEX) == 18 && sizeof(WAVEFORMATEXTENSIBLE) == 40 && OFF(WAVEFORMATEXTENSIBLE, Samples) == 18 &&
         OFF(WAVEFORMATEXTENSIBLE, dwChannelMask) == 20 && OFF(WAVEFORMATEXTENSIBLE, SubFormat) == 24 && OFF(WAVEFORMATEX, cbSize) == 16);
  CK(19, sizeof(PROPVARIANT) == 24 && OFF(PROPVARIANT, pwszVal) == 8 && sizeof(PROPERTYKEY) == 20 && sizeof(GUID) == 16);
  CK(20, D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING == 0x1688 && D3D12_RESOURCE_STATE_GENERIC_READ == 0xAC3 && CLSCTX_ALL == 0x17);
  CK(21, AUDCLNT_E_UNSUPPORTED_FORMAT == (HRESULT)0x88890008 && AUDCLNT_STREAMFLAGS_EVENTCALLBACK == 0x40000 && VT_LPWSTR == 31);
  CK(22, DXGI_FORMAT_R8G8B8A8_UNORM == 28 && DXGI_FORMAT_D24_UNORM_S8_UINT == 45 && DXGI_FORMAT_D32_FLOAT == 40 &&
         DXGI_FORMAT_BC1_UNORM == 71 && DXGI_FORMAT_B8G8R8A8_UNORM == 87 && DXGI_FORMAT_BC7_UNORM_SRGB == 99);
  CK(23, D3D_FEATURE_LEVEL_11_0 == 0xb000 && D3D11_SDK_VERSION == 7 && D3D11_FILTER_ANISOTROPIC == 0x55 &&
         D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT == 0x94 && D3D11_BIND_DEPTH_STENCIL == 0x40 && D3D11_CPU_ACCESS_READ == 0x20000);
  return 0;
}
)OKMS", 0);
}

// Real calls into Wine's DLLs through our headers. D3DCompile compiles a small vertex shader and hands back the code in
// an ID3DBlob (slots 3 and 4; the DXBC container starts with the bytes "DXBC"); a bad shader gives the error text.
// CoCreateInstance makes the device enumerator from its class identifier, which must answer QueryInterface for its own
// identifier and IUnknown's with the same object, and list its render endpoints (Wine without a sound card may list
// none; the count is only checked to be read).
static void com_wine_calls(Tally& tally) {
    std::printf("com_wine_calls\n");
    const okayms_test::ProgramRun run{"com",
                                      {"d3dcompiler_47.dll:D3DCompile", "ole32.dll:CoInitializeEx", "ole32.dll:CoUninitialize",
                                       "ole32.dll:CoCreateInstance"},
                                      false,
                                      false,
                                      true};
    okayms_test::run_both(run, tally, "com_wine_calls", R"OKMS(
#include <windows.h>
#include <d3dcompiler.h>
#include <mmdeviceapi.h>
static const char kShader[] = "float4 main(float3 p : POSITION) : SV_POSITION { return float4(p, 1.0); }";
static const char kBroken[] = "float4 main( : SV_POSITION { return 0; }";
int entry(void) {
  ID3DBlob* code = 0;
  ID3DBlob* err = 0;
  HRESULT hr = D3DCompile(kShader, sizeof(kShader) - 1, "t", 0, 0, "main", "vs_4_0", 0, 0, &code, &err);
  CK(1, SUCCEEDED(hr) && code != 0);
  const unsigned char* bytes = (const unsigned char*)code->GetBufferPointer();
  CK(2, code->GetBufferSize() > 32 && bytes[0] == 'D' && bytes[1] == 'X' && bytes[2] == 'B' && bytes[3] == 'C');
  void* same = 0;
  CK(3, SUCCEEDED(code->QueryInterface(IID_ID3D10Blob, &same)) && same == (void*)code);
  CK(4, code->Release() == 1 && code->Release() == 0);
  if (err) err->Release();
  err = 0;
  code = 0;
  hr = D3DCompile(kBroken, sizeof(kBroken) - 1, "t", 0, 0, "main", "vs_4_0", 0, 0, &code, &err);
  CK(5, FAILED(hr) && code == 0 && err != 0 && err->GetBufferSize() > 0);
  err->Release();
  CK(6, SUCCEEDED(CoInitializeEx(0, COINIT_MULTITHREADED)));
  IMMDeviceEnumerator* en = 0;
  hr = CoCreateInstance(CLSID_MMDeviceEnumerator, 0, CLSCTX_ALL, IID_IMMDeviceEnumerator, (void**)&en);
  CK(7, SUCCEEDED(hr) && en != 0);
  IUnknown* unk = 0;
  IMMDeviceEnumerator* again = 0;
  CK(8, SUCCEEDED(en->QueryInterface(IID_IUnknown, (void**)&unk)) && SUCCEEDED(en->QueryInterface(__uuidof(IMMDeviceEnumerator), (void**)&again)) &&
        again == en);
  unk->Release();
  again->Release();
  IMMDeviceCollection* col = 0;
  hr = en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col);
  UINT n = 12345;
  if (SUCCEEDED(hr) && col) { col->GetCount(&n); col->Release(); }
  CK(9, SUCCEEDED(hr) && n != 12345);
  en->Release();
  CoUninitialize();
  return 0;
}
)OKMS", 0);
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    Tally tally;
    com_objects(tally);
    com_guids(tally);
    com_d3d11_slots(tally);
    com_d3d12_slots(tally);
    com_audio_slots(tally);
    com_layouts(tally);
    com_wine_calls(tally);
    return tally.finish(7);
}
