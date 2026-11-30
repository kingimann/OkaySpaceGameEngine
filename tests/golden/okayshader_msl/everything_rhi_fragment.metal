struct SurfaceU { float4x4 uMVP; float4x4 uModel; float uOkTime; float3 uEye; float4 okProps[2]; };
struct VOut { float4 pos [[position]]; float3 vWorld; float3 vN; float2 vUV; float3 vCol; };
// generated from an .okayshader file
float ok_mod(float a, float b) { return a - b * floor(a / b); }
float ok_smooth(float a, float b, float x) { float t = clamp((x - a) / (b - a), float(0.0), float(1.0)); return t * t * (3.0 - 2.0 * t); }
float ok_norm(float v) { float l = length(v); return l > 1e-20 ? v / l : v * 0.0; }
float2 ok_mod(float2 a, float2 b) { return a - b * floor(a / b); }
float2 ok_smooth(float2 a, float2 b, float2 x) { float2 t = clamp((x - a) / (b - a), float2(0.0), float2(1.0)); return t * t * (3.0 - 2.0 * t); }
float2 ok_norm(float2 v) { float l = length(v); return l > 1e-20 ? v / l : v * 0.0; }
float3 ok_mod(float3 a, float3 b) { return a - b * floor(a / b); }
float3 ok_smooth(float3 a, float3 b, float3 x) { float3 t = clamp((x - a) / (b - a), float3(0.0), float3(1.0)); return t * t * (3.0 - 2.0 * t); }
float3 ok_norm(float3 v) { float l = length(v); return l > 1e-20 ? v / l : v * 0.0; }
float4 ok_mod(float4 a, float4 b) { return a - b * floor(a / b); }
float4 ok_smooth(float4 a, float4 b, float4 x) { float4 t = clamp((x - a) / (b - a), float4(0.0), float4(1.0)); return t * t * (3.0 - 2.0 * t); }
float4 ok_norm(float4 v) { float l = length(v); return l > 1e-20 ? v / l : v * 0.0; }
float ok_perm(float x) { return ok_mod((x * 29.0 + 7.0) * x, 251.0); }
float ok_cell2(float2 c) { c = ok_mod(c, float2(251.0, 251.0)); return ok_perm(ok_perm(c.x) + c.y); }
float ok_cell3(float3 c) { c = ok_mod(c, float3(251.0, 251.0, 251.0)); return ok_perm(ok_perm(ok_perm(c.x) + c.y) + c.z); }
float ok_hash2(float2 p) { return ok_cell2(floor(p)) / 251.0; }
float ok_hash3(float3 p) { return ok_cell3(floor(p)) / 251.0; }
float ok_lerp1(float a, float b, float t) { return a + (b - a) * t; }
float ok_noise2(float2 p) { float2 i = floor(p); float2 f = p - i; float2 u = f * f * (3.0 - 2.0 * f);
  float a = ok_cell2(i); float b = ok_cell2(i + float2(1.0, 0.0));
  float c = ok_cell2(i + float2(0.0, 1.0)); float d = ok_cell2(i + float2(1.0, 1.0));
  return ok_lerp1(ok_lerp1(a, b, u.x), ok_lerp1(c, d, u.x), u.y) / 251.0; }
float ok_noise3(float3 p) { float3 i = floor(p); float3 f = p - i; float3 u = f * f * (3.0 - 2.0 * f);
  float a = ok_cell3(i); float b = ok_cell3(i + float3(1.0, 0.0, 0.0));
  float c = ok_cell3(i + float3(0.0, 1.0, 0.0)); float d = ok_cell3(i + float3(1.0, 1.0, 0.0));
  float e = ok_cell3(i + float3(0.0, 0.0, 1.0)); float f1 = ok_cell3(i + float3(1.0, 0.0, 1.0));
  float g = ok_cell3(i + float3(0.0, 1.0, 1.0)); float h = ok_cell3(i + float3(1.0, 1.0, 1.0));
  float lo = ok_lerp1(ok_lerp1(a, b, u.x), ok_lerp1(c, d, u.x), u.y);
  float hi = ok_lerp1(ok_lerp1(e, f1, u.x), ok_lerp1(g, h, u.x), u.y);
  return ok_lerp1(lo, hi, u.z) / 251.0; }
struct OkaySurface { float3 albedo; float3 emission; float alpha; float3 normal; float metallic; float specular; float shininess; };
OkaySurface okaySurface(float2 ok_uv, float3 ok_pos, float3 ok_view, float3 ok_vcol, float ok_time, float3 i_albedo, float3 i_emission, float i_alpha, float3 i_normal, float i_metallic, float i_specular, float i_shininess, constant float4* okp, texture2d<float> okt_a, texture2d<float> okt_b, sampler uSamp) {
  const float okp_k = okp[0].x;
  const float4 okp_tint = okp[1].xyzw;
  OkaySurface s;
  s.albedo = i_albedo; s.emission = i_emission; s.alpha = i_alpha; s.normal = i_normal;
  s.metallic = i_metallic; s.specular = i_specular; s.shininess = i_shininess;
  float l_s = (((((sin(ok_uv.x) + cos(ok_uv.y)) + tan(okp_k)) + asin(0.5)) + acos(0.5)) + atan(okp_k));
  l_s += ((((((exp(okp_k) + log(2.0)) + exp2(okp_k)) + log2(4.0)) + sqrt(4.0)) + abs((-okp_k))) + sign((-okp_k)));
  l_s += (((((floor(okp_k) + ceil(okp_k)) + fract(1.5)) + saturate(2.0)) + (90.0 * 0.0174532925)) + (1.0 * 57.2957795));
  float3 l_n = ((ok_norm(ok_pos) + reflect(ok_view, s.normal)) + cross(ok_view, s.normal));
  l_s += (((((atan2(1.0, okp_k) + pow(2.0, okp_k)) + min(okp_k, 1.0)) + max(okp_k, 0.0)) + ok_mod(5.0, 3.0)) + step(0.5, okp_k));
  float2 l_c = ((clamp(ok_uv, float2(0.200000003), float2(0.800000012)) + mix(ok_uv, float2(1.0), float2(okp_k))) + ok_smooth(float2(0.0), float2(1.0), ok_uv));
  l_s += (((length(l_n) + distance(ok_pos, ok_view)) + dot(l_n, s.normal)) + dot(ok_vcol, float3(0.2126, 0.7152, 0.0722)));
  l_s += (((ok_noise2(ok_uv) + ok_noise3(ok_pos)) + ok_hash2(ok_uv)) + ok_hash3(ok_pos));
  float4 l_t = (okt_a.sample(uSamp, l_c) + (okt_b.sample(uSamp, ok_uv) * okp_tint));
  bool l_lit = (((l_s > 1.0) && (l_t.w >= 0.0)) || (!(okp_k == 0.0)));
  for (int li0 = 0; li0 < 4; li0++) {
    float l_i = float(li0);
    {
      l_s += (l_i * 0.25);
    }
  }
  if (l_lit)
  {
    s.albedo = l_t.xyz;
  }
  else
  {
    s.albedo = float3(l_s);
  }
  s.albedo.xy = (l_c * (l_lit ? 1.0 : 0.5));
  s.alpha = l_t.w;
  s.emission = (ok_vcol * okp_k);
  if ((l_s < (-100.0)))
  {
    discard_fragment();
  }
  return s;
}
fragment float4 rhiFragment(VOut i [[stage_in]], constant SurfaceU& u [[buffer(0)]], texture2d<float> okt_a [[texture(0)]], sampler okS0 [[sampler(0)]], texture2d<float> okt_b [[texture(1)]], sampler okS1 [[sampler(1)]]) {
  float3 V = u.uEye - i.vWorld; float lv = length(V); V = lv > 1e-20 ? V / lv : float3(0.0, 0.0, 1.0);
  float3 N = i.vN; float ln = length(N); N = ln > 1e-20 ? N / ln : float3(0.0, 1.0, 0.0);
  OkaySurface s = okaySurface(i.vUV, i.vWorld, V, i.vCol, u.uOkTime, float3(1.0), float3(0.0), 1.0, N, 0.0, 0.0, 16.0, u.okProps, okt_a, okt_b, okS0);
  return float4(s.albedo + s.emission, s.alpha);
}
