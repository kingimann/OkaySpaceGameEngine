#pragma once
// OkayShader sources shared by the shader tests (test_okayshader_msl.cpp: the MSL goldens; test_okayshader_spirv.cpp:
// the SPIR-V checks), one copy (rule 19c).

namespace okayshadertest {

// Every built-in function, a loop, if / else, a swizzle store, bools and the ternary operator.
inline const char* const kEverything =
    "shader \"Everything\";\n"
    "mode unlit;\n"
    "property float k = 0.5;\n"
    "property vec4 tint = vec4(1.0, 0.5, 0.25, 1.0);\n"
    "texture a;\n"
    "texture b;\n"
    "surface {\n"
    "    float s = sin(uv.x) + cos(uv.y) + tan(k) + asin(0.5) + acos(0.5) + atan(k);\n"
    "    s += exp(k) + log(2.0) + exp2(k) + log2(4.0) + sqrt(4.0) + abs(-k) + sign(-k);\n"
    "    s += floor(k) + ceil(k) + fract(1.5) + saturate(2.0) + radians(90.0) + degrees(1.0);\n"
    "    vec3 n = normalize(position) + reflect(view, normal) + cross(view, normal);\n"
    "    s += atan2(1.0, k) + pow(2.0, k) + min(k, 1.0) + max(k, 0.0) + mod(5.0, 3.0) + step(0.5, k);\n"
    "    vec2 c = clamp(uv, 0.2, 0.8) + mix(uv, vec2(1.0), k) + smoothstep(0.0, 1.0, uv);\n"
    "    s += length(n) + distance(position, view) + dot(n, normal) + luminance(vcolor);\n"
    "    s += noise(uv) + noise(position) + hash(uv) + hash(position);\n"
    "    vec4 t = sample(a, c) + sample(b, uv) * tint;\n"
    "    bool lit = s > 1.0 && t.a >= 0.0 || !(k == 0.0);\n"
    "    for i in 0..4 { s += i * 0.25; }\n"
    "    if (lit) { albedo = t.rgb; } else { albedo = vec3(s); }\n"
    "    albedo.xy = c * (lit ? 1.0 : 0.5);\n"
    "    alpha = t.a;\n"
    "    emission = vcolor * k;\n"
    "    if (s < -100.0) { discard; }\n"
    "}\n";

} // namespace okayshadertest
