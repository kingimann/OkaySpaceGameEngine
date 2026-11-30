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
OkaySurface okaySurface(float2 ok_uv, float3 ok_pos, float3 ok_view, float3 ok_vcol, float ok_time, float3 i_albedo, float3 i_emission, float i_alpha, float3 i_normal, float i_metallic, float i_specular, float i_shininess, constant float4* okp) {
  const float3 okp_rimColor = okp[0].xyz;
  const float okp_power = okp[1].x;
  const float okp_strength = okp[2].x;
  const float okp_pulse = okp[3].x;
  OkaySurface s;
  s.albedo = i_albedo; s.emission = i_emission; s.alpha = i_alpha; s.normal = i_normal;
  s.metallic = i_metallic; s.specular = i_specular; s.shininess = i_shininess;
  float l_facing = saturate(dot(s.normal, ok_view));
  float l_rim = pow((1.0 - l_facing), okp_power);
  float l_beat = (0.75 + (0.25 * sin((ok_time * okp_pulse))));
  s.emission = (okp_rimColor * ((l_rim * okp_strength) * l_beat));
  s.albedo = (s.albedo * 0.600000024);
  s.specular = 0.600000024;
  s.shininess = 48.0;
  return s;
}
