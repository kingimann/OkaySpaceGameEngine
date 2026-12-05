// ---------------------------------------------------------------------------------------------------------------------
// OkayRenderer's scene programs: the lit material and the shadow depth pass, in GLSL 4.30 and HLSL 5 with the same maths
// (docs/rendering/okay_renderer.md, "The scene material").
//
// The material is the engine's own standard material as the OpenGL renderer draws it (GLRendererShaders.cpp kFrag, itself
// mirroring okay::Lighting and okay::ShadowMath): rewritten here for OkayRenderer's uniform blocks (vec4 arrays) and
// both languages. Not ported yet (listed in the doc): normal / gloss / AO / metal-roughness / emission maps, the
// non-standard shading modes (toon, gradient, fresnel, iridescent, hologram, posterize, velvet), custom .okayshader
// surfaces, rectangle area lights, light masks, spot / point light shadow tiles and ground contact shadows.
//
// Uniform blocks (all vec4 / mat4, so they map 1:1 onto a Direct3D constant buffer):
//   u_mvp, u_object          the object
//   u_frame[4]   [0] depth scale, depth bias, shadow v sign, linear out (1: the HDR post chain tones it)   [1] eye.xyz, filmic (1/0)
//                [2] ambient sky.rgb, sky reflection on          [3] ambient ground.rgb, light count
//   u_sky[3]     top, horizon, bottom (sky colours for reflections)
//   u_fog[3]     [0] colour.rgb, on   [1] start, end, mode, density   [2] height, falloff
//   u_mat[6]     [0] colour.rgb, alpha   [1] emissive.rgb, unlit   [2] specular, shininess, metallic, reflectivity
//                [3] tiling.xy, offset.xy   [4] has picture, receives shadows   [5] rim colour.rgb, rim strength
//   u_lights[64] 4 per light: [0] pos.xyz, type   [1] dir.xyz, falloff   [2] colour.rgb, range   [3] cos outer, cos inner, is the sun
//   u_shadow[2]  [0] cascades, cascade size, softness, sun strength   [1] sun bias, fade distance, on, sun soft edges
//   u_casVP[4], u_casSphere[4] (centre, radius), u_casTexel (one per cascade)
//   s_albedo (picture), s_shadow (the sun's cascade atlas, depth compare)
// ---------------------------------------------------------------------------------------------------------------------
#include "okay/Render/OkayRenderer/SceneRenderer.hpp"

namespace okay {
namespace okr {

namespace {

// ---- GLSL 4.30 ------------------------------------------------------------------------------------------------------
const char* kGlslVertex = R"(
out vec3 v_world;
out vec3 v_normal;
out vec2 v_uv;
out vec4 v_color;
void main() {
    vec4 wp = u_object * vec4(a_position, 1.0);
    v_world = wp.xyz;
    v_normal = mat3(u_object) * a_normal;
    v_uv = a_texcoord0 * u_mat[3].xy + u_mat[3].zw;
    v_color = a_color0;
    vec4 c = u_mvp * vec4(a_position, 1.0);
    c.z = c.z * u_frame[0].x + c.w * u_frame[0].y;
    gl_Position = c;
}
)";

const char* kGlslFragment = R"(
in vec3 v_world;
in vec3 v_normal;
in vec2 v_uv;
in vec4 v_color;
float softClip(float x) { return x <= 1.0 ? max(x, 0.0) : 1.0 + 0.3 * (1.0 - exp(-(x - 1.0) / 0.3)); }
vec3 aces(vec3 x) { return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0); }
float distFade(float d, float dist) {
    if (dist <= 0.0) return 1.0;
    float st = dist * 0.8;
    if (d <= st) return 1.0;
    if (d >= dist) return 0.0;
    float t = (d - st) / (dist - st);
    return 1.0 - t * t * (3.0 - 2.0 * t);
}
mat2 gRot;
float sunTap(vec2 uv, vec2 o, float z, float ci) {
    float e = 1.0 / u_shadow[0].y;
    vec2 t = clamp(uv + gRot * o, vec2(e), vec2(1.0 - e));
    float v = u_frame[0].z > 0.0 ? t.y : 1.0 - t.y;
    return OKR_SHADOW(s_shadow, vec3((ci + t.x) / u_shadow[0].x, v, z));
}
const vec2 kDisk[12] = vec2[12](vec2(-0.326,-0.406), vec2(-0.840,-0.074), vec2(-0.696, 0.457), vec2(-0.203, 0.621),
                                vec2( 0.962,-0.195), vec2( 0.473,-0.480), vec2( 0.519, 0.767), vec2( 0.185,-0.893),
                                vec2( 0.507, 0.064), vec2( 0.896, 0.412), vec2(-0.322,-0.933), vec2(-0.792,-0.598));
const vec2 kRing[6] = vec2[6](vec2(0.0, 1.0), vec2(0.866, 0.5), vec2(0.866, -0.5), vec2(0.0, -1.0), vec2(-0.866, -0.5), vec2(-0.866, 0.5));
float sunCascade(int i, vec3 wp, vec3 n, vec3 toSun) {
    float tx = u_casTexel[i];
    float c = clamp(dot(n, toSun), 0.0, 1.0);
    float sinT = sqrt(max(1.0 - c * c, 0.0));
    vec3 p = wp + n * (tx * (0.6 + 1.6 * sinT + 0.6 * u_shadow[0].z) * u_shadow[1].x) + toSun * (tx * 0.75 * u_shadow[1].x);
    vec3 q = (u_casVP[i] * vec4(p, 1.0)).xyz * 0.5 + 0.5;
    if (q.z >= 1.0) return 1.0;
    float size = u_shadow[0].y;
    float r0 = u_shadow[0].z / size;
    float ci = float(i);
    float sr = r0 + (1.5 + 4.0 * u_shadow[1].w) / size;
    float bl = 0.0;
    for (int k = 0; k < 6; k++) bl += 1.0 - sunTap(q.xy, kRing[k] * sr, q.z, ci);
    if (bl < 0.05) return 1.0;
    float r = r0 * (1.0 + 2.0 * u_shadow[1].w * (bl / 6.0));
    float s = 0.0;
    for (int k = 0; k < 12; k++) s += sunTap(q.xy, kDisk[k] * r, q.z, ci);
    return s / 12.0;
}
float shadowFactor(vec3 wp, vec3 n, vec3 toSun) {
    int cnt = int(u_shadow[0].x + 0.5);
    for (int i = 0; i < 4; i++) {
        if (i >= cnt) break;
        float d = length(wp - u_casSphere[i].xyz);
        float R = u_casSphere[i].w;
        if (d >= R) continue;
        float s = sunCascade(i, wp, n, toSun);
        float edge = R * 0.82;
        if (d > edge) {
            float f = (d - edge) / (R - edge);
            s = mix(s, (i + 1 < cnt) ? sunCascade(i + 1, wp, n, toSun) : 1.0, f);
        }
        return 1.0 - u_shadow[0].w * distFade(length(wp - u_frame[1].xyz), u_shadow[1].y) * (1.0 - s);
    }
    return 1.0;
}
void main() {
    float alpha = u_mat[0].w;
    vec3 N = normalize(v_normal);
    vec3 base = u_mat[0].rgb * v_color.rgb;
    if (u_mat[4].x > 0.5) base *= OKR_SAMPLE(s_albedo, v_uv).rgb;
    vec3 V = normalize(u_frame[1].xyz - v_world);
    float fz = 1.0 - max(dot(N, V), 0.0);
    bool lin = u_frame[1].w > 0.5;
    if (lin) base = pow(max(base, vec3(0.0)), vec3(2.2));
    vec3 emis = u_mat[1].rgb;
    if (lin) emis = pow(max(emis, vec3(0.0)), vec3(2.2));
    if (u_mat[1].w > 0.5) {
        vec3 uc = base + emis;
        if (lin && u_frame[0].w < 0.5) uc = pow(max(uc, vec3(0.0)), vec3(1.0 / 2.2));
        bgfx_FragColor = vec4(uc, alpha);
        return;
    }
    float specK = u_mat[2].x, shiny = u_mat[2].y, metalK = u_mat[2].z;
    vec3 lit = mix(u_frame[3].rgb, u_frame[2].rgb, clamp(N.y * 0.5 + 0.5, 0.0, 1.0));
    vec3 spec = vec3(0.0);
    {
        float a = 52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))) * 6.2831853;
        float ca = cos(a), sa = sin(a);
        gRot = mat2(ca, sa, -sa, ca);
    }
    vec3 Ns = N;
    int count = int(u_frame[3].w + 0.5);
    float sh = 1.0;
    bool shadowed = u_shadow[1].z > 0.5 && u_mat[4].y > 0.5;
    for (int i = 0; i < 16; i++) {
        if (i >= count) break;
        vec4 L0 = u_lights[i * 4 + 0], L1 = u_lights[i * 4 + 1], L2 = u_lights[i * 4 + 2], L3 = u_lights[i * 4 + 3];
        vec3 ld; float at = 1.0; float wrap = 0.0;
        if (L0.w < 0.5) {
            ld = normalize(-L1.xyz);
        } else {
            vec3 toL = L0.xyz - v_world;
            float d = length(toL);
            ld = toL / max(d, 1e-4);
            float rng = max(L2.w, 1e-4);
            if (L1.w > 0.5) { float dr = d / rng; float win = max(1.0 - dr * dr * dr * dr, 0.0); win *= win; at = win / (1.0 + 8.0 * d * d / (rng * rng)); }
            else { at = max(1.0 - d / rng, 0.0); at *= at; }
            if (L0.w > 2.5) wrap = 0.5;
            else if (L0.w > 1.5) {
                float cs = dot(normalize(L1.xyz), -ld);
                float dn = L3.y - L3.x;
                float sp = dn > 1e-4 ? clamp((cs - L3.x) / dn, 0.0, 1.0) : (cs >= L3.x ? 1.0 : 0.0);
                at *= sp * sp * (3.0 - 2.0 * sp);
            }
        }
        float ndl = max((dot(N, ld) + wrap) / (1.0 + wrap), 0.0);
        if (ndl * at <= 0.0) continue;
        float lsh = 1.0;
        if (L0.w < 0.5 && L3.z > 0.5 && shadowed) { sh = shadowFactor(v_world, Ns, ld); lsh = sh; }
        lit += L2.rgb * ndl * at * lsh;
        if (specK > 0.0) {
            vec3 H = normalize(ld + V);
            spec += L2.rgb * (pow(max(dot(N, H), 0.0), max(shiny, 1.0)) * specK * at * lsh);
        }
    }
    float metal = clamp(metalK, 0.0, 1.0);
    float diffK = 1.0 - 0.9 * metal;
    vec3 f0 = mix(vec3(1.0), base, metal);
    if (!lin) lit = vec3(softClip(lit.x), softClip(lit.y), softClip(lit.z));
    vec3 col = base * lit * diffK;
    vec3 rim = vec3(0.0);
    if (u_mat[5].w > 0.0) rim = u_mat[5].rgb * (fz * fz * fz * u_mat[5].w);
    col += spec * f0 + rim + emis;
    float reflK = max(u_mat[2].w, metal);
    if (reflK > 0.0 && u_frame[2].w > 0.5) {
        float ndv = max(dot(N, V), 0.0);
        vec3 R = reflect(-V, N);
        float ry = clamp(R.y, -1.0, 1.0);
        vec3 env = mix(u_sky[1].rgb, ry >= 0.0 ? u_sky[0].rgb : u_sky[2].rgb, abs(ry));
        if (lin) env = pow(max(env, vec3(0.0)), vec3(2.2));
        float fr2 = 1.0 - ndv; fr2 = fr2 * fr2 * fr2 * fr2 * fr2;
        float kk = reflK + (1.0 - reflK) * fr2;
        col = col * (1.0 - kk) + env * f0 * kk;
    }
    if (u_fog[0].w > 0.5) {
        float fd = length(u_frame[1].xyz - v_world);
        float ff;
        if (u_fog[1].z < 0.5) ff = clamp((fd - u_fog[1].x) / max(u_fog[1].y - u_fog[1].x, 1e-3), 0.0, 1.0);
        else if (u_fog[1].z < 1.5) ff = 1.0 - exp(-u_fog[1].w * fd);
        else {
            float te = exp(-max(u_frame[1].y - u_fog[2].x, 0.0) * u_fog[2].y);
            float tw = exp(-max(v_world.y - u_fog[2].x, 0.0) * u_fog[2].y);
            ff = 1.0 - exp(-u_fog[1].w * fd * 0.5 * (te + tw));
        }
        vec3 fc = u_fog[0].rgb;
        if (lin) fc = pow(max(fc, vec3(0.0)), vec3(2.2));
        col = mix(col, fc, ff);
    }
    if (lin && u_frame[0].w < 0.5) { col = aces(col); col = pow(max(col, vec3(0.0)), vec3(1.0 / 2.2)); }
    bgfx_FragColor = vec4(col, alpha);
}
)";

const char* kGlslShadowVertex = R"(
void main() {
    vec4 c = u_shadowMvp * vec4(a_position, 1.0);
    c.z = c.z * u_frame[0].x + c.w * u_frame[0].y;
    gl_Position = c;
}
)";
const char* kGlslShadowFragment = R"(
void main() { bgfx_FragColor = vec4(0.0); }
)";

// ---- HLSL 5 (the same maths) ----------------------------------------------------------------------------------------
const char* kHlslVertex = R"(
struct VSIn { float3 pos : POSITION; float3 nrm : NORMAL; float2 uv : TEXCOORD0; float4 col : COLOR0; };
struct VSOut { float4 pos : SV_POSITION; float3 world : TEXCOORD0; float3 nrm : TEXCOORD1; float2 uv : TEXCOORD2; float4 col : TEXCOORD3; };
VSOut main(VSIn i) {
    VSOut o;
    float4 wp = mul(u_object, float4(i.pos, 1.0));
    o.world = wp.xyz;
    o.nrm = mul((float3x3)u_object, i.nrm);
    o.uv = i.uv * u_mat[3].xy + u_mat[3].zw;
    o.col = i.col;
    float4 c = mul(u_mvp, float4(i.pos, 1.0));
    c.z = c.z * u_frame[0].x + c.w * u_frame[0].y;
    o.pos = c;
    return o;
}
)";

const char* kHlslFragment = R"(
struct VSOut { float4 pos : SV_POSITION; float3 world : TEXCOORD0; float3 nrm : TEXCOORD1; float2 uv : TEXCOORD2; float4 col : TEXCOORD3; };
float softClip(float x) { return x <= 1.0 ? max(x, 0.0) : 1.0 + 0.3 * (1.0 - exp(-(x - 1.0) / 0.3)); }
float3 aces(float3 x) { return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14)); }
float distFade(float d, float dist) {
    if (dist <= 0.0) return 1.0;
    float st = dist * 0.8;
    if (d <= st) return 1.0;
    if (d >= dist) return 0.0;
    float t = (d - st) / (dist - st);
    return 1.0 - t * t * (3.0 - 2.0 * t);
}
static float2x2 gRot;
float sunTap(float2 uv, float2 o, float z, float ci) {
    float e = 1.0 / u_shadow[0].y;
    float2 t = clamp(uv + mul(gRot, o), float2(e, e), float2(1.0 - e, 1.0 - e));
    float v = u_frame[0].z > 0.0 ? t.y : 1.0 - t.y;
    return OKR_SHADOW(s_shadow, float3((ci + t.x) / u_shadow[0].x, v, z));
}
static const float2 kDisk[12] = { float2(-0.326,-0.406), float2(-0.840,-0.074), float2(-0.696, 0.457), float2(-0.203, 0.621),
                                  float2( 0.962,-0.195), float2( 0.473,-0.480), float2( 0.519, 0.767), float2( 0.185,-0.893),
                                  float2( 0.507, 0.064), float2( 0.896, 0.412), float2(-0.322,-0.933), float2(-0.792,-0.598) };
static const float2 kRing[6] = { float2(0.0, 1.0), float2(0.866, 0.5), float2(0.866, -0.5), float2(0.0, -1.0), float2(-0.866, -0.5), float2(-0.866, 0.5) };
float sunCascade(int i, float3 wp, float3 n, float3 toSun) {
    float tx = u_casTexel[i];
    float c = saturate(dot(n, toSun));
    float sinT = sqrt(max(1.0 - c * c, 0.0));
    float3 p = wp + n * (tx * (0.6 + 1.6 * sinT + 0.6 * u_shadow[0].z) * u_shadow[1].x) + toSun * (tx * 0.75 * u_shadow[1].x);
    float3 q = mul(u_casVP[i], float4(p, 1.0)).xyz * 0.5 + 0.5;
    if (q.z >= 1.0) return 1.0;
    float size = u_shadow[0].y;
    float r0 = u_shadow[0].z / size;
    float ci = (float)i;
    float sr = r0 + (1.5 + 4.0 * u_shadow[1].w) / size;
    float bl = 0.0;
    [unroll] for (int k = 0; k < 6; k++) bl += 1.0 - sunTap(q.xy, kRing[k] * sr, q.z, ci);
    if (bl < 0.05) return 1.0;
    float r = r0 * (1.0 + 2.0 * u_shadow[1].w * (bl / 6.0));
    float s = 0.0;
    [unroll] for (int k2 = 0; k2 < 12; k2++) s += sunTap(q.xy, kDisk[k2] * r, q.z, ci);
    return s / 12.0;
}
float shadowFactor(float3 wp, float3 n, float3 toSun) {
    int cnt = (int)(u_shadow[0].x + 0.5);
    [loop] for (int i = 0; i < 4; i++) {
        if (i >= cnt) break;
        float d = length(wp - u_casSphere[i].xyz);
        float R = u_casSphere[i].w;
        if (d >= R) continue;
        float s = sunCascade(i, wp, n, toSun);
        float edge = R * 0.82;
        if (d > edge) {
            float f = (d - edge) / (R - edge);
            s = lerp(s, (i + 1 < cnt) ? sunCascade(i + 1, wp, n, toSun) : 1.0, f);
        }
        return 1.0 - u_shadow[0].w * distFade(length(wp - u_frame[1].xyz), u_shadow[1].y) * (1.0 - s);
    }
    return 1.0;
}
float4 main(VSOut i) : SV_Target {
    float alpha = u_mat[0].w;
    float3 N = normalize(i.nrm);
    float3 base = u_mat[0].rgb * i.col.rgb;
    if (u_mat[4].x > 0.5) base *= OKR_SAMPLE(s_albedo, i.uv).rgb;
    float3 V = normalize(u_frame[1].xyz - i.world);
    float fz = 1.0 - max(dot(N, V), 0.0);
    bool lin = u_frame[1].w > 0.5;
    if (lin) base = pow(max(base, 0.0), 2.2);
    float3 emis = u_mat[1].rgb;
    if (lin) emis = pow(max(emis, 0.0), 2.2);
    if (u_mat[1].w > 0.5) {
        float3 uc = base + emis;
        if (lin && u_frame[0].w < 0.5) uc = pow(max(uc, 0.0), 1.0 / 2.2);
        return float4(uc, alpha);
    }
    float specK = u_mat[2].x, shiny = u_mat[2].y, metalK = u_mat[2].z;
    float3 lit = lerp(u_frame[3].rgb, u_frame[2].rgb, saturate(N.y * 0.5 + 0.5));
    float3 spec = 0.0;
    {
        float a = 52.9829189 * frac(dot(i.pos.xy, float2(0.06711056, 0.00583715))) * 6.2831853;
        float ca = cos(a), sa = sin(a);
        gRot = float2x2(ca, -sa, sa, ca);
    }
    int count = (int)(u_frame[3].w + 0.5);
    bool shadowed = u_shadow[1].z > 0.5 && u_mat[4].y > 0.5;
    [loop] for (int li = 0; li < 16; li++) {
        if (li >= count) break;
        float4 L0 = u_lights[li * 4 + 0], L1 = u_lights[li * 4 + 1], L2 = u_lights[li * 4 + 2], L3 = u_lights[li * 4 + 3];
        float3 ld; float at = 1.0; float wrap = 0.0;
        if (L0.w < 0.5) {
            ld = normalize(-L1.xyz);
        } else {
            float3 toL = L0.xyz - i.world;
            float d = length(toL);
            ld = toL / max(d, 1e-4);
            float rng = max(L2.w, 1e-4);
            if (L1.w > 0.5) { float dr = d / rng; float win = max(1.0 - dr * dr * dr * dr, 0.0); win *= win; at = win / (1.0 + 8.0 * d * d / (rng * rng)); }
            else { at = max(1.0 - d / rng, 0.0); at *= at; }
            if (L0.w > 2.5) wrap = 0.5;
            else if (L0.w > 1.5) {
                float cs = dot(normalize(L1.xyz), -ld);
                float dn = L3.y - L3.x;
                float sp = dn > 1e-4 ? saturate((cs - L3.x) / dn) : (cs >= L3.x ? 1.0 : 0.0);
                at *= sp * sp * (3.0 - 2.0 * sp);
            }
        }
        float ndl = max((dot(N, ld) + wrap) / (1.0 + wrap), 0.0);
        if (ndl * at <= 0.0) continue;
        float lsh = 1.0;
        if (L0.w < 0.5 && L3.z > 0.5 && shadowed) lsh = shadowFactor(i.world, N, ld);
        lit += L2.rgb * ndl * at * lsh;
        if (specK > 0.0) {
            float3 H = normalize(ld + V);
            spec += L2.rgb * (pow(max(dot(N, H), 0.0), max(shiny, 1.0)) * specK * at * lsh);
        }
    }
    float metal = saturate(metalK);
    float diffK = 1.0 - 0.9 * metal;
    float3 f0 = lerp(float3(1.0, 1.0, 1.0), base, metal);
    if (!lin) lit = float3(softClip(lit.x), softClip(lit.y), softClip(lit.z));
    float3 col = base * lit * diffK;
    float3 rim = 0.0;
    if (u_mat[5].w > 0.0) rim = u_mat[5].rgb * (fz * fz * fz * u_mat[5].w);
    col += spec * f0 + rim + emis;
    float reflK = max(u_mat[2].w, metal);
    if (reflK > 0.0 && u_frame[2].w > 0.5) {
        float ndv = max(dot(N, V), 0.0);
        float3 R = reflect(-V, N);
        float ry = clamp(R.y, -1.0, 1.0);
        float3 env = lerp(u_sky[1].rgb, ry >= 0.0 ? u_sky[0].rgb : u_sky[2].rgb, abs(ry));
        if (lin) env = pow(max(env, 0.0), 2.2);
        float fr2 = 1.0 - ndv; fr2 = fr2 * fr2 * fr2 * fr2 * fr2;
        float kk = reflK + (1.0 - reflK) * fr2;
        col = col * (1.0 - kk) + env * f0 * kk;
    }
    if (u_fog[0].w > 0.5) {
        float fd = length(u_frame[1].xyz - i.world);
        float ff;
        if (u_fog[1].z < 0.5) ff = saturate((fd - u_fog[1].x) / max(u_fog[1].y - u_fog[1].x, 1e-3));
        else if (u_fog[1].z < 1.5) ff = 1.0 - exp(-u_fog[1].w * fd);
        else {
            float te = exp(-max(u_frame[1].y - u_fog[2].x, 0.0) * u_fog[2].y);
            float tw = exp(-max(i.world.y - u_fog[2].x, 0.0) * u_fog[2].y);
            ff = 1.0 - exp(-u_fog[1].w * fd * 0.5 * (te + tw));
        }
        float3 fc = u_fog[0].rgb;
        if (lin) fc = pow(max(fc, 0.0), 2.2);
        col = lerp(col, fc, ff);
    }
    if (lin && u_frame[0].w < 0.5) { col = aces(col); col = pow(max(col, 0.0), 1.0 / 2.2); }
    return float4(col, alpha);
}
)";

const char* kHlslShadowVertex = R"(
float4 main(float3 pos : POSITION) : SV_POSITION {
    float4 c = mul(u_shadowMvp, float4(pos, 1.0));
    c.z = c.z * u_frame[0].x + c.w * u_frame[0].y;
    return c;
}
)";
const char* kHlslShadowFragment = R"(
float4 main() : SV_Target { return float4(0.0, 0.0, 0.0, 0.0); }
)";

} // namespace

VertexLayout SceneVertexLayout() {
    VertexLayout l;
    l.Add(Attrib::Position, 3).Add(Attrib::Normal, 3).Add(Attrib::TexCoord0, 2).Add(Attrib::Color0, 4);
    return l;
}

ProgramDesc SceneProgramDesc() {
    ProgramDesc d;
    d.name = "okr_scene";
    d.attribs = {Attrib::Position, Attrib::Normal, Attrib::TexCoord0, Attrib::Color0};
    d.uniforms = {
        {"u_mvp", UniformType::Mat4, 1},     {"u_object", UniformType::Mat4, 1},
        {"u_frame", UniformType::Vec4, 4},   {"u_sky", UniformType::Vec4, 3},
        {"u_fog", UniformType::Vec4, 3},     {"u_mat", UniformType::Vec4, 6},
        {"u_lights", UniformType::Vec4, 64}, {"u_shadow", UniformType::Vec4, 2},
        {"u_casVP", UniformType::Mat4, 4},   {"u_casSphere", UniformType::Vec4, 4},
        {"u_casTexel", UniformType::Vec4, 1},
        {"s_albedo", UniformType::Sampler, 1},        // stage 0
        {"s_shadow", UniformType::ShadowSampler, 1},  // stage 1
    };
    d.sources.push_back({ShaderLanguage::Glsl430, kGlslVertex, kGlslFragment});
    d.sources.push_back({ShaderLanguage::Hlsl5, kHlslVertex, kHlslFragment});
    return d;
}

ProgramDesc ShadowProgramDesc() {
    ProgramDesc d;
    d.name = "okr_shadow_depth";
    d.attribs = {Attrib::Position};   // reads the position of the scene's own vertex buffers
    d.uniforms = {{"u_shadowMvp", UniformType::Mat4, 1}, {"u_frame", UniformType::Vec4, 4}};
    d.sources.push_back({ShaderLanguage::Glsl430, kGlslShadowVertex, kGlslShadowFragment});
    d.sources.push_back({ShaderLanguage::Hlsl5, kHlslShadowVertex, kHlslShadowFragment});
    return d;
}

} // namespace okr
} // namespace okay
