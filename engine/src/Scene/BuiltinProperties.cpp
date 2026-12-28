// The property registrations of the built-in components. They are described here,
// from outside, through each component's public fields, so the component headers
// and the scene serializer stay as they are. See docs/engine/properties.md for what is
// covered and what is not.
#include "BuiltinPropertiesShared.hpp"
#include "okay/Scene/Scene.hpp"
#include "okay/Scene/Transform.hpp"
#include "okay/Components/AudioSource.hpp"
#include "okay/Components/Camera.hpp"
#include "okay/Components/CameraFollow.hpp"
#include "okay/Components/CameraRoom.hpp"
#include "okay/Components/CameraZone.hpp"
#include "okay/Components/CinemachineBrain.hpp"
#include "okay/Components/VirtualCamera.hpp"
#include "okay/Components/Canvas.hpp"
#include "okay/Components/Lifetime.hpp"
#include "okay/Components/Light.hpp"
#include "okay/Components/ReflectionProbe.hpp"
#include "okay/Components/MeshRenderer.hpp"
#include "okay/Components/Mover.hpp"
#include "okay/Components/ParticleSystem.hpp"
#include "okay/Components/Spinner.hpp"
#include "okay/Components/SpriteRenderer.hpp"
#include "okay/Components/UIPanel.hpp"
#include "okay/Physics/Collider2D.hpp"
#include "okay/Physics/Collider3D.hpp"
#include "okay/Physics/ColliderShapes3D.hpp"
#include "okay/Physics/ColliderShapes2D.hpp"
#include "okay/Physics/Rigidbody2D.hpp"
#include "okay/Physics/Rigidbody3D.hpp"

namespace okay {

namespace detail {
const std::vector<std::string>& AnchorNames() {
    static const std::vector<std::string> n = {"TopLeft", "TopCenter", "TopRight", "MiddleLeft", "Center", "MiddleRight",
                                               "BottomLeft", "BottomCenter", "BottomRight",
                                               "StretchHorizontal", "StretchVertical", "StretchFull"};
    return n;
}
const std::vector<std::string>& ShapeNames() {
    static const std::vector<std::string> n = {"Rectangle", "Rounded", "Circle", "Pill", "Triangle", "Diamond", "Hexagon", "Octagon",
                                               "Parallelogram", "Trapezoid", "Pentagon", "Squircle", "TabTop",
                                               "ArrowRight", "ArrowLeft", "ArrowUp", "ArrowDown"};
    return n;
}
} // namespace detail

namespace {

using detail::kBig;
using detail::AnchorNames;
using detail::ShapeNames;

// ---- GameObject (the object's own fields) ---------------------------------------

void RegisterGameObject() {
    PropertyBuilder<GameObject> b("GameObject", "", "Core", false);
    b.AddString("name", &GameObject::name).Tooltip("Name shown in the hierarchy")
     .Custom("active", PropertyType::Bool,
             [](const GameObject& g) { return PropertyValue::MakeBool(g.active); },
             [](GameObject& g, const PropertyValue& v) { g.active = v.AsBool(); return true; })
        .Tooltip("Inactive objects are skipped by Update and Render").Default(PropertyValue::MakeBool(true))
     .Custom("tag", PropertyType::String,
             [](const GameObject& g) { return PropertyValue::MakeString(g.tag); },
             [](GameObject& g, const PropertyValue& v) { return g.SetTag(v.AsString()); })
        .Tooltip("Tag for lookups (refused when the project only allows listed tags)").Default(PropertyValue::MakeString(""))
     .AddInt("layer", &GameObject::layer).Range(0, 31).Tooltip("Render and physics layer").Default(PropertyValue::MakeInt(0))
     .AddBool("isStatic", &GameObject::isStatic).Tooltip("Marked as not moving at runtime").Default(PropertyValue::MakeBool(false))
     .AddBool("editorLocked", &GameObject::editorLocked).Tooltip("Cannot be picked in the Scene view").Hidden().Default(PropertyValue::MakeBool(false))
     .AddInt("uiDrawOrder", &GameObject::uiDrawOrder).Range(-100000, 100000).Tooltip("UI layering override (0 = the widget's default)").Default(PropertyValue::MakeInt(0));
    b.Commit();
}

// ---- Transform -------------------------------------------------------------------------

void RegisterTransform() {
    PropertyBuilder<Transform> b("Transform", "transform", "Core", false);
    b.NoAdd();
    b.AddVec3("position", &Transform::localPosition).Tooltip("Position relative to the parent")
     .AddQuat("rotation", &Transform::localRotation).Tooltip("Rotation relative to the parent (a unit quaternion)")
     .AddVec3("scale", &Transform::localScale).Tooltip("Scale relative to the parent")
     .Custom("eulerAngles", PropertyType::Vec3,
             [](const Transform& t) { return PropertyValue::MakeVec3(t.localRotation.ToEuler()); },
             [](Transform& t, const PropertyValue& v) {
                 // Writing back the angles just read must not nudge the rotation by rounding.
                 if ((t.localRotation.ToEuler() - v.AsVec3()).Magnitude() < 1e-5f) return true;
                 t.localRotation = Quat::Euler(v.AsVec3());
                 return true;
             })
        .Tooltip("The local rotation as Euler angles in degrees (another view of rotation)").Derived()
     .Custom("worldPosition", PropertyType::Vec3,
             [](const Transform& t) { return PropertyValue::MakeVec3(t.Position()); },
             [](Transform& t, const PropertyValue& v) { t.SetPosition(v.AsVec3()); return true; })
        .Tooltip("Position in the world").Derived().Hidden()
     .Custom("parent", PropertyType::ObjectRef,
             [](const Transform& t) {
                 const Transform* p = t.Parent();
                 return PropertyValue::MakeObjectRef(p && p->gameObject ? p->gameObject->Guid() : std::string());
             },
             [](Transform& t, const PropertyValue& v) {
                 const std::string& guid = v.AsString();
                 if (guid.empty()) return t.SetParent(nullptr, false);
                 Scene* scene = t.gameObject ? t.gameObject->scene() : nullptr;
                 GameObject* p = scene ? scene->FindByGuid(guid) : nullptr;
                 if (!p || !p->transform) return false;
                 return t.SetParent(p->transform, false);   // keep the local pose: reparenting stays its own change
             })
        .Tooltip("The parent object, by id (empty = a root object). The local pose is kept.").Structural();
    // Placed after the chain so the 'Transform' object keeps its position at the front.
    b.Commit();
}

// ---- Camera ------------------------------------------------------------------------------

void RegisterCamera() {
    PropertyBuilder<Camera> b("Camera", "camera", "Rendering");
    b.Section("Projection")
     .AddEnum("projection", &Camera::projection, {"Orthographic", "Perspective"})
     .AddFloat("orthographicSize", &Camera::orthographicSize).Range(0.01, kBig, 0.1).Tooltip("Half the viewing height in world units (orthographic)")
     .AddFloat("fieldOfView", &Camera::fieldOfView).Range(1, 179, 0.5).Tooltip("Field of view in degrees (perspective)")
     .AddBool("fovAxisHorizontal", &Camera::fovAxisHorizontal).Tooltip("Measure the field of view along the horizontal axis")
     .AddFloat("nearClip", &Camera::nearClip).Range(0.001, kBig, 0.01)
     .AddFloat("farClip", &Camera::farClip).Range(0.01, 10000000.0, 1.0)
     .Section("Physical camera")
     .AddBool("physicalCamera", &Camera::physicalCamera).Tooltip("Derive the field of view from a lens and sensor size")
     .AddFloat("focalLength", &Camera::focalLength).Range(1, 2000, 1).Tooltip("Millimetres")
     .AddFloat("sensorHeight", &Camera::sensorHeight).Range(1, 200, 0.5).Tooltip("Millimetres")
     .Section("Output")
     .AddInt("cullingMask", &Camera::cullingMask).Tooltip("Bit n set = layer n is drawn")
     .AddFloat("rectX", &Camera::rectX).Range(0, 1, 0.01).Tooltip("Viewport left edge (0..1, from the bottom-left)")
     .AddFloat("rectY", &Camera::rectY).Range(0, 1, 0.01)
     .AddFloat("rectW", &Camera::rectW).Range(0, 1, 0.01)
     .AddFloat("rectH", &Camera::rectH).Range(0, 1, 0.01)
     .AddEnum("clearFlags", &Camera::clearFlags, {"Skybox", "SolidColor", "DepthOnly", "DontClear"})
     .AddColor("backgroundColor", &Camera::backgroundColor).Range(0, 1, 0.01)
     .AddFloat("depth", &Camera::depth).Range(-100000, 100000, 1).Tooltip("Render order: lower draws first")
     .AddBool("main", &Camera::main).Tooltip("Whether this camera registers as the scene's main camera")
     .Section("Framing")
     .AddFloat("zoom", &Camera::zoom).Range(0.05, 1000, 0.05)
     .AddFloat("dutch", &Camera::dutch).Range(-180, 180, 0.5).Tooltip("Roll around the view direction, degrees")
     .AddFloat("lensShiftX", &Camera::lensShiftX).Range(-1, 1, 0.01)
     .AddFloat("lensShiftY", &Camera::lensShiftY).Range(-1, 1, 0.01)
     .AddBool("pixelPerfect", &Camera::pixelPerfect).Tooltip("Snap to whole pixels (2D)")
     .AddFloat("pixelsPerUnit", &Camera::pixelsPerUnit).Range(1, 4096, 1)
     .Section("Shake")
     .AddFloat("shakeAmount", &Camera::shakeAmount).Range(0, 1000, 0.05)
     .AddFloat("shakeAngle", &Camera::shakeAngle).Range(0, 180, 0.1)
     .AddFloat("shakeFrequency", &Camera::shakeFrequency).Range(0, 1000, 0.5)
     .AddFloat("shakeRecovery", &Camera::shakeRecovery).Range(0, 1000, 0.1)
     .AddFloat("hitPulseVignette", &Camera::hitPulseVignette).Range(0, 1, 0.01).Tooltip("How dark the screen edges get at a full hit pulse");
    b.Commit();
}

// ---- Camera rigs (docs/gameplay/cameras.md) ---------------------------------------------------------

void RegisterCameraRigs() {
    {
        PropertyBuilder<VirtualCamera> b("VirtualCamera", "vcam", "Rendering");
        b.Section("Shot")
         .AddInt("priority", &VirtualCamera::priority).Range(-1000, 1000).Tooltip("The shot with the highest priority is the one on screen")
         .AddString("follow", &VirtualCamera::follow).Tooltip("Name of the object the camera follows")
         .AddString("lookAt", &VirtualCamera::lookAt).Tooltip("Name of the object the camera looks at")
         .AddVec3("followOffset", &VirtualCamera::followOffset).Tooltip("Where the camera stands, relative to what it follows")
         .AddVec3("lookAtOffset", &VirtualCamera::lookAtOffset).Tooltip("Aim above or beside the target, for example at the head")
         .AddFloat("fieldOfView", &VirtualCamera::fieldOfView).Range(1, 179, 0.5).Tooltip("How wide the shot is, in degrees")
         .AddFloat("dutch", &VirtualCamera::dutch).Range(-180, 180, 0.5).Tooltip("Tilt the horizon, degrees")
         .AddBool("aimAtFollow", &VirtualCamera::aimAtFollow).Tooltip("With no Look At object, aim at the followed object")
         .Section("Smoothing")
         .AddEnum("dampingMode", &VirtualCamera::dampingMode, {"Smooth", "Spring"}).Tooltip("Spring never overshoots and keeps its speed when the target turns")
         .AddFloat("positionDamping", &VirtualCamera::positionDamping).Range(0, 100, 0.1).Tooltip("Higher is snappier. 0 = jump straight there")
         .AddFloat("rotationDamping", &VirtualCamera::rotationDamping).Range(0, 100, 0.1)
         .Section("Framing")
         .AddBool("useZones", &VirtualCamera::useZones).Tooltip("Let the target move around in the middle of the screen without the camera moving")
         .AddFloat("deadZoneW", &VirtualCamera::deadZoneW).Range(0, 1, 0.01).Tooltip("Width of the middle area where nothing moves (fraction of the screen)")
         .AddFloat("deadZoneH", &VirtualCamera::deadZoneH).Range(0, 1, 0.01)
         .AddFloat("softZoneW", &VirtualCamera::softZoneW).Range(0, 1, 0.01).Tooltip("Past this the camera catches up at once")
         .AddFloat("softZoneH", &VirtualCamera::softZoneH).Range(0, 1, 0.01)
         .AddFloat("zoneDamping", &VirtualCamera::zoneDamping).Range(0, 100, 0.1)
         .AddFloat("lookaheadTime", &VirtualCamera::lookaheadTime).Range(0, 5, 0.05).Tooltip("Look this many seconds ahead of a moving target")
         .AddFloat("lookaheadMax", &VirtualCamera::lookaheadMax).Range(0, 100, 0.1)
         .Section("Group")
         .AddFloat("groupPadding", &VirtualCamera::groupPadding).Range(0, 100, 0.1).Tooltip("Extra room round a group of targets")
         .AddBool("groupFrame", &VirtualCamera::groupFrame).Tooltip("Step back (or zoom out in 2D) to keep the whole group in view")
         .Section("2D")
         .AddBool("ortho2D", &VirtualCamera::ortho2D).Tooltip("A flat camera that slides with the target and never turns")
         .AddFloat("orthoSize", &VirtualCamera::orthoSize).Range(0, 1000, 0.1).Tooltip("How many units up the picture shows (0 = leave it alone)")
         .AddBool("confineToView", &VirtualCamera::confineToView).Tooltip("Keep the edges of the picture inside the confine box")
         .AddBool("useRooms", &VirtualCamera::useRooms).Tooltip("Stay inside the Camera Room the target is in")
         .AddFloat("roomBlendTime", &VirtualCamera::roomBlendTime).Range(0, 10, 0.05)
         .Section("Collision")
         .AddBool("collision", &VirtualCamera::collision).Tooltip("Move in when a wall is between the camera and the target")
         .AddFloat("collisionRadius", &VirtualCamera::collisionRadius).Range(0, 5, 0.01)
         .AddFloat("collisionSkin", &VirtualCamera::collisionSkin).Range(0, 2, 0.01)
         .AddFloat("collisionRecover", &VirtualCamera::collisionRecover).Range(0, 100, 0.1)
         .AddBool("collisionSnapIn", &VirtualCamera::collisionSnapIn).Tooltip("Jump in at once so the camera is never inside a wall")
         .AddBool("fadeOccluders", &VirtualCamera::fadeOccluders).Tooltip("Make things between the camera and the target see-through")
         .AddFloat("occlusionAlpha", &VirtualCamera::occlusionAlpha).Range(0, 1, 0.01)
         .AddFloat("occlusionFadeSpeed", &VirtualCamera::occlusionFadeSpeed).Range(0, 100, 0.1)
         .Section("Blend")
         .AddFloat("blendIn", &VirtualCamera::blendIn).Range(-1, 60, 0.05).Tooltip("Seconds to blend into this shot (-1 = the brain's time)")
         .AddInt("blendInStyle", &VirtualCamera::blendInStyle).Range(-1, 5).Tooltip("-1 brain's, 0 Cut, 1 Linear, 2 Ease In and Out, 3 Ease In, 4 Ease Out, 5 Custom");
        b.Commit();
    }
    {
        PropertyBuilder<CinemachineBrain> b("CinemachineBrain", "cmbrain", "Rendering");
        b.AddFloat("blendTime", &CinemachineBrain::blendTime).Range(0, 60, 0.05).Tooltip("Seconds to blend when the live shot changes (0 = cut)")
         .AddEnum("blendStyle", &CinemachineBrain::blendStyle, {"Cut", "Linear", "EaseInOut", "EaseIn", "EaseOut", "Custom"})
         .AddBool("yieldToCutscene", &CinemachineBrain::yieldToCutscene).Tooltip("Let a playing cutscene have the camera, then blend back");
        b.Commit();
    }
    {
        PropertyBuilder<CameraZone> b("CameraZone", "camzone", "Rendering");
        b.AddVec3("size", &CameraZone::size).Tooltip("The size of the region, in local units")
         .AddVec3("offset", &CameraZone::offset).Tooltip("Where its middle is, relative to this object")
         .AddFloat("blend", &CameraZone::blend).Range(0, 1, 0.01).Tooltip("How far in from the edge the effect takes to reach full strength")
         .AddInt("priority", &CameraZone::priority).Range(-100, 100).Tooltip("A higher number is applied over a lower one")
         .AddString("shot", &CameraZone::shot).Tooltip("Only this shot (a camera rig's object name). Blank = every shot")
         .AddFloat("fieldOfView", &CameraZone::fieldOfView).Range(0, 179, 0.5).Tooltip("The field of view inside, in degrees. 0 = leave it alone")
         .AddVec3("followOffset", &CameraZone::followOffset).Tooltip("Added to where the camera stands, while inside")
         .AddFloat("positionDamping", &CameraZone::positionDamping).Range(-1, 100, 0.1).Tooltip("How snappy the camera is inside. -1 = leave it alone");
        b.Commit();
    }
    {
        PropertyBuilder<CameraRoom> b("CameraRoom", "camroom", "Rendering");
        b.AddVec2("size", &CameraRoom::size).Tooltip("Width and height of the room, in world units");
        b.Commit();
    }
}

// ---- Light -----------------------------------------------------------------------------------

void RegisterLight() {
    PropertyBuilder<Light> b("Light", "light", "Rendering");
    b.AddEnum("type", &Light::type, {"Directional", "Point", "Spot", "Area"})
     .AddColor("color", &Light::color).Range(0, 16, 0.01)
     .AddFloat("intensity", &Light::intensity).Range(0, 1000, 0.05)
     .AddFloat("ambient", &Light::ambient).Range(0, 1, 0.01).Tooltip("Unlit floor, taken from the first light")
     .AddColor("ambientColor", &Light::ambientColor).Range(0, 16, 0.01).Tooltip("Tint of the ambient floor")
     .Section("Shape")
     .AddEnum("unit", &Light::unit, {"Simple", "RealWorld"}).Tooltip("Simple: the number is the brightness. RealWorld: lux for the sun, lumens for lamps")
     .AddFloat("range", &Light::range).Range(0, kBig, 0.5).Tooltip("Reach of a point, spot or area light")
     .AddFloat("spotAngle", &Light::spotAngle).Range(1, 179, 0.5).Tooltip("Spot cone, full angle in degrees")
     .AddFloat("spotSoftness", &Light::spotSoftness).Range(0, 1, 0.01)
     .AddEnum("falloff", &Light::falloff, {"Linear", "InverseSquare"})
     .Section("Temperature")
     .AddBool("useTemperature", &Light::useTemperature).Tooltip("Drive the color from a Kelvin temperature")
     .AddFloat("temperature", &Light::temperature).Range(1000, 40000, 100).Tooltip("Kelvin")
     .Section("Shadows")
     .AddBool("castShadows", &Light::castShadows)
     .AddFloat("shadowStrength", &Light::shadowStrength).Range(0, 1, 0.01)
     .AddFloat("shadowBias", &Light::shadowBias).Range(0, 100, 0.05)
     .AddFloat("shadowSoftness", &Light::shadowSoftness).Range(0, 1, 0.01).Tooltip("Soft edges: shadows get softer the farther they fall from the object (0 = even edge)")
     .Section("Shape and mask")
     .AddFloat("areaWidth", &Light::areaWidth).Range(0, 100, 0.1).Tooltip("Area light panel width in metres (0 = soft glow)")
     .AddFloat("areaHeight", &Light::areaHeight).Range(0, 100, 0.1).Tooltip("Area light panel height in metres (0 = soft glow)")
     .AddFloat("sourceRadius", &Light::sourceRadius).Range(0, 100, 0.01).Tooltip("Point and spot lights: the bulb's radius in metres. A larger bulb gives a larger, rounder highlight and softer shadow edges (0 = a pinpoint)")
     .AddFloat("sourceLength", &Light::sourceLength).Range(0, 1000, 0.05).Tooltip("Point and spot lights: above 0 the lamp is a tube this many metres long along its red (right) arrow; its highlight is a streak (0 = a round bulb)")
     .AddString("cookie", &Light::cookie).Tooltip("A mask the light shines through: builtin:window, builtin:blinds, builtin:dots, builtin:leaves, builtin:star, builtin:soft-circle, or an image file")
     .AddFloat("cookieScale", &Light::cookieScale).Range(0.1, 200, 0.1).Tooltip("Sun only: metres per repeat of the mask")
     .Section("Flicker")
     .AddFloat("flicker", &Light::flicker).Range(0, 1, 0.01).Tooltip("How far the intensity may dim")
     .AddFloat("flickerSpeed", &Light::flickerSpeed).Range(0, 1000, 0.5);
    b.Commit();
}

// ---- ReflectionProbe (saved through the generic record, SceneSerializerRegistry.cpp) ----------------------------

void RegisterReflectionProbe() {
    PropertyBuilder<ReflectionProbe> b("ReflectionProbe", "reflectionprobe", "Rendering");
    b.AddVec3("size", &ReflectionProbe::size).Range(0.1, 10000, 0.1).Tooltip("The box it covers, in metres, centred on the object (lined up with the world)")
     .AddFloat("blendDistance", &ReflectionProbe::blendDistance).Range(0, 1000, 0.05).Tooltip("Metres inside the box over which it fades to the sky")
     .AddInt("resolution", &ReflectionProbe::resolution).Range(64, 256).Tooltip("Texels per cube face: 64, 128 or 256")
     .AddFloat("intensity", &ReflectionProbe::intensity).Range(0, 16, 0.01).Tooltip("Brightness of the reflection")
     .AddBool("boxProjection", &ReflectionProbe::boxProjection).Tooltip("Reflect the box's walls where they are (rooms); off: as if far away (outdoors)")
     .AddInt("bakeVersion", &ReflectionProbe::bakeVersion).RuntimeOnly().Tooltip("Raised to draw the reflection again");
    b.Commit();
}

// ---- SpriteRenderer -----------------------------------------------------------------------

void RegisterSpriteRenderer() {
    PropertyBuilder<SpriteRenderer> b("SpriteRenderer", "sprite", "Rendering");
    b.AddVec2("size", &SpriteRenderer::size).Range(0, kBig, 0.1).Tooltip("Size in world units before the Transform scale")
     .AddColor("color", &SpriteRenderer::color).Range(0, 1, 0.01)
     .AddAssetPath("texture", &SpriteRenderer::texture, "image")
     .AddInt("glyph", &SpriteRenderer::glyph).Range(32, 126).Tooltip("Character the console renderer draws (ASCII code)")
     .Section("Texture region")
     .AddVec2("uvMin", &SpriteRenderer::uvMin).Range(-1000, 1000, 0.01)
     .AddVec2("uvMax", &SpriteRenderer::uvMax).Range(-1000, 1000, 0.01)
     .AddBool("flipX", &SpriteRenderer::flipX)
     .AddBool("flipY", &SpriteRenderer::flipY)
     .AddEnum("texFilter", &SpriteRenderer::texFilter, {"Smooth", "Pixel"})
     .Section("Sorting")
     .AddInt("sortingLayer", &SpriteRenderer::sortingLayer).Range(-1000, 1000).Tooltip("A coarse band that always wins over the order")
     .AddInt("sortOrder", &SpriteRenderer::sortOrder).Range(-1000000, 1000000).Tooltip("Draw order inside the sorting layer");
    b.Commit();
}

// ---- MeshRenderer ----------------------------------------------------------------------------
// The mesh geometry itself (primitive, edited vertices, modifier results) is not a
// property: setting it would silently throw away edits. The surface settings are.

void RegisterMeshRenderer() {
    PropertyBuilder<MeshRenderer> b("MeshRenderer", "mesh", "Rendering");
    b.AddBool("meshEnabled", &MeshRenderer::enabled).Tooltip("When off the mesh is not drawn (the renderer's own flag, kept as the mesh record)")
     .AddColor("color", &MeshRenderer::color).Range(0, 1, 0.01).Tooltip("Base (albedo) color")
     .AddAssetPath("meshPath", &MeshRenderer::meshPath, "model").Tooltip("A model file that replaces the mesh when the scene loads")
     .AddBool("wireframe", &MeshRenderer::wireframe)
     .AddBool("doubleSided", &MeshRenderer::doubleSided)
     .Section("Shading")
     .AddEnum("shader", &MeshRenderer::shader, {"Standard", "Unlit", "Toon", "Gradient", "Fresnel", "Iridescent", "Hologram", "Posterize", "Velvet", "Custom", "Hair"})
     .AddAssetPath("customShader", &MeshRenderer::customShader, "shader").Tooltip("The .okayshader file the Custom shader draws with")
     .AddString("shaderParams", &MeshRenderer::shaderParams).Tooltip("The Custom shader's property values (name=value;...)")
     .AddInt("toonBands", &MeshRenderer::toonBands).Range(1, 16).Tooltip("Cel bands for the Toon shader")
     .AddColor("gradientTop", &MeshRenderer::gradientTop).Range(0, 1, 0.01)
     .AddColor("gradientBottom", &MeshRenderer::gradientBottom).Range(0, 1, 0.01)
     .AddBool("unlit", &MeshRenderer::unlit).Tooltip("Draw the flat base color without lighting")
     .Section("Material")
     .AddColor("emissive", &MeshRenderer::emissive).Range(0, 16, 0.01).Tooltip("Self-illumination")
     .AddFloat("specular", &MeshRenderer::specular).Range(0, 1, 0.01)
     .AddFloat("shininess", &MeshRenderer::shininess).Range(1, 1024, 1)
     .AddFloat("metallic", &MeshRenderer::metallic).Range(0, 1, 0.01)
     .AddFloat("roughness", &MeshRenderer::roughness).Range(-1, 1, 0.01).AutoBelowZero("Auto").Tooltip("0 a mirror, 1 fully rough; -1: from shininess")
     .Section("Material models")
     .AddFloat("clearCoat", &MeshRenderer::clearCoat).Range(0, 1, 0.01).Tooltip("A clear glossy layer on top: car paint, lacquer")
     .AddFloat("clearCoatRoughness", &MeshRenderer::clearCoatRoughness).Range(0, 1, 0.01).Tooltip("The clear layer's roughness")
     .AddColor("sheenColor", &MeshRenderer::sheenColor).Range(0, 1, 0.01).Tooltip("The soft rim of cloth and velvet (black: none)")
     .AddFloat("sheenRoughness", &MeshRenderer::sheenRoughness).Range(0, 1, 0.01).Tooltip("How widely the sheen spreads")
     .AddFloat("subsurface", &MeshRenderer::subsurface).Range(0, 1, 0.01).Tooltip("Light soaking in and out again: skin, wax, leaves")
     .AddColor("subsurfaceColor", &MeshRenderer::subsurfaceColor).Range(0, 1, 0.01).Tooltip("The colour light takes inside")
     .AddFloat("subsurfaceRadius", &MeshRenderer::subsurfaceRadius).Range(0, 0.5, 0.001).Tooltip("How far light spreads under the surface, in metres (skin: about 0.01)")
     .AddFloat("thickness", &MeshRenderer::thickness).Range(0, 100, 0.01).Tooltip("Metres light passes through: thin parts glow from behind")
     .AddFloat("anisotropy", &MeshRenderer::anisotropy).Range(-1, 1, 0.01).Tooltip("Highlights stretched along one direction: brushed metal, hair")
     .AddFloat("anisotropyRotation", &MeshRenderer::anisotropyRotation).Range(-360, 360, 1).Tooltip("The stretch's direction in degrees from the texture's u")
     .AddFloat("emissiveStrength", &MeshRenderer::emissiveStrength).Range(0, 10000, 0.1).Tooltip("Multiplies the glow colour: above 1 glows past white and blooms")
     .AddFloat("emissiveNits", &MeshRenderer::emissiveNits).Range(0, 1000000, 10).Tooltip("The glow in real-world units, nits (candela per square metre), on the same scale as lights in lux. 0: off")
     .AddFloat("transmission", &MeshRenderer::transmission).Range(0, 1, 0.01).Tooltip("Light through the surface: glass, water (0 opaque, 1 clear)")
     .AddFloat("ior", &MeshRenderer::ior).Range(1, 3, 0.01).Tooltip("Index of refraction: how much light bends through it (glass 1.5, water 1.33)")
     .AddColor("attenuationColor", &MeshRenderer::attenuationColor).Range(0, 1, 0.01).Tooltip("The colour light takes inside tinted glass")
     .AddFloat("attenuationDistance", &MeshRenderer::attenuationDistance).Range(0, 1000, 0.01).Tooltip("Metres after which light has the tint colour (0: no tint)")
     .AddAssetPath("clearCoatMap", &MeshRenderer::clearCoatMap, "image").Tooltip("Where the clear layer is (red channel)")
     .AddAssetPath("clearCoatRoughnessMap", &MeshRenderer::clearCoatRoughnessMap, "image").Tooltip("The clear layer's roughness (green channel)")
     .AddAssetPath("sheenColorMap", &MeshRenderer::sheenColorMap, "image").Tooltip("The sheen's colour (rgb)")
     .AddAssetPath("sheenRoughnessMap", &MeshRenderer::sheenRoughnessMap, "image").Tooltip("How widely the sheen spreads (alpha channel)")
     .AddAssetPath("anisotropyMap", &MeshRenderer::anisotropyMap, "image").Tooltip("Brushed direction (red, green) and strength (blue)")
     .AddAssetPath("heightMap", &MeshRenderer::heightMap, "image").Tooltip("A height picture (white high, black deep): the flat surface shows real depth")
     .AddFloat("heightScale", &MeshRenderer::heightScale).Range(0, 0.5, 0.005).Tooltip("How deep black lies, as a share of one repeat of the texture")
     .AddBool("heightShadows", &MeshRenderer::heightShadows).Tooltip("The high parts shade the low parts from the sun")
     .AddBool("heightClipEdges", &MeshRenderer::heightClipEdges).Tooltip("Cut the surface off at the texture's edge (a plane or panel whose texture covers it once)")
     .AddFloat("alphaCutoff", &MeshRenderer::alphaCutoff).Range(0, 1, 0.01).Tooltip("Cut away the parts of the colour picture less opaque than this (leaves, fences, grass); 0: off, the alpha blends")
     .AddFloat("reflectivity", &MeshRenderer::reflectivity).Range(0, 1, 0.01)
     .Section("Textures")
     .AddAssetPath("texture", &MeshRenderer::texture, "image")
     .AddVec2("tiling", &MeshRenderer::tiling).Range(-1000, 1000, 0.1)
     .AddVec2("texOffset", &MeshRenderer::texOffset).Range(-1000, 1000, 0.01)
     .AddEnum("texFilter", &MeshRenderer::texFilter, {"Smooth", "Pixel"})
     .AddAssetPath("normalMap", &MeshRenderer::normalMap, "image")
     .AddFloat("normalStrength", &MeshRenderer::normalStrength).Range(0, 8, 0.05)
     .AddAssetPath("specularMap", &MeshRenderer::specularMap, "image")
     .AddAssetPath("aoMap", &MeshRenderer::aoMap, "image")
     .AddFloat("aoStrength", &MeshRenderer::aoStrength).Range(0, 1, 0.01)
     .AddVec2("uvScroll", &MeshRenderer::uvScroll).Range(-100, 100, 0.01).Tooltip("Texture offset change per second")
     .AddBool("triplanar", &MeshRenderer::triplanar)
     .Section("Rim")
     .AddFloat("rimStrength", &MeshRenderer::rimStrength).Range(0, 10, 0.05)
     .AddFloat("rimPower", &MeshRenderer::rimPower).Range(0.1, 32, 0.1)
     .AddColor("rimColor", &MeshRenderer::rimColor).Range(0, 1, 0.01)
     .Section("Outline")
     .AddBool("outline", &MeshRenderer::outline)
     .AddColor("outlineColor", &MeshRenderer::outlineColor).Range(0, 1, 0.01)
     .AddFloat("outlineWidth", &MeshRenderer::outlineWidth).Range(0, 1, 0.005)
     .Section("Shadows")
     .AddBool("castShadows", &MeshRenderer::castShadows)
     .AddBool("receiveShadows", &MeshRenderer::receiveShadows)
     .AddBool("groundShadow", &MeshRenderer::groundShadow).Tooltip("A flat blob shadow while real shadow maps are off")
     .AddFloat("groundShadowY", &MeshRenderer::groundShadowY).Range(-kBig, kBig, 0.1)
     .AddFloat("groundShadowStrength", &MeshRenderer::groundShadowStrength).Range(0, 1, 0.01)
     .Section("Glow")
     .AddFloat("glowLightRange", &MeshRenderer::glowLightRange).Range(0, kBig, 0.5).Tooltip("A glowing object also lights things around it, this many metres out (0 = off). Set the Emissive colour first.");
    b.Commit();
}

// ---- Rigidbody2D / Rigidbody3D -------------------------------------------------------------------

void RegisterRigidbody2D() {
    PropertyBuilder<Rigidbody2D> b("Rigidbody2D", "rigidbody2d", "Physics 2D");
    b.AddEnum("bodyType", &Rigidbody2D::bodyType, {"Dynamic", "Kinematic", "Static"})
     .AddFloat("mass", &Rigidbody2D::mass).Range(0.0001, 1000000, 0.1)
     .AddFloat("gravityScale", &Rigidbody2D::gravityScale).Range(-100, 100, 0.1)
     .AddFloat("drag", &Rigidbody2D::drag).Range(0, 1000, 0.01).Tooltip("Linear damping per second")
     .AddFloat("angularDrag", &Rigidbody2D::angularDrag).Range(0, 1000, 0.01)
     .AddFloat("bounciness", &Rigidbody2D::bounciness).Range(0, 1, 0.01)
     .AddFloat("friction", &Rigidbody2D::friction).Range(0, 10, 0.01)
     .AddBool("freezeRotation", &Rigidbody2D::freezeRotation)
     .AddBool("allowSleep", &Rigidbody2D::allowSleep)
     .AddBool("continuousCollision", &Rigidbody2D::continuousCollision)
     .AddFloat("rollingResistance", &Rigidbody2D::rollingResistance).Range(0, 1, 0.005)
         .Tooltip("How quickly a rolling ball or wheel slows down (Improved physics quality). 0 rolls on, 0.03 stops a ball in about 15 seconds")
     .Section("Runtime")
     .AddVec2("velocity", &Rigidbody2D::velocity).RuntimeOnly().Tooltip("Current velocity (live state, not saved)")
     .AddFloat("angularVelocity", &Rigidbody2D::angularVelocity).RuntimeOnly().Tooltip("Degrees per second (live state, not saved)")
     .AddBool("sleeping", &Rigidbody2D::sleeping).ReadOnly().RuntimeOnly();
    b.Commit();
}

void RegisterRigidbody3D() {
    PropertyBuilder<Rigidbody3D> b("Rigidbody3D", "rigidbody3d", "Physics 3D");
    b.AddEnum("bodyType", &Rigidbody3D::bodyType, {"Dynamic", "Kinematic", "Static"})
     .AddFloat("mass", &Rigidbody3D::mass).Range(0.0001, 1000000, 0.1)
     .AddFloat("gravityScale", &Rigidbody3D::gravityScale).Range(-100, 100, 0.1)
     .AddFloat("drag", &Rigidbody3D::drag).Range(0, 1000, 0.01).Tooltip("Linear damping per second")
     .AddFloat("angularDrag", &Rigidbody3D::angularDrag).Range(0, 1000, 0.01)
     .AddFloat("bounciness", &Rigidbody3D::bounciness).Range(0, 1, 0.01)
     .AddFloat("friction", &Rigidbody3D::friction).Range(0, 10, 0.01)
     .AddFloat("maxFallSpeed", &Rigidbody3D::maxFallSpeed).Range(0, kBig, 0.5).Tooltip("Terminal fall speed (0 = no limit)")
     .AddBool("freezeX", &Rigidbody3D::freezeX)
     .AddBool("freezeY", &Rigidbody3D::freezeY)
     .AddBool("freezeZ", &Rigidbody3D::freezeZ)
     .AddBool("freezeRotation", &Rigidbody3D::freezeRotation)
     .AddBool("allowSleep", &Rigidbody3D::allowSleep)
     .AddBool("continuousCollision", &Rigidbody3D::continuousCollision)
     .AddFloat("rollingResistance", &Rigidbody3D::rollingResistance).Range(0, 1, 0.005)
         .Tooltip("How quickly a rolling ball or wheel slows down (Improved physics quality). 0 rolls on, 0.03 stops a ball in about 15 seconds")
     .AddBool("compoundChildren", &Rigidbody3D::compoundChildren)
         .Tooltip("Use the colliders on child objects as part of this body (Improved physics quality): a table made of a top and four legs")
     .Section("Runtime")
     .AddVec3("velocity", &Rigidbody3D::velocity).RuntimeOnly().Tooltip("Current velocity (live state, not saved)")
     .AddVec3("angularVelocity", &Rigidbody3D::angularVelocity).RuntimeOnly().Tooltip("Radians per second (live state, not saved)")
     .AddBool("sleeping", &Rigidbody3D::sleeping).ReadOnly().RuntimeOnly()
     .AddBool("groundedOnTerrain", &Rigidbody3D::groundedOnTerrain).ReadOnly().RuntimeOnly();
    b.Commit();
}

// ---- Colliders ----------------------------------------------------------------------------------------

// `autoFit` only means something for the box, circle and capsule (the scene file
// keeps it for those three), so edge and polygon colliders leave it out.
template <class C>
void Collider2DCommon(PropertyBuilder<C>& b, bool withAutoFit = true) {
    b.Section("Collider")
     .AddVec2("offset", &Collider2D::offset).Tooltip("Offset from the Transform, in local units")
     .AddBool("isTrigger", &Collider2D::isTrigger).Tooltip("Detects overlaps without pushing objects apart")
     .AddInt("layer", &Collider2D::layer).Range(0, 31).Tooltip("Collision layer");
    if (withAutoFit) b.AddBool("autoFit", &Collider2D::autoFit).Tooltip("Keep the collider matched to the sprite bounds");
    b.AddFloat("contactOffset", &Collider2D::contactOffset).Range(0, 1, 0.005).Tooltip("A skin of this many units: the collider counts as that much thicker when it touches something (0 = the exact shape)");
    b.Section("Physics material")
     .AddFloat("friction", &Collider2D::friction).Range(-1, 10, 0.01).Tooltip("-1 = use the Rigidbody's friction; 0 is ice")
     .AddFloat("bounciness", &Collider2D::bounciness).Range(-1, 1, 0.01).Tooltip("-1 = use the Rigidbody's bounciness; 1 is a super ball")
     .AddEnum("frictionCombine", &Collider2D::frictionCombine, {"Default", "Average", "Minimum", "Multiply", "Maximum"})
         .Tooltip("How this friction mixes with the one it touches (Default = geometric mean)")
     .AddEnum("bounceCombine", &Collider2D::bounceCombine, {"Default", "Average", "Minimum", "Multiply", "Maximum"})
         .Tooltip("How this bounciness mixes with the one it touches (Default = the larger)");
    b.Section("Trigger filter")
     .AddString("triggerTag", &Collider2D::triggerTag).Tooltip("A trigger reacts only to objects with this tag (empty = any)")
     .AddInt("triggerLayers", &Collider2D::triggerLayers).Tooltip("Bit n set = layer n sets the trigger off");
}

template <class C>
void Collider3DCommon(PropertyBuilder<C>& b) {
    b.Section("Collider")
     .AddVec3("offset", &Collider3D::offset).Tooltip("Offset from the Transform, in local units")
     .AddBool("isTrigger", &Collider3D::isTrigger).Tooltip("Detects overlaps without pushing objects apart")
     .AddInt("layer", &Collider3D::layer).Range(0, 31).Tooltip("Collision layer")
     .AddBool("autoFit", &Collider3D::autoFit).Tooltip("Keep the collider matched to the mesh bounds")
     .AddFloat("contactOffset", &Collider3D::contactOffset).Range(0, 1, 0.005).Tooltip("A skin of this many metres: the collider counts as that much thicker when it touches something (0 = the exact shape)")
     .Section("Physics material")
     .AddFloat("friction", &Collider3D::friction).Range(-1, 10, 0.01).Tooltip("-1 = use the Rigidbody's friction; 0 is ice")
     .AddFloat("bounciness", &Collider3D::bounciness).Range(-1, 1, 0.01).Tooltip("-1 = use the Rigidbody's bounciness; 1 is a super ball")
     .AddEnum("frictionCombine", &Collider3D::frictionCombine, {"Default", "Average", "Minimum", "Multiply", "Maximum"})
         .Tooltip("How this friction mixes with the one it touches (Default = geometric mean)")
     .AddEnum("bounceCombine", &Collider3D::bounceCombine, {"Default", "Average", "Minimum", "Multiply", "Maximum"})
         .Tooltip("How this bounciness mixes with the one it touches (Default = the larger)")
     .Section("Trigger filter")
     .AddString("triggerTag", &Collider3D::triggerTag).Tooltip("A trigger reacts only to objects with this tag (empty = any)")
     .AddInt("triggerLayers", &Collider3D::triggerLayers).Tooltip("Bit n set = layer n sets the trigger off");
}

void RegisterColliders2D() {
    {
        PropertyBuilder<BoxCollider2D> b("BoxCollider2D", "boxcollider2d", "Physics 2D");
        b.AddVec2("size", &BoxCollider2D::size).Range(0, kBig, 0.1);
        Collider2DCommon(b);
        b.Commit();
    }
    {
        PropertyBuilder<CircleCollider2D> b("CircleCollider2D", "circlecollider2d", "Physics 2D");
        b.AddFloat("radius", &CircleCollider2D::radius).Range(0, kBig, 0.05);
        Collider2DCommon(b);
        b.Commit();
    }
    {
        PropertyBuilder<CapsuleCollider2D> b("CapsuleCollider2D", "capsulecollider2d", "Physics 2D");
        b.AddVec2("size", &CapsuleCollider2D::size).Range(0, kBig, 0.1)
         .AddEnum("direction", &CapsuleCollider2D::direction, {"Vertical", "Horizontal"});
        Collider2DCommon(b);
        b.Commit();
    }
    // Edge and polygon point lists are not properties (they are edited in the Scene view).
    {
        PropertyBuilder<EdgeCollider2D> b("EdgeCollider2D", "edgecollider2d", "Physics 2D");
        b.AddBool("oneWay", &EdgeCollider2D::oneWay).Tooltip("Blocks only bodies approaching from the normal's side")
         .AddVec2("oneWayNormal", &EdgeCollider2D::oneWayNormal);
        Collider2DCommon(b, false);
        b.Commit();
    }
    {
        PropertyBuilder<PolygonCollider2D> b("PolygonCollider2D", "polygoncollider2d", "Physics 2D");
        Collider2DCommon(b, false);
        b.Commit();
    }
    {
        PropertyBuilder<CompositeCollider2D> b("CompositeCollider2D", "compositecollider2d", "Physics 2D");
        b.AddString("parts", &CompositeCollider2D::parts).Tooltip("The shapes it is made of, one per ';': circle x y radius; box x y width height angle; capsule x y radius length angle; polygon x y x y x y ...");
        Collider2DCommon(b, false);
        b.Commit();
    }
}

void RegisterColliders3D() {
    {
        PropertyBuilder<BoxCollider3D> b("BoxCollider3D", "boxcollider3d", "Physics 3D");
        b.AddVec3("size", &BoxCollider3D::size).Range(0, kBig, 0.1).Tooltip("Width, height and depth in metres (default 1 x 1 x 1)");
        Collider3DCommon(b);
        b.Commit();
    }
    {
        PropertyBuilder<SphereCollider3D> b("SphereCollider3D", "spherecollider3d", "Physics 3D");
        b.AddFloat("radius", &SphereCollider3D::radius).Range(0, kBig, 0.05).Tooltip("Ball radius in metres (default 0.5)");
        Collider3DCommon(b);
        b.Commit();
    }
    {
        PropertyBuilder<CapsuleCollider3D> b("CapsuleCollider3D", "capsulecollider3d", "Physics 3D");
        b.AddFloat("radius", &CapsuleCollider3D::radius).Range(0, kBig, 0.05).Tooltip("Width of the round ends, in metres")
         .AddFloat("height", &CapsuleCollider3D::height).Range(0, kBig, 0.1).Tooltip("Tip to tip, in metres")
         .AddEnum("axis", &CapsuleCollider3D::axis, {"X", "Y", "Z"}).Tooltip("The long axis");
        Collider3DCommon(b);
        b.Commit();
    }
    {
        PropertyBuilder<CylinderCollider3D> b("CylinderCollider3D", "cylindercollider3d", "Physics 3D");
        b.AddFloat("radius", &CylinderCollider3D::radius).Range(0, kBig, 0.05).Tooltip("Radius of the round side, in metres")
         .AddFloat("height", &CylinderCollider3D::height).Range(0, kBig, 0.1).Tooltip("Flat end to flat end, in metres")
         .AddEnum("axis", &CylinderCollider3D::axis, {"X", "Y", "Z"}).Tooltip("The long axis");
        Collider3DCommon(b);
        b.Commit();
    }
    {
        PropertyBuilder<ConeCollider3D> b("ConeCollider3D", "conecollider3d", "Physics 3D");
        b.AddFloat("radius", &ConeCollider3D::radius).Range(0, kBig, 0.05).Tooltip("How wide the round base is, in metres (default 0.5)")
         .AddFloat("height", &ConeCollider3D::height).Range(0, kBig, 0.1).Tooltip("Base to tip, in metres (default 1)")
         .AddEnum("axis", &ConeCollider3D::axis, {"X", "Y", "Z"}).Tooltip("Which way the tip points (the positive side of this axis)");
        Collider3DCommon(b);
        b.Commit();
    }
    {
        PropertyBuilder<ConvexHullCollider3D> b("ConvexHullCollider3D", "convexhullcollider3d", "Physics 3D");
        b.AddString("points", &ConvexHullCollider3D::points).Tooltip("The corner points as text: x y z; x y z; ... The collider is the shrink-wrap around them. Use Wrap Around Mesh to fill it in");
        Collider3DCommon(b);
        b.Commit();
    }
    {
        PropertyBuilder<PlaneCollider3D> b("PlaneCollider3D", "planecollider3d", "Physics 3D");
        Collider3DCommon(b);
        b.Commit();
    }
    {
        PropertyBuilder<CompoundCollider3D> b("CompoundCollider3D", "compoundcollider3d", "Physics 3D");
        b.AddString("parts", &CompoundCollider3D::parts).Tooltip("The shapes it is made of, one per ';': kind px py pz rx ry rz a b c axis. Kinds: box (a b c = size), sphere (a = radius), capsule / cylinder / cone (a = radius, b = height, axis 0/1/2)");
        Collider3DCommon(b);
        b.Commit();
    }
    {
        PropertyBuilder<HeightfieldCollider3D> b("HeightfieldCollider3D", "heightfieldcollider3d", "Physics 3D");
        b.AddInt("columns", &HeightfieldCollider3D::columns).Range(2, 2048, 1).Tooltip("Height samples along X, 2 to 2048 (default 2)")
         .AddInt("rows", &HeightfieldCollider3D::rows).Range(2, 2048, 1).Tooltip("Height samples along Z, 2 to 2048 (default 2)")
         .AddFloat("cellX", &HeightfieldCollider3D::cellX).Range(0.01, kBig, 0.1).Tooltip("Metres between samples along X (default 1)")
         .AddFloat("cellZ", &HeightfieldCollider3D::cellZ).Range(0.01, kBig, 0.1).Tooltip("Metres between samples along Z (default 1)")
         .AddFloat("heightScale", &HeightfieldCollider3D::heightScale).Range(-kBig, kBig, 0.05).Tooltip("Multiplies every height, a plain number (default 1)")
         .AddString("heights", &HeightfieldCollider3D::heights).Tooltip("columns x rows heights in metres, row after row, at most 4 million numbers");
        Collider3DCommon(b);
        b.Commit();
    }
    {
        PropertyBuilder<MeshCollider3D> b("MeshCollider3D", "meshcollider3d", "Physics 3D");
        b.AddVec3("size", &MeshCollider3D::size).Range(0, kBig, 0.1)
         .Tooltip("Fallback box, used only when the object has no mesh with triangles");
        Collider3DCommon(b);
        b.Commit();
    }
}

// ---- AudioSource ---------------------------------------------------------------------------------------------
// The loaded clip data (`clip`) is not a property; the clip file path is.

void RegisterAudioSource() {
    PropertyBuilder<AudioSource> b("AudioSource", "audio", "Audio");
    b.AddAssetPath("clipPath", &AudioSource::clipPath, "audio").Tooltip("Audio file to play (WAV, OGG, MP3 or FLAC)")
     .AddFloat("volume", &AudioSource::volume).Range(0, 1, 0.01)
     .AddFloat("pitch", &AudioSource::pitch).Range(0.01, 8, 0.01).Tooltip("Speed and pitch together")
     .AddFloat("pan", &AudioSource::pan).Range(-1, 1, 0.01).Tooltip("-1 left, 0 centre, 1 right")
     .AddEnum("group", &AudioSource::group, {"SFX", "Music", "UI", "Voice"}).Tooltip("Mixer group")
     .AddBool("loop", &AudioSource::loop)
     .AddBool("playOnAwake", &AudioSource::playOnAwake)
     .AddBool("stream", &AudioSource::stream).Tooltip("Play the file in small pieces as it plays instead of loading it whole: for long music")
     .AddFloat("lowPass", &AudioSource::lowPass).Range(10, AudioSource::kLowPassOff, 10).Tooltip("Cutoff in Hz; the top of the range leaves the sound untouched")
     .Section("3D sound")
     .AddBool("spatial", &AudioSource::spatial)
     .AddFloat("minDistance", &AudioSource::minDistance).Range(0, kBig, 0.5)
     .AddFloat("maxDistance", &AudioSource::maxDistance).Range(0, kBig, 0.5)
     .AddEnum("rolloff", &AudioSource::rolloff, {"Linear", "Inverse", "Logarithmic"})
     .AddBool("doppler", &AudioSource::doppler).Tooltip("Raise the pitch when this sound or the listener is moving closer, and lower it when moving apart")
     .AddFloat("dopplerScale", &AudioSource::dopplerScale).Range(0, 5, 0.05).Tooltip("1 matches real speed. 0 is no shift. Higher exaggerates it")
     .AddBool("occlude", &AudioSource::occlude).Tooltip("A wall between this and the listener makes the sound quieter and muffled")
     .AddFloat("occlusionVolume", &AudioSource::occlusionVolume).Range(0, 1, 0.01).Tooltip("How loud it stays when a wall is in the way. 1 is no quieter")
     .AddFloat("occlusionLowPass", &AudioSource::occlusionLowPass).Range(10, AudioSource::kLowPassOff, 10).Tooltip("How muffled it is behind a wall, in Hz. Lower is duller")
     .AddBool("distanceLowPass", &AudioSource::distanceLowPass).Tooltip("Far sounds get muffled. Off keeps the tone the same at every distance")
     .AddFloat("distanceLowPassHz", &AudioSource::distanceLowPassHz).Range(10, AudioSource::kLowPassOff, 10).Tooltip("Cutoff at the far edge, in Hz. The muffling follows a curve that stays bright up close");
    b.Commit();
}

// ---- ParticleSystem -----------------------------------------------------------------------------------------------
// The color gradient and the size and speed curves are not properties (they are
// lists of keys); everything else the scene file keeps is.

void RegisterParticleSystem() {
    using PS = ParticleSystem;
    PropertyBuilder<PS> b("ParticleSystem", "particles", "Rendering");
    b.Section("Emission")
     .AddBool("playing", &PS::playing)
     .AddFloat("emissionRate", &PS::emissionRate).Range(0, kBig, 1).Tooltip("Particles per second")
     .AddInt("maxParticles", &PS::maxParticles).Range(0, 100000)
     .AddFloat("duration", &PS::duration).Range(0, kBig, 0.1).Tooltip("Seconds of emission per cycle (0 = forever)")
     .AddBool("loop", &PS::loop)
     .AddInt("burstCount", &PS::burstCount).Range(0, 100000).Tooltip("Particles in the one-shot burst (0 = none)")
     .AddFloat("burstTime", &PS::burstTime).Range(0, kBig, 0.1)
     .AddInt("seed", &PS::seed).Tooltip("Random seed: the same seed gives the same effect")
     .Section("Shape")
     .AddEnum("shape", &PS::shape, {"Point", "Circle", "Sphere", "Box", "Cone", "Edge"})
     .AddFloat("shapeRadius", &PS::shapeRadius).Range(0, kBig, 0.05)
     .AddFloat("shapeAngle", &PS::shapeAngle).Range(0, 180, 0.5).Tooltip("Cone half-angle in degrees")
     .AddVec3("boxSize", &PS::boxSize).Range(0, kBig, 0.1)
     .Section("Start values")
     .AddFloat("startLifetime", &PS::startLifetime).Range(0, 10000, 0.05)
     .AddFloat("startLifetimeRandom", &PS::startLifetimeRandom).Range(0, 10000, 0.05)
     .AddFloat("startSize", &PS::startSize).Range(0, 10000, 0.01)
     .AddFloat("startSizeRandom", &PS::startSizeRandom).Range(0, 10000, 0.01)
     .AddColor("startColor", &PS::startColor).Range(0, 1, 0.01)
     .AddVec3("startVelocity", &PS::startVelocity).Range(-kBig, kBig, 0.1)
     .AddFloat("velocityRandom", &PS::velocityRandom).Range(0, kBig, 0.1)
     .AddFloat("speedRandom", &PS::speedRandom).Range(0, kBig, 0.05)
     .Section("Appearance")
     .AddAssetPath("texture", &PS::texture, "image")
     .AddEnum("renderMode", &PS::renderMode, {"Billboard", "Stretch"})
     .AddFloat("stretchScale", &PS::stretchScale).Range(0, 1000, 0.01)
     .AddFloat("lighting", &PS::lighting).Range(0, 1, 0.01).Tooltip("How much the scene's light colours the particles: 1 = lit like smoke or dust (sun, lamps, ambient light), 0 = they shine by themselves (fire, sparks)")
     .AddBool("receiveShadows", &PS::receiveShadows).Tooltip("Lit particles go dark in the sun's shadow")
     .AddFloat("softness", &PS::softness).Range(0, 100, 0.01).Tooltip("Soft edge: the particle fades over this many metres where it meets the ground or an object (0 = a hard line)")
     .AddBool("castShadows", &PS::castShadows).Tooltip("The particles block part of the light: smoke and dust cast soft, partial shadows")
     .AddInt("sheetColumns", &PS::sheetColumns).Range(1, 64).Tooltip("Flipbook: the picture's frames across (1 = the whole picture)").Default(PropertyValue::MakeInt(1))
     .AddInt("sheetRows", &PS::sheetRows).Range(1, 64).Tooltip("Flipbook: the picture's frames down").Default(PropertyValue::MakeInt(1))
     .AddFloat("sheetCycles", &PS::sheetCycles).Range(0.01f, 1000, 0.1).Tooltip("Flipbook: how many times the frames play over a particle's life")
     .AddBool("sheetBlend", &PS::sheetBlend).Tooltip("Flipbook: mix each frame into the next (smooth instead of stepping)")
     .AddFloat("startRotation", &PS::startRotation).Range(-3600, 3600, 1)
     .AddFloat("startRotationRandom", &PS::startRotationRandom).Range(0, 3600, 1)
     .AddFloat("rotationSpeed", &PS::rotationSpeed).Range(-36000, 36000, 1)
     .AddFloat("rotationSpeedRandom", &PS::rotationSpeedRandom).Range(0, 36000, 1)
     .Section("Over lifetime")
     .AddColor("endColor", &PS::endColor).Range(0, 1, 0.01)
     .AddBool("colorOverLife", &PS::colorOverLife)
     .AddFloat("endSize", &PS::endSize).Range(0, 10000, 0.01)
     .AddBool("sizeOverLife", &PS::sizeOverLife)
     .AddBool("fadeOverLife", &PS::fadeOverLife)
     .AddBool("speedOverLife", &PS::speedOverLife)
     .Section("Forces")
     .AddVec3("gravity", &PS::gravity).Range(-kBig, kBig, 0.1)
     .AddFloat("gravityModifier", &PS::gravityModifier).Range(-1000, 1000, 0.05)
     .AddFloat("damping", &PS::damping).Range(0, 1000, 0.01)
     .AddFloat("windInfluence", &PS::windInfluence).Range(0, 100, 0.05).Tooltip("Affected by wind: 0 ignores the wind, 1 drifts at the wind's speed (weather and Wind Zones)")
     .Section("Motion")
     .AddEnum("simulationSpace", &PS::simulationSpace, {"World", "Local"})
     .AddFloat("inheritVelocity", &PS::inheritVelocity).Range(0, 100, 0.05)
     .AddFloat("noiseStrength", &PS::noiseStrength).Range(0, 10000, 0.05)
     .AddFloat("noiseFrequency", &PS::noiseFrequency).Range(0, 10000, 0.05)
     .AddFloat("noiseScroll", &PS::noiseScroll).Range(-10000, 10000, 0.05)
     .AddFloat("orbitSpeed", &PS::orbitSpeed).Range(-36000, 36000, 1)
     .AddVec3("orbitAxis", &PS::orbitAxis).Range(-1, 1, 0.01)
     .AddFloat("vortexStrength", &PS::vortexStrength).Range(-10000, 10000, 0.05)
     .AddFloat("vortexPull", &PS::vortexPull).Range(-10000, 10000, 0.05)
     .Section("Ground collision")
     .AddBool("collision", &PS::collision)
     .AddFloat("collisionY", &PS::collisionY).Range(-kBig, kBig, 0.1)
     .AddFloat("bounce", &PS::bounce).Range(0, 1, 0.01)
     .AddFloat("collisionFriction", &PS::collisionFriction).Range(0, 1, 0.01)
     .AddFloat("collisionLifeLoss", &PS::collisionLifeLoss).Range(0, 1, 0.01)
     .AddBool("collideTerrain", &PS::collideTerrain).Tooltip("With collision on, also bounce off every Terrain in the scene (hills and slopes)")
     .AddBool("collideSeen", &PS::collideSeen).Tooltip("With collision on, also bounce off whatever the camera sees (walls, props, characters); only where the camera saw it, a frame or two late");
    b.Commit();
}

// ---- Small gameplay helpers ---------------------------------------------------------------------------

void RegisterSimpleBehaviours() {
    {
        PropertyBuilder<Mover> b("Mover", "mover", "Gameplay");
        b.AddVec3("velocity", &Mover::velocity).Range(-kBig, kBig, 0.1).Tooltip("Units per second, read in the chosen space")
         .AddEnum("space", &Mover::space, {"Local", "World", "Self"}).Tooltip("Local: the parent's frame. World: scene axes. Self: the object's own axes");
        b.Commit();
    }
    {
        PropertyBuilder<Spinner> b("Spinner", "spinner", "Gameplay");
        b.AddVec3("angularVelocity", &Spinner::angularVelocity).Range(-36000, 36000, 1).Tooltip("Degrees per second: the vector is the axis of spin, its length the speed")
         .AddEnum("space", &Spinner::space, {"Local", "World", "Self"}).Tooltip("Self: the object's own axes. Local: the parent's. World: the scene's");
        b.Commit();
    }
    {
        PropertyBuilder<Lifetime> b("Lifetime", "lifetime", "Gameplay");
        b.AddFloat("seconds", &Lifetime::seconds).Range(0, 1000000, 0.1).Tooltip("Seconds until the object is destroyed");
        b.Commit();
    }
    {
        PropertyBuilder<CameraFollow> b("CameraFollow", "camerafollow", "Camera");
        b.AddString("targetName", &CameraFollow::targetName).Tooltip("Name of the object to follow")
         .AddVec3("offset", &CameraFollow::offset).Range(-kBig, kBig, 0.1).Tooltip("Position relative to the target")
         .AddFloat("smoothing", &CameraFollow::smoothing).Range(0, 1000, 0.1).Tooltip("Higher is snappier; 0 snaps at once")
         .AddBool("keepInside", &CameraFollow::keepInside).Tooltip("Keep the picture inside the box below (a 2D level's edges)")
         .AddVec2("boundsMin", &CameraFollow::boundsMin).Range(-kBig, kBig, 0.5).Tooltip("The box's lower left corner")
         .AddVec2("boundsMax", &CameraFollow::boundsMax).Range(-kBig, kBig, 0.5).Tooltip("The box's upper right corner");
        b.Commit();
    }
}

// ---- UI: Canvas and UIPanel ----------------------------------------------------------------------------------
// The other widgets (button, text, image, slider ...) are in BuiltinPropertiesUI.cpp.

void RegisterCanvas() {
    PropertyBuilder<Canvas> b("Canvas", "canvas", "UI");
    b.AddEnum("scaleMode", &Canvas::scaleMode, {"ConstantPixelSize", "ScaleWithScreenSize", "ConstantPhysicalSize"})
     .AddVec2("referenceResolution", &Canvas::referenceResolution).Range(1, 100000, 1).Tooltip("The resolution the layout was designed at")
     .AddFloat("referenceDpi", &Canvas::referenceDpi).Range(1, 2000, 1)
         .Tooltip("Constant Physical Size: design pixels per inch (160 = Android's dp, about an iOS point)")
     .AddEnum("screenMatch", &Canvas::screenMatch, {"MatchWidthOrHeight", "Expand", "Shrink"})
     .AddFloat("matchWidthOrHeight", &Canvas::matchWidthOrHeight).Range(0, 1, 0.01).Tooltip("0 follows the width, 1 the height")
     .AddFloat("scaleFactor", &Canvas::scaleFactor).Range(0.01, 100, 0.05).Tooltip("An extra UI zoom")
     .AddInt("sortOrder", &Canvas::sortOrder).Range(-100000, 100000).Tooltip("Higher draws on top")
     .AddBool("visible", &Canvas::visible)
     .AddFloat("opacity", &Canvas::opacity).Range(0, 1, 0.01)
     .Section("World space")
     .AddBool("worldSpace", &Canvas::worldSpace).Tooltip("Lives on a plane in the 3D world instead of the screen")
     .AddVec2("designResolution", &Canvas::designResolution).Range(1, 100000, 1)
     .AddFloat("worldPixelsPerUnit", &Canvas::worldPixelsPerUnit).Range(0.01, 100000, 1)
     .AddBool("billboard", &Canvas::billboard).Tooltip("Always face the camera");
    b.Commit();
}

void RegisterUIPanel() {
    PropertyBuilder<UIPanel> b("UIPanel", "uipanel", "UI");
    b.AddVec2("position", &UIPanel::position).Range(-kBig, kBig, 1).Tooltip("Pixels from the anchor (margins for a stretch anchor)")
     .AddVec2("size", &UIPanel::size).Range(-kBig, kBig, 1)
     .AddEnum("anchor", &UIPanel::anchor, AnchorNames())
     .AddColor("color", &UIPanel::color).Range(0, 1, 0.01)
     .AddEnum("shape", &UIPanel::shape, ShapeNames())
     .AddFloat("cornerRadius", &UIPanel::cornerRadius).Range(0, 10000, 1)
     .AddInt("cornerMask", &UIPanel::cornerMask).Range(0, 15).Tooltip("Bits for the corners that are rounded: 1 top-left, 2 top-right, 4 bottom-right, 8 bottom-left")
     .Section("Border")
     .AddFloat("borderWidth", &UIPanel::borderWidth).Range(0, 1000, 0.5)
     .AddColor("borderColor", &UIPanel::borderColor).Range(0, 1, 0.01)
     .Section("Gradient")
     .AddBool("useGradient", &UIPanel::useGradient)
     .AddEnum("gradientDir", &UIPanel::gradientDir, {"Vertical", "Horizontal", "DiagonalDown", "DiagonalUp"})
     .AddColor("colorBottom", &UIPanel::colorBottom).Range(0, 1, 0.01)
     .Section("Outline")
     .AddFloat("outlineWidth", &UIPanel::outlineWidth).Range(0, 1000, 0.5).Tooltip("A ring drawn outside the panel edge")
     .AddColor("outlineColor", &UIPanel::outlineColor).Range(0, 1, 0.01)
     .Section("Highlight")
     .AddBool("topHighlight", &UIPanel::topHighlight).Tooltip("A light band along the inside top edge")
     .AddColor("highlightColor", &UIPanel::highlightColor).Range(0, 1, 0.01)
     .Section("Shadow")
     .AddBool("shadow", &UIPanel::shadow)
     .AddColor("shadowColor", &UIPanel::shadowColor).Range(0, 1, 0.01)
     .AddVec2("shadowOffset", &UIPanel::shadowOffset).Range(-10000, 10000, 1)
     .AddFloat("shadowSoftness", &UIPanel::shadowSoftness).Range(0, 1000, 0.5)
     .Section("Input")
     .AddBool("blocksPointer", &UIPanel::blocksPointer).Tooltip("Widgets drawn under this panel cannot be hovered or clicked through it");
    b.Commit();
}

} // namespace

namespace detail {
void RegisterBuiltinPropertyTable() {
    RegisterGameObject();
    RegisterTransform();
    RegisterCamera();
    RegisterCameraRigs();
    RegisterLight();
    RegisterReflectionProbe();
    RegisterSpriteRenderer();
    RegisterMeshRenderer();
    RegisterRigidbody2D();
    RegisterRigidbody3D();
    RegisterColliders2D();
    RegisterColliders3D();
    RegisterAudioSource();
    RegisterParticleSystem();
    RegisterSimpleBehaviours();
    RegisterCanvas();
    RegisterUIPanel();
    RegisterGameplayProperties();
    RegisterUIProperties();
}
} // namespace detail

} // namespace okay
