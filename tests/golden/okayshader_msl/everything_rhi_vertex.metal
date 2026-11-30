struct SurfaceU { float4x4 uMVP; float4x4 uModel; float uOkTime; float3 uEye; float4 okProps[2]; };
struct VOut { float4 pos [[position]]; float3 vWorld; float3 vN; float2 vUV; float3 vCol; };
struct VIn { float3 aPos [[attribute(0)]]; float3 aNormal [[attribute(1)]]; float2 aUV [[attribute(2)]]; float3 aColor [[attribute(3)]]; };
vertex VOut rhiVertex(VIn i [[stage_in]], constant SurfaceU& u [[buffer(0)]]) {
  VOut o;
  o.vWorld = (u.uModel * float4(i.aPos, 1.0)).xyz; o.vN = (u.uModel * float4(i.aNormal, 0.0)).xyz; o.vUV = i.aUV; o.vCol = i.aColor;
  o.pos = rhiClip(u.uMVP * float4(i.aPos, 1.0));
  return o;
}
