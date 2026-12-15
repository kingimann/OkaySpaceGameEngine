// The FBX node transform rules that real files rely on, on small ASCII files this test writes itself (in memory),
// checked against values worked out by hand from the rules:
//   - property templates: a Model's property that the model does not list takes the value of the file's Model template
//     (Definitions > ObjectType "Model" > PropertyTemplate);
//   - RotationActive / RotationSpaceForLimitOnly: the rotation order, PreRotation and PostRotation apply only while
//     RotationActive is 1 and RotationSpaceForLimitOnly is 0 (found on ufbx's casegen_rotation_space / _order data files,
//     whose OBJ shows those nodes unrotated);
//   - InheritType: RrSs (0) puts the parent's world scale after the child's rotation, Rrs (2) drops the parent's own
//     scale, RSrs (1) is the plain product (found on ufbx's synthetic_geometry_transform_inherit_mode data file);
//   - animation of a bone with a PreRotation: the clip's local rotation is PreRotation * Lcl Rotation(t), its translation
//     the curve's value in metres, at clip time = file time - the take's LocalStart.
// Standalone: compiles FbxScene.cpp (and links FbxSceneClips.cpp and FbxReader.cpp) like test_fbx_exact; no engine
// library, nothing downloaded.
#include "test_framework.hpp"
#include "../engine/src/Render/FbxScene.cpp"

#include <cmath>
#include <cstdio>
#include <string>

using namespace okay::fbx;

namespace {

// The file header: FBX 7.5, Y up, Z front, X right, centimetres (the axis and unit records the reader converts from).
std::string Header() {
    std::string h = "; FBX 7.5.0 project file\nFBXHeaderExtension:  {\n\tFBXHeaderVersion: 1003\n\tFBXVersion: 7500\n}\n"
                    "GlobalSettings:  {\n\tVersion: 1000\n\tProperties70:  {\n";
    const struct { const char* key; int value; } axes[] = {
        {"UpAxis", 1}, {"UpAxisSign", 1}, {"FrontAxis", 2}, {"FrontAxisSign", 1}, {"CoordAxis", 0}, {"CoordAxisSign", 1}};
    char line[128];
    for (const auto& a : axes) {
        std::snprintf(line, sizeof line, "\t\tP: \"%s\", \"int\", \"Integer\", \"\",%d\n", a.key, a.value);
        h += line;
    }
    return h + "\t\tP: \"UnitScaleFactor\", \"double\", \"Number\", \"\",1\n\t}\n}\n";
}

std::string P(const char* name, const char* type, double a) {
    char b[256]; std::snprintf(b, sizeof b, "\t\t\tP: \"%s\", \"%s\", \"\", \"\",%.17g\n", name, type, a); return b;
}
std::string P3(const char* name, double x, double y, double z) {
    char b[256]; std::snprintf(b, sizeof b, "\t\t\tP: \"%s\", \"%s\", \"\", \"A\",%.17g,%.17g,%.17g\n", name, name, x, y, z); return b;
}
std::string V3(const char* name, double x, double y, double z) {
    char b[256]; std::snprintf(b, sizeof b, "\t\t\tP: \"%s\", \"Vector3D\", \"Vector\", \"\",%.17g,%.17g,%.17g\n", name, x, y, z); return b;
}
std::string Model(long long id, const char* name, const std::string& props) {
    return "\tModel: " + std::to_string(id) + ", \"Model::" + name + "\", \"Null\" {\n\t\tVersion: 232\n\t\tProperties70:  {\n" + props + "\t\t}\n\t}\n";
}
std::string Templates(const std::string& modelProps) {
    return "Definitions:  {\n\tVersion: 100\n\tObjectType: \"Model\" {\n\t\tCount: 1\n\t\tPropertyTemplate: \"FbxNode\" {\n\t\t\tProperties70:  {\n" +
           modelProps + "\t\t\t}\n\t\t}\n\t}\n}\n";
}
bool Load(const std::string& text, Scene& sc, bool clips = false) {
    std::string err;
    const bool ok = LoadMemory((const std::uint8_t*)text.data(), text.size(), sc, &err) && (!clips || BuildClips(sc, &err));
    if (!ok) std::printf("  load failed: %s\n", err.c_str());
    return ok;
}
int FindNodeByName(const Scene& sc, const char* n) {
    for (std::size_t i = 0; i < sc.nodes.size(); ++i) if (sc.nodes[i].name == n) return (int)i;
    return -1;
}
// The world matrix's column `c` (where the node's local axis c points, with its length).
void Col(const Mat& m, int c, double out[3]) { for (int r = 0; r < 3; ++r) out[r] = m.m[r * 4 + c]; }
bool VecWithin(const double a[3], double x, double y, double z, double tol = 1e-9) {
    const bool ok = std::fabs(a[0] - x) < tol && std::fabs(a[1] - y) < tol && std::fabs(a[2] - z) < tol;
    if (!ok) std::printf("    got (%.9g %.9g %.9g), want (%.9g %.9g %.9g)\n", a[0], a[1], a[2], x, y, z);
    return ok;
}
// The engine composes each node's decomposed translation / rotation / scale: that chain must give the same world.
Mat FromTRS(const SceneNode& n) {
    const double* q = n.rotation;
    const double x = q[0], y = q[1], z = q[2], w = q[3];
    const double R[3][3] = {{1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)},
                            {2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)},
                            {2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)}};
    Mat m;
    for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) m.m[r * 4 + c] = R[r][c] * n.scale[c]; m.m[r * 4 + 3] = n.translation[r]; }
    return m;
}
Mat ChainTRS(const Scene& sc, int i) { const SceneNode& n = sc.nodes[(std::size_t)i]; return n.parent < 0 ? FromTRS(n) : Mul(ChainTRS(sc, n.parent), FromTRS(n)); }
bool MatWithin(const Mat& a, const Mat& b, double tol) {
    for (int i = 0; i < 12; ++i) if (std::fabs(a.m[i] - b.m[i]) > tol) return false;
    return true;
}
void QMul(const double a[4], const double b[4], double o[4]) {   // x y z w
    o[0] = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
    o[1] = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
    o[2] = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
    o[3] = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
}
const double kDeg = 3.14159265358979323846 / 180.0;

} // namespace

static void rotation_space_follows_rotation_active_and_the_template() {
    // Template: RotationActive 0. Every node is a root (the axis conversion is identity: Y up, Z front, X right).
    std::string f = Header();
    f += Templates(P("RotationActive", "bool", 0));
    f += "Objects:  {\n";
    f += Model(10, "PreOff", V3("PreRotation", 0, 0, 90));                                           // template: off
    f += Model(11, "PreOn", V3("PreRotation", 0, 0, 90) + P("RotationActive", "bool", 1));
    f += Model(12, "LimitOnly", V3("PreRotation", 0, 0, 90) + P("RotationActive", "bool", 1) + P("RotationSpaceForLimitOnly", "bool", 1));
    f += Model(13, "OrderOff", P("RotationOrder", "enum", 5) + P3("Lcl Rotation", 90, 90, 0));          // template: off
    f += Model(14, "OrderOn", P("RotationOrder", "enum", 5) + P3("Lcl Rotation", 90, 90, 0) + P("RotationActive", "bool", 1));
    f += "}\nConnections:  {\n";
    for (int id = 10; id <= 14; ++id) f += "\tC: \"OO\"," + std::to_string(id) + ",0\n";
    f += "}\n";
    Scene sc;
    CHECK(Load(f, sc));
    double c[3];
    Col(sc.nodes[(std::size_t)FindNodeByName(sc, "PreOff")].world, 0, c);    CHECK(VecWithin(c, 1, 0, 0));   // not rotated
    Col(sc.nodes[(std::size_t)FindNodeByName(sc, "PreOn")].world, 0, c);     CHECK(VecWithin(c, 0, 1, 0));   // 90 degrees about Z
    Col(sc.nodes[(std::size_t)FindNodeByName(sc, "LimitOnly")].world, 0, c); CHECK(VecWithin(c, 1, 0, 0));   // limits only: not rotated
    const double r[3] = {90, 90, 0};
    const Mat xyz = Euler(r, 0), zyx = Euler(r, 5);
    CHECK(!MatWithin(xyz, zyx, 1e-3));   // (the two orders really differ for these angles)
    CHECK(MatWithin(sc.nodes[(std::size_t)FindNodeByName(sc, "OrderOff")].world, xyz, 1e-12));
    CHECK(MatWithin(sc.nodes[(std::size_t)FindNodeByName(sc, "OrderOn")].world, zyx, 1e-12));
}

static void rotation_space_stays_on_when_the_file_says_nothing() {
    // No template and no RotationActive record (our generated fixtures, some old exporters): kept on, as before.
    std::string f = Header();
    f += "Objects:  {\n" + Model(10, "Pre", V3("PreRotation", 0, 0, 90)) + "}\nConnections:  {\n\tC: \"OO\",10,0\n}\n";
    Scene sc;
    CHECK(Load(f, sc));
    double c[3];
    Col(sc.nodes[0].world, 0, c); CHECK(VecWithin(c, 0, 1, 0));
}

static void inherit_types_rrss_and_rrs() {
    // Box1 (RSrs) scaled (1, 2.9, 1); Box2 (RrSs) turned 90 degrees about Z, scaled (2, 1, 1), 20 cm up Z; Box3 (Rrs)
    // 20 cm further. By hand (columns of the world matrix; units: 1 cm = 0.01 m):
    //   Box2 = Rz90 * diag(1, 2.9, 1) * diag(2, 1, 1): x axis (0, 2, 0), y axis (-2.9, 0, 0), z axis (0, 0, 1), at (0, 0, 0.2)
    //   Box3 = Box2 * diag(1/2, 1, 1):                 x axis (0, 1, 0), y axis (-2.9, 0, 0), z axis (0, 0, 1), at (0, 0, 0.4)
    // (with the plain product Box2's x axis would be (0, 2.9 * ... ) sheared, and Box3 would keep Box2's scale 2).
    std::string f = Header();
    f += Templates(P("InheritType", "enum", 0));   // the template says RrSs: Box1 states RSrs itself
    f += "Objects:  {\n";
    f += Model(10, "Box1", P("InheritType", "enum", 1) + P3("Lcl Scaling", 1, 2.9, 1));
    f += Model(11, "Box2", P3("Lcl Rotation", 0, 0, 90) + P3("Lcl Scaling", 2, 1, 1) + P3("Lcl Translation", 0, 0, 20));   // RrSs from the template
    f += Model(12, "Box3", P("InheritType", "enum", 2) + P3("Lcl Translation", 0, 0, 20));
    f += "}\nConnections:  {\n\tC: \"OO\",10,0\n\tC: \"OO\",11,10\n\tC: \"OO\",12,11\n}\n";
    Scene sc;
    CHECK(Load(f, sc));
    const int b2 = FindNodeByName(sc, "Box2"), b3 = FindNodeByName(sc, "Box3");
    CHECK(b2 >= 0 && b3 >= 0);
    if (b2 < 0 || b3 < 0) return;
    double c[3];
    const Mat& w2 = sc.nodes[(std::size_t)b2].world;
    Col(w2, 0, c); CHECK(VecWithin(c, 0, 2, 0));
    Col(w2, 1, c); CHECK(VecWithin(c, -2.9, 0, 0));
    Col(w2, 2, c); CHECK(VecWithin(c, 0, 0, 1));
    Col(w2, 3, c); CHECK(VecWithin(c, 0, 0, 0.2));
    const Mat& w3 = sc.nodes[(std::size_t)b3].world;
    Col(w3, 0, c); CHECK(VecWithin(c, 0, 1, 0));
    Col(w3, 1, c); CHECK(VecWithin(c, -2.9, 0, 0));
    Col(w3, 2, c); CHECK(VecWithin(c, 0, 0, 1));
    Col(w3, 3, c); CHECK(VecWithin(c, 0, 0, 0.4));
    // What the engine builds from each node's translation / rotation / scale gives the same worlds (no shear here).
    CHECK(MatWithin(ChainTRS(sc, b2), w2, 1e-9));
    CHECK(MatWithin(ChainTRS(sc, b3), w3, 1e-9));
}

static void bone_idle_clip_with_pre_rotation_and_take_offset() {
    // Hips (root) -> Spine: PreRotation (-90, 0, 0) with RotationActive 1, 10 cm up. Take "Idle" from 1 s to 2 s
    // (KTime 46186158000 a second): Spine's Lcl Rotation Z goes 0 -> 4 -> 0 degrees and its Lcl Translation Y
    // 10 -> 12 -> 10 cm (linear keys at 1, 1.5 and 2 s). A small idle: the 4 degrees must survive.
    const long long kSec = 46186158000LL;
    auto curve = [&](long long id, double a, double b, double c) {
        char buf[1024];
        std::snprintf(buf, sizeof buf,
                      "\tAnimationCurve: %lld, \"AnimCurve::\", \"\" {\n\t\tDefault: %g\n\t\tKeyVer: 4009\n"
                      "\t\tKeyTime: *3 {\n\t\t\ta: %lld,%lld,%lld\n\t\t}\n\t\tKeyValueFloat: *3 {\n\t\t\ta: %g,%g,%g\n\t\t}\n"
                      "\t\tKeyAttrFlags: *1 {\n\t\t\ta: 4\n\t\t}\n\t\tKeyAttrDataFloat: *4 {\n\t\t\ta: 0,0,0,0\n\t\t}\n"
                      "\t\tKeyAttrRefCount: *1 {\n\t\t\ta: 3\n\t\t}\n\t}\n",
                      id, a, kSec, kSec * 3 / 2, kSec * 2, a, b, c);
        return std::string(buf);
    };
    std::string f = Header();
    f += Templates(P("RotationActive", "bool", 0));
    f += "Objects:  {\n";
    f += Model(10, "Hips", "");
    f += Model(11, "Spine", V3("PreRotation", -90, 0, 0) + P("RotationActive", "bool", 1) + P3("Lcl Translation", 0, 10, 0));
    f += "\tAnimationStack: 20, \"AnimStack::Idle\", \"\" {\n\t\tProperties70:  {\n"
         "\t\t\tP: \"LocalStart\", \"KTime\", \"Time\", \"\"," + std::to_string(kSec) + "\n"
         "\t\t\tP: \"LocalStop\", \"KTime\", \"Time\", \"\"," + std::to_string(kSec * 2) + "\n\t\t}\n\t}\n";
    f += "\tAnimationLayer: 21, \"AnimLayer::Base\", \"\" {\n\t}\n";
    f += "\tAnimationCurveNode: 30, \"AnimCurveNode::R\", \"\" {\n\t\tProperties70:  {\n\t\t\tP: \"d|X\", \"Number\", \"\", \"A\",0\n"
         "\t\t\tP: \"d|Y\", \"Number\", \"\", \"A\",0\n\t\t\tP: \"d|Z\", \"Number\", \"\", \"A\",0\n\t\t}\n\t}\n";
    f += "\tAnimationCurveNode: 31, \"AnimCurveNode::T\", \"\" {\n\t\tProperties70:  {\n\t\t\tP: \"d|X\", \"Number\", \"\", \"A\",0\n"
         "\t\t\tP: \"d|Y\", \"Number\", \"\", \"A\",10\n\t\t\tP: \"d|Z\", \"Number\", \"\", \"A\",0\n\t\t}\n\t}\n";
    f += curve(40, 0, 4, 0);
    f += curve(41, 10, 12, 10);
    f += "}\nConnections:  {\n\tC: \"OO\",10,0\n\tC: \"OO\",11,10\n\tC: \"OO\",21,20\n\tC: \"OO\",30,21\n\tC: \"OO\",31,21\n"
         "\tC: \"OP\",30,11, \"Lcl Rotation\"\n\tC: \"OP\",31,11, \"Lcl Translation\"\n"
         "\tC: \"OP\",40,30, \"d|Z\"\n\tC: \"OP\",41,31, \"d|Y\"\n}\n";
    Scene sc;
    CHECK(Load(f, sc, true));
    CHECK(sc.clips.size() == 1);
    if (sc.clips.empty()) return;
    const Clip& clip = sc.clips[0];
    CHECK(std::fabs(clip.duration - 1.0) < 1e-9);
    const int spine = FindNodeByName(sc, "Spine");
    const NodeAnim* na = nullptr;
    for (const NodeAnim& n : clip.nodes) if (n.node == spine) na = &n;
    CHECK(na != nullptr);
    if (!na) return;
    // By hand: q = qx(-90) * qz(theta), theta = 4 degrees at clip time 0.5 (file time 1.5 s), 0 at 0 and 1.
    for (double t : {0.0, 0.5, 1.0}) {
        const double theta = (t == 0.5 ? 4.0 : 0.0) * kDeg;
        const double qx[4] = {std::sin(-45.0 * kDeg), 0, 0, std::cos(-45.0 * kDeg)};
        const double qz[4] = {0, 0, std::sin(theta / 2), std::cos(theta / 2)};
        double want[4]; QMul(qx, qz, want);
        const Key4* k = nullptr;
        for (const Key4& kk : na->rotation) if (std::fabs(kk.time - t) < 1e-9) k = &kk;
        CHECK(k != nullptr);
        if (!k) continue;
        double d = 0, dn = 0;
        for (int i = 0; i < 4; ++i) { d = std::max(d, std::fabs(k->v[i] - want[i])); dn = std::max(dn, std::fabs(k->v[i] + want[i])); }
        if (std::min(d, dn) > 1e-6) std::printf("    t=%.2f q=(%.6f %.6f %.6f %.6f) want (%.6f %.6f %.6f %.6f)\n", t, k->v[0], k->v[1], k->v[2], k->v[3], want[0], want[1], want[2], want[3]);
        CHECK(std::min(d, dn) < 1e-6);
        const Key3* kt = nullptr;
        for (const Key3& kk : na->translation) if (std::fabs(kk.time - t) < 1e-9) kt = &kk;
        CHECK(kt != nullptr);
        if (kt) CHECK(VecWithin(kt->v, 0, t == 0.5 ? 0.12 : 0.10, 0, 1e-9));
    }
    // Between the keys the played rotation stays within the key tolerance of the curve: at 0.25 s, 2 degrees.
    // (Linear playback between the clip's keys; the clip adds keys where needed.)
    const double t = 0.25, theta = 2.0 * kDeg;
    const double qx[4] = {std::sin(-45.0 * kDeg), 0, 0, std::cos(-45.0 * kDeg)};
    const double qz[4] = {0, 0, std::sin(theta / 2), std::cos(theta / 2)};
    double want[4]; QMul(qx, qz, want);
    const Key4* a = nullptr; const Key4* b = nullptr;
    for (const Key4& kk : na->rotation) { if (kk.time <= t) a = &kk; if (kk.time >= t && !b) b = &kk; }
    CHECK(a && b);
    if (a && b) {
        const double u = b->time > a->time ? (t - a->time) / (b->time - a->time) : 0.0;
        double q[4], len = 0;
        for (int i = 0; i < 4; ++i) { q[i] = a->v[i] + (b->v[i] - a->v[i]) * u; len += q[i] * q[i]; }
        len = std::sqrt(len);
        double dot = 0; for (int i = 0; i < 4; ++i) dot += q[i] / len * want[i];
        const double angle = 2.0 * std::acos(std::min(1.0, std::fabs(dot))) / kDeg;
        CHECK(angle < 0.06);
    }
}

// A classic (Phong) material with pictures on ShininessExponent and ReflectionFactor, as Meshy writes its roughness and
// metallic maps: the reader keeps both slots (the importer then decides by the pictures' names, ModelImport.cpp).
void phong_material_keeps_its_roughness_and_reflection_pictures() {
    std::string f = Header() + "Objects:  {\n";
    f += "\tMaterial: 40, \"Material::Mat\", \"\" {\n\t\tShadingModel: \"phong\"\n\t\tProperties70:  {\n" +
         P("ShininessExponent", "double", 20.0) + "\t\t}\n\t}\n";
    const char* names[3] = {"Mat_baseColor.png", "Mat_roughness.png", "Mat_metallic.png"};
    for (int k = 0; k < 3; ++k)
        f += "\tTexture: " + std::to_string(50 + k) + ", \"Texture::T" + std::to_string(k) + "\", \"\" {\n\t\tFileName: \"" +
             names[k] + "\"\n\t\tRelativeFilename: \"" + names[k] + "\"\n\t}\n";
    f += "}\nConnections:  {\n\tC: \"OP\",50,40, \"DiffuseColor\"\n\tC: \"OP\",51,40, \"ShininessExponent\"\n"
         "\tC: \"OP\",52,40, \"ReflectionFactor\"\n}\n";
    Scene sc;
    CHECK(Load(f, sc));
    CHECK(sc.materials.size() == 1 && sc.textures.size() == 3);
    if (sc.materials.size() != 1 || sc.textures.size() != 3) return;
    const Material& m = sc.materials[0];
    CHECK(m.diffuseTexture >= 0 && sc.textures[(std::size_t)m.diffuseTexture].fileName == names[0]);
    CHECK(m.roughnessTexture >= 0 && sc.textures[(std::size_t)m.roughnessTexture].fileName == names[1]);
    CHECK(m.roughnessIsGloss);   // the classic slot is a glossiness one until the picture's name says otherwise
    CHECK(m.metalnessTexture >= 0 && sc.textures[(std::size_t)m.metalnessTexture].fileName == names[2]);
    CHECK(m.metalnessFromReflection);
    CHECK(m.hasRoughness && std::fabs(m.roughness - (1.0 - std::sqrt(20.0) * 0.1)) < 1e-9);   // the exponent still read
}

int main() {
    RUN_SUITE("phong_material_keeps_its_roughness_and_reflection_pictures"); phong_material_keeps_its_roughness_and_reflection_pictures();
    RUN_SUITE("rotation_space_follows_rotation_active_and_the_template"); rotation_space_follows_rotation_active_and_the_template();
    RUN_SUITE("rotation_space_stays_on_when_the_file_says_nothing"); rotation_space_stays_on_when_the_file_says_nothing();
    RUN_SUITE("inherit_types_rrss_and_rrs"); inherit_types_rrss_and_rrs();
    RUN_SUITE("bone_idle_clip_with_pre_rotation_and_take_offset"); bone_idle_clip_with_pre_rotation_and_take_offset();
    TEST_MAIN_RESULT();
}
