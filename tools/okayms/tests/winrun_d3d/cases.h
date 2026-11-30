/* The shaders tests/winrun_d3d/compile.c compiles with okay-winrun's D3DCompile and draw.c draws with Wine's
 * Direct3D 11 (tools/okayms/tests/test_winrun_d3d.cpp). Each case: a vertex shader and a pixel shader (entry points
 * VSMain and PSMain in one text), how its vertices come in, and 64 floats of constant buffer b0 (the same data for every
 * case: kConstants in draw.c). Written for these tests from Microsoft's HLSL reference. */
#define LAYOUT_POSITION 0 /* a float3 POSITION vertex buffer: one triangle covering the target */
#define LAYOUT_NONE 1     /* no vertex buffer: the shader makes the triangle from SV_VertexID */

typedef struct {
    const char* name;
    int layout;
    const char* text;
} ShaderCase;

/* dup-allow-begin: HLSL test cases for okay-winrun's own compiler (data the test compiles, not renderer shaders) */
#define FULLSCREEN_VS                                                                        \
    "struct VOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; float4 col : COLOR1; };\n" \
    "VOut VSMain(uint id : SV_VertexID) {\n"                                                   \
    "  VOut o = (VOut)0;\n"                                                                    \
    "  float2 t = float2((id << 1) & 2, id & 2);\n"                                            \
    "  o.pos = float4(t * float2(2, -2) + float2(-1, 1), 0, 1);\n"                             \
    "  o.uv = t;\n"                                                                            \
    "  o.col = float4(t.x * 0.5, t.y * 0.5, 0.25, 1);\n"                                       \
    "  return o;\n"                                                                            \
    "}\n"

static const ShaderCase kCases[] = {
    {"position", LAYOUT_POSITION,
     "float4 VSMain(float3 p : POSITION) : SV_POSITION { return float4(p, 1.0); }\n"
     "float4 PSMain() : SV_Target { return float4(0.2, 0.4, 0.6, 1.0); }\n"},
    {"interpolate", LAYOUT_NONE,
     FULLSCREEN_VS
     "float4 PSMain(VOut i) : SV_Target { return float4(i.col.xy, i.uv.x * 0.25, i.col.w); }\n"},
    {"cbuffer", LAYOUT_NONE,
     FULLSCREEN_VS
     "cbuffer K : register(b0) {\n"
     "  float4x4 M;\n"            /* floats 0-15 */
     "  float4 tint;\n"           /* 16-19 */
     "  float3 dir; float k;\n"   /* 20-23 */
     "  float4 pal[4];\n"         /* 24-39 */
     "  int which; uint bits; float2 pad;\n" /* 40-43 */
     "  row_major float2x3 R;\n"  /* 44-51 (two rows of float3, padded) */
     "};\n"
     "float4 PSMain(VOut i) : SV_Target {\n"
     "  float4 v = mul(float4(i.uv, 0.5, 1), M);\n"
     "  float4 w = mul(M, float4(0.1, 0.2, 0.3, 0.4));\n"
     "  int idx = (int)(i.uv.x * 2) + which;\n"
     "  float4 c = pal[idx & 3] + pal[which];\n"
     "  float2 r = mul(R, float3(1, i.uv.y, 2));\n"
     "  return v * 0.1 + w * 0.01 + c * 0.25 + tint * k + float4(dir * (float)(bits & 3u), 0) + float4(r, 0, 0) * 0.05;\n"
     "}\n"},
    {"texture", LAYOUT_NONE,
     FULLSCREEN_VS
     "Texture2D tex : register(t0);\n"
     "SamplerState pointSampler : register(s0);\n"
     "float4 PSMain(VOut i) : SV_Target {\n"
     "  float4 a = tex.Sample(pointSampler, i.uv * 0.5);\n"
     "  float4 b = tex.SampleLevel(pointSampler, float2(0.75, 0.25), 0);\n"
     "  return a * 0.75 + b.bgra * 0.25;\n"
     "}\n"},
    {"math", LAYOUT_NONE,
     FULLSCREEN_VS
     "float4 PSMain(VOut i) : SV_Target {\n"
     "  float x = i.uv.x * 0.5 + 0.1, y = i.uv.y * 0.5 + 0.2;\n"
     "  float3 n = normalize(float3(x, y, 1));\n"
     "  float3 c = cross(n, float3(0, 1, 0));\n"
     "  float a = dot(n, c) + length(c) * 0.5 + distance(n, float3(0, 0, 1));\n"
     "  float b = lerp(x, y, 0.3) + smoothstep(0.1, 0.9, x) + saturate(y * 3 - 1);\n"
     "  float d = pow(x, 2.2) + exp(-y) + log(1 + x) + exp2(y) * 0.1 + log2(2 + x) * 0.1;\n"
     "  float e = sin(x * 3) * 0.5 + cos(y * 2) * 0.25 + frac(x * 7.5) + floor(y * 4) * 0.1 + ceil(x * 3) * 0.05;\n"
     "  float f = abs(x - 0.5) + sign(y - 0.4) * 0.1 + step(0.3, x) * 0.2 + fmod(x * 10, 3) * 0.1 + sqrt(y) + rsqrt(1 + x);\n"
     "  float g = min(x, y) + max(x * 0.5, y * 0.25) + clamp(x * 2, 0.2, 0.7) + round(y * 3) * 0.1 + trunc(x * 5) * 0.1;\n"
     "  float h = dot(reflect(float3(x, -1, 0), float3(0, 1, 0)), float3(1, 1, 1)) + radians(30) + degrees(0.01);\n"
     "  return float4(a * 0.3 + b * 0.1, d * 0.2 + e * 0.1, f * 0.2 + g * 0.1, h * 0.1 + 0.5);\n"
     "}\n"},
    {"control", LAYOUT_NONE,
     FULLSCREEN_VS
     "float shade(float v) {\n"
     "  if (v < 0.25) return 0.1;\n"
     "  if (v < 0.5) { return 0.3; }\n"
     "  for (int k = 0; k < 4; k++) { if (v < 0.6 + k * 0.1) return 0.5 + k * 0.1; }\n"
     "  return 1.0;\n"
     "}\n"
     "float4 PSMain(VOut i) : SV_Target {\n"
     "  int px = (int)(i.pos.x), py = (int)(i.pos.y);\n"
     "  if (px == 7 && py == 7) discard;\n"
     "  float sum = 0;\n"
     "  for (int j = 0; j < 6; ++j) { if (j == 2) continue; if (j > px) break; sum += j * 0.05; }\n"
     "  int w = 0; while (w < py) { w += 3; }\n"
     "  int q = (px * 7 - 20) / 3, m = (px * 7 - 20) % 3;\n"
     "  uint u = ((uint)px << 4) | (uint)py; u = u ^ 0x5u;\n"
     "  float t = px > py ? 0.25 : (px == py ? 0.5 : 0.75);\n"
     "  bool both = (px & 1) == 1 && !(py > 4) || px == 0;\n"
     "  float r = shade(i.uv.x * 0.5);\n"
     "  int s = px; s += 2; s *= 3; s -= py; s++;\n"
     "  return float4(sum + r * 0.5, (float)w * 0.05 + t * 0.2, (q + 10) * 0.02 + m * 0.05 + (both ? 0.1 : 0.0),"
     " (float)(u & 0xFFu) / 255.0 * 0.5 + s * 0.01);\n"
     "}\n"},
    {"matrix", LAYOUT_NONE,
     FULLSCREEN_VS
     "cbuffer K : register(b0) { float4x4 M; };\n"
     "float4 PSMain(VOut i) : SV_Target {\n"
     "  float3x3 a = float3x3(1, 2, 3, 0, 1, 4, 5, 6, 0) * 0.1;\n"
     "  float3x3 b = (float3x3)M;\n"
     "  float3x3 c = mul(a, b);\n"
     "  float3x3 t = transpose(c);\n"
     "  float3 v = mul(t, float3(i.uv, 1));\n"
     "  float2x2 s = float2x2(i.uv.x, 0.5, 0.25, i.uv.y);\n"
     "  float2 z = mul(float2(1, 2), s) + s[1] + float2(c[2][0], a[1].z);\n"
     "  return float4(v * 0.1, 0) + float4(z * 0.1, 0.5, 1);\n"
     "}\n"},
    {"structs", LAYOUT_NONE,
     "#define SCALE 0.5\n"
     "#define TWICE(x) ((x) * 2)\n"
     "#if defined(SCALE) && SCALE_MISSING == 0\n"
     "#define GOOD 1\n"
     "#else\n"
     "#define GOOD 0\n"
     "#endif\n"
     "struct VOut { float4 pos : SV_Position; nointerpolation int id : BLENDINDICES0; float3 n : NORMAL; };\n"
     "struct Pair { float a; float3 b; };\n"
     "static float gBias = 0.125;\n"
     "static const float kHalf = 0.5;\n"
     "void split(float v, out float lo, inout float hi) { lo = frac(v); hi += floor(v); }\n"
     "Pair make(float x) { Pair p; p.a = x; p.b = float3(x, x * x, kHalf); return p; }\n"
     "VOut VSMain(uint id : SV_VertexID) {\n"
     "  VOut o;\n"
     "  float2 t = float2((id << 1) & 2, id & 2);\n"
     "  o.pos = float4(t * float2(2, -2) + float2(-1, 1), 0, 1);\n"
     "  o.id = (int)id * 10;\n"
     "  o.n = float3(t * SCALE, TWICE(0.125));\n"
     "  return o;\n"
     "}\n"
     "float4 PSMain(VOut i, bool front : SV_IsFrontFace) : SV_Target {\n"
     "  Pair p = make(i.n.x + gBias);\n"
     "  float lo, hi = 1;\n"
     "  split(p.b.y * 5, lo, hi);\n"
     "  gBias = GOOD * 0.25;\n"
     "  return float4(lo, hi * 0.1 + gBias, p.b.z * (front ? 1.0 : 0.5), i.n.z + (float)i.id * 0.01);\n"
     "}\n"},
    {"texload", LAYOUT_NONE,
     FULLSCREEN_VS
     "Texture2D tex : register(t0);\n"
     "SamplerState pointSampler : register(s0);\n"
     "float4 PSMain(VOut i) : SV_Target {\n"
     "  int2 c = int2(i.uv * 1.99);\n"
     "  float4 a = tex.Load(int3(c, 0));\n"
     "  float4 b = tex.Load(int3(0, 0, 0), int2(1, 1));\n"
     "  float4 d = tex.Sample(pointSampler, i.uv * 0.5, int2(1, 0));\n"
     "  return a * 0.5 + b * 0.25 + d * 0.125;\n"
     "}\n"},
    /* Round 5: switch, arrays outside constant buffers, structs in constant buffers, other texture types, #include,
     * overloads by type, $Globals packing. */
    {"switchcase", LAYOUT_NONE,
     FULLSCREEN_VS
     "int pick(int v) { switch (v) { case 0: return 10; case 1: case 2: return 20; default: return 30; } }\n"
     "float4 PSMain(VOut i) : SV_Target {\n"
     "  int sel = (int)(i.uv.x * 4) + (int)(i.uv.y * 2) * 4;\n"
     "  float4 c = 0;\n"
     "  switch (sel) {\n"
     "    case 0: c = float4(1, 0, 0, 1); break;\n"
     "    case 1: case 2: c = float4(0, 1, 0, 1); break;\n"
     "    case 5: { c.r = 0.5; if (i.uv.y > 0.75) { c.g = 0.25; break; } c.b = 0.75; } break;\n"
     "    default: c = float4(0.1, 0.2, 0.3, 0.4); break;\n"
     "  }\n"
     "  uint u = (uint)sel;\n"
     "  switch (u) { case 3u: c.a += 0.5; break; case 7u: c.a -= 0.25; break; }\n"
     "  float acc = 0;\n"
     "  for (int k = 0; k < 4; ++k) { switch (k) { case 1: acc += 0.5; break; case 3: acc += 100; break; default: acc += k; break; } }\n"
     "  return c + float4(pick(sel - 4) * 0.01, acc * 0.001, 0, 0);\n"
     "}\n"},
    {"arrays", LAYOUT_NONE,
     FULLSCREEN_VS
     "static const float2 kPts[3] = { float2(0.1, 0.2), float2(0.3, 0.4), float2(0.5, 0.6) };\n"
     "static float gAcc[4];\n"
     "float4 PSMain(VOut i) : SV_Target {\n"
     "  float w[4] = { 0.5, 0.25, 0.125, 0.0625 };\n"
     "  int n = (int)(i.uv.x * 3);\n"
     "  float3x3 ms[2] = { float3x3(1, 0, 0, 0, 1, 0, 0, 0, 1), float3x3(0.5, 0, 0, 0, 0.5, 0, 0.25, 0, 0.5) };\n"
     "  for (int k = 0; k < 4; ++k) gAcc[k] = w[k] * (k + 1);\n"
     "  w[n] = 1.0;\n"
     "  float s = 0;\n"
     "  for (int j = 0; j < 4; ++j) s += w[j] * gAcc[3 - j];\n"
     "  float3 v = mul(ms[n & 1], float3(i.uv, 1));\n"
     "  return float4(kPts[n], s * 0.1, 1) * 0.5 + float4(v * 0.25, 0);\n"
     "}\n"},
    {"vsarray", LAYOUT_NONE,
     "struct VOut2 { float4 pos : SV_Position; float3 col : COLOR0; };\n"
     "VOut2 VSMain(uint id : SV_VertexID) {\n"
     "  const float2 p[3] = { float2(-1, 1), float2(3, 1), float2(-1, -3) };\n"
     "  const float3 c[3] = { float3(1, 0.2, 0.2), float3(0.2, 1, 0.2), float3(0.2, 0.4, 1) };\n"
     "  VOut2 o;\n"
     "  o.pos = float4(p[(int)id], 0, 1);\n"
     "  o.col = c[(int)id];\n" /* Wine 9.0's compiler stops on an assertion with a uint index into these const arrays */
     "  return o;\n"
     "}\n"
     "float4 PSMain(VOut2 i) : SV_Target { return float4(i.col, 1); }\n"},
    {"cbstruct", LAYOUT_NONE,
     FULLSCREEN_VS
     "struct Light { float3 dir; float power; float4 col; };\n"
     "struct Pair2 { float a; float2 b; };\n"
     "cbuffer K : register(b0) {\n"
     "  float4 head;\n"        /* floats 0-3 */
     "  Light lights[2];\n"    /* 4-11, 12-19 */
     "  Pair2 p;\n"            /* 20, 21-22 */
     "  float tail;\n"         /* 24: a new register after a struct */
     "  Light one;\n"          /* 28-35 */
     "};\n"
     "float4 PSMain(VOut i) : SV_Target {\n"
     "  int idx = (int)(i.uv.x * 2);\n"
     "  Light l = lights[idx & 1];\n"
     "  return head * 0.1 + float4(l.dir, l.power) * 0.2 + l.col * 0.1 + float4(p.a, p.b, tail) + one.col * 0.05 +\n"
     "         float4(lights[1].dir, 0) * 0.1;\n"
     "}\n"},
    {"texkinds", LAYOUT_NONE,
     FULLSCREEN_VS
     "Texture1D t1d : register(t1);\n"
     "Texture2DArray t2a : register(t2);\n"
     "Texture3D t3d : register(t3);\n"
     "TextureCube tc : register(t4);\n"
     "Texture2D<uint4> tu : register(t5);\n"
     "SamplerState pointSampler : register(s0);\n"
     "float4 PSMain(VOut i) : SV_Target {\n"
     "  float4 a = t1d.Sample(pointSampler, i.uv.x);\n"
     "  float4 b = t2a.Sample(pointSampler, float3(i.uv, i.uv.y > 0.5 ? 1 : 0));\n"
     "  float4 c = t3d.SampleLevel(pointSampler, float3(i.uv, 0.75), 0);\n"
     "  float4 d = tc.Sample(pointSampler, float3(i.uv.x * 2 - 1, 1, i.uv.y * 2 - 1));\n"
     "  uint4 e = tu.Load(int3(int2(i.uv * 2), 0));\n"
     "  float4 f = t1d.Load(int2(3, 0)) + t2a.Load(int4(1, 0, 1, 0)) + t3d.Load(int4(1, 1, 1, 0));\n"
     "  return a * 0.1 + b * 0.1 + c * 0.1 + d * 0.1 + float4(e) / 255.0 * 0.1 + f * 0.05;\n"
     "}\n"},
    {"texquery", LAYOUT_NONE,
     FULLSCREEN_VS
     "Texture1D t1d : register(t1);\n"
     "Texture2DArray t2a : register(t2);\n"
     "Texture3D t3d : register(t3);\n"
     "SamplerState pointSampler : register(s0);\n"
     "float4 PSMain(VOut i) : SV_Target {\n"
     "  uint w, h, el, lv;\n"
     "  t2a.GetDimensions(0, w, h, el, lv);\n"
     "  float fw, fh, fd;\n"
     "  t3d.GetDimensions(fw, fh, fd);\n"
     "  float4 g = t2a.SampleBias(pointSampler, float3(i.uv, 1), 0.5) + t1d.SampleGrad(pointSampler, i.uv.x, 0.01, 0.01);\n"
     "  return float4(w, h, el, lv) * 0.01 + float4(fw, fh, fd, 0) * 0.02 + g * 0.05;\n"
     "}\n"},
    {"include", LAYOUT_NONE,
     "#include \"okay_inc.hlsli\"\n"
     FULLSCREEN_VS
     "float4 PSMain(VOut i) : SV_Target { return IncColor(i.uv); }\n"},
    {"overload", LAYOUT_NONE,
     FULLSCREEN_VS
     "float f(float x) { return x * 2; }\n"
     "float2 f(float2 x) { return x * 3; }\n"
     "float3 f(float3 x) { return x * 4; }\n"
     "int f(int x) { return x + 1; }\n"
     "float4 PSMain(VOut i) : SV_Target { return float4(f(i.uv) * 0.25, f(i.uv.x) * 0.25, f(2) * 0.1); }\n"},
    {"globals", LAYOUT_NONE,
     FULLSCREEN_VS
     "float gA;\n"   /* float 0 of b0 ($Globals takes the lowest free register) */
     "float gB;\n"   /* 1 */
     "float2 gC;\n"  /* 2-3 */
     "float4 gD;\n"  /* 4-7 */
     "float4 PSMain(VOut i) : SV_Target { return float4(gA, gB, gC) + gD * i.uv.x; }\n"},
    /* Wine's compiler has no inverse trigonometry: the test compares this one with the values it works out itself
     * (pixel centre uv = ((x + 0.5) / 8, (y + 0.5) / 8)). */
    {"trig", LAYOUT_NONE,
     FULLSCREEN_VS
     "float4 PSMain(VOut i) : SV_Target {\n"
     "  float x = i.uv.x * 2 - 1, y = i.uv.y * 2 - 1;\n"
     "  return float4(acos(x) * 0.25, asin(y) * 0.25 + 0.5, atan(x * 3) * 0.25 + 0.5, atan2(y, x) * 0.1 + 0.5);\n"
     "}\n"},
};
/* dup-allow-end */
/* The files the "include" case includes (compile.c's ID3DInclude hands them out). */
#define INCLUDE_A "#include <okay_inc2.hlsli>\nfloat4 IncColor(float2 uv) { return float4(uv, INC_K, 1); }\n"
#define INCLUDE_B "#define INC_K 0.375\n"
#define CASE_COUNT ((int)(sizeof(kCases) / sizeof(kCases[0])))
