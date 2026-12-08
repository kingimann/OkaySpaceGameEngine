#pragma once
// pad_remap.okay's block and layer as C structs (Entry 332 bytes, Layer 256), and the C++ remap types turned into them:
// shared by okayinput_pad_remap_compare.cpp and okayinput_pad_remap_file_compare.cpp, which include it after
// okayinput/src/PadRemap.cpp. Our own code.
#include <cstdint>

namespace okay_remap_c {
using namespace okay;
struct AxisC { bool hasInner, hasOuter, hasCurve, hasShape; float inner, outer, curve, sensitivity; int32_t shape; };
struct PadOutC { uint8_t kind; uint8_t key; int32_t mouse; };
struct StickOutC { uint8_t kind; uint8_t keys[4]; float speed; };
struct EntryC {
    int32_t target[17];
    bool swapSticks;
    bool invert[4];
    AxisC stick[2], trigger[2];
    PadOutC out[17];
    StickOutC stickOut[2];
};
struct LayerC {
    int32_t hold;
    bool set[17];
    int32_t target[17];
    PadOutC out[17];
    bool stickSet[2];
    StickOutC stick[2];
};
static_assert(sizeof(EntryC) == 332 && sizeof(LayerC) == 256, "pad_remap.okay's Entry and Layer have these layouts");

inline PadOutC OutC(const PadOutput& o) { return PadOutC{(uint8_t)o.kind, (uint8_t)o.key, o.mouse}; }
inline StickOutC StickC(const StickOutput& s) {
    StickOutC c{};
    c.kind = (uint8_t)s.kind;
    for (int k = 0; k < 4; ++k) c.keys[k] = (uint8_t)s.keys[k];
    c.speed = s.speed;
    return c;
}
inline AxisC AxisOf(const RemapAxisShape& a) {
    return AxisC{a.hasInner, a.hasOuter, a.hasCurve, a.hasShape, a.inner, a.outer, a.curve, a.sensitivity, (int32_t)a.shape};
}
}  // namespace okay_remap_c
