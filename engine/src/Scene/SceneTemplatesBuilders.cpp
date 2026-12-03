// Bodies moved out of the header (docs/engine/modularization_plan.md section 3.1).
#include "okay/Scene/SceneTemplates.hpp"

namespace okay {
namespace Templates {

void AddTemplateHoldables(Scene& scene, GameObject* player) {
    if (!player) return;
    if (player->tag.empty()) player->tag = "Player";
    if (!player->GetComponent<FirstPersonHands>()) player->AddComponent<FirstPersonHands>();
    if (!player->GetComponent<ProceduralObjectHolding>()) player->AddComponent<ProceduralObjectHolding>();
    if (!player->GetComponent<HoldPrompt>()) {
        auto* prompt = player->AddComponent<HoldPrompt>();
        prompt->dropKey = 'e';
        prompt->altDropKey = 'g';
    }

    auto prop = [&](const char* name, const Vec3& pos, const Vec3& scale, Color color, bool twoHanded) {
        GameObject* g = scene.CreateGameObject(name);
        g->transform->localPosition = pos;
        g->transform->localScale = scale;
        auto* mr = g->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Cube();
        mr->color = color;
        g->AddComponent<BoxCollider3D>();
        g->AddComponent<Rigidbody3D>()->bodyType = Rigidbody3D::BodyType::Dynamic;
        auto* ho = g->AddComponent<HoldableObject>();
        if (twoHanded) {
            ho->ApplyPreset(HoldableObject::Preset::CarryFront);
            ho->weight = 3.0f;
        } else {
            ho->ApplyPreset(HoldableObject::Preset::OneHandRight);
            ho->weight = 0.3f;   // small enough to stay one hand (a "crate" name would not)
        }
        auto* pk = g->AddComponent<ItemPickup>();
        pk->item = twoHanded ? "crate" : "block";
        pk->holdInHands = true;
        pk->interactKey = 'e';
        pk->pickupOnTouch = false;
        pk->autoRadius = 0.0f;
        pk->interactRange = 3.0f;
    };
    // In front of the spawn (yaw 0 looks down -Z), a few metres apart so aiming
    // at one does not land on the other. The block sits nearer the centre line.
    prop("Block", {0.55f, 0.16f, -2.4f}, {0.28f, 0.28f, 0.28f}, Color::FromBytes(214, 140, 48), false);
    prop("Carry Crate", {-2.8f, 0.26f, -2.6f}, {0.62f, 0.48f, 0.48f}, Color::FromBytes(176, 122, 72), true);

    if (!scene.Find("Hold Prompt")) {
        GameObject* label = scene.CreateGameObject("Hold Prompt");
        auto* tr = label->AddComponent<TextRenderer>();
        tr->text.clear();
        tr->screenSpace = true;
        tr->anchor = UIAnchor::BottomCenter;
        tr->align = 1;
        tr->vcenter = true;
        tr->wrap = true;
        tr->screenPos = {0.0f, -72.0f};
        tr->size = {640.0f, 48.0f};
        tr->pixelSize = 2.4f;
        tr->color = Color::White;
        tr->outline = true;
        tr->shadow = true;
        tr->background = false;
        tr->backgroundColor = Color::FromBytes(0, 0, 0, 170);
    }
}

GameObject* AddTopDown2DPlayer(Scene& scene, const Vec3& pos) {
    GameObject* player = scene.CreateGameObject("Player");
    player->transform->localPosition = pos;
    auto* sr = player->AddComponent<SpriteRenderer>();
    sr->color = Color::FromBytes(90, 170, 240);
    auto* rb = player->AddComponent<Rigidbody2D>();
    rb->bodyType = Rigidbody2D::BodyType::Dynamic;
    rb->gravityScale = 0.0f;                 // top-down: no falling
    player->AddComponent<BoxCollider2D>();
    player->AddComponent<TopDownController2D>();

    // An orthographic camera that follows the player (2D view).
    GameObject* camObj = scene.Find("MainCamera");
    if (!camObj) camObj = scene.CreateGameObject("MainCamera");
    auto* cam = camObj->GetComponent<Camera>();
    if (!cam) cam = camObj->AddComponent<Camera>();
    cam->projection = Camera::Projection::Orthographic;
    cam->orthographicSize = 6.0f;
    cam->main = true;
    if (!camObj->GetComponent<CameraFollow>()) {
        auto* follow = camObj->AddComponent<CameraFollow>();
        follow->targetName = "Player";
        follow->offset = {0, 0, 0};
        follow->smoothing = 6.0f;
    }
    return player;
}

void WireCharacterIK(GameObject* player, Character* pc) {
    if (!pc) return;
    pc->separateParts = true;
    if (!pc->PartsBuilt()) pc->BuildParts();
    // Bone indices (see Character.cpp): hips=0; L thigh/shin/foot = 9/10/11; R = 12/13/14.
    auto T = [&](int b) -> Transform* { GameObject* g = pc->Part(b); return g ? g->transform : nullptr; };
    auto* fik = player->AddComponent<FootIK>();
    fik->leftHip  = T(9);  fik->leftKnee  = T(10); fik->leftFoot  = T(11);
    fik->rightHip = T(12); fik->rightKnee = T(13); fik->rightFoot = T(14);
    fik->pelvis = T(0);
    fik->useRaycast = true; fik->weight = 1.0f;
    // Full plant setup out of the box: sink the pelvis so a downhill foot reaches,
    // press feet onto lower ground, and tilt soles to the slope — this is what makes
    // foot IK VISIBLE on stairs and slopes (lift-only barely reads on flat ground).
    fik->adjustPelvis = true; fik->plantDown = true; fik->alignToGround = true;
    fik->orient = true;   // turn the thigh and shin parts with the joints, or they come apart
    fik->maxPelvisShift = 0.35f;
    fik->hipLimit = IKJointLimit::Hip(); fik->kneeLimit = IKJointLimit::Knee();
    auto* rm = player->AddComponent<RootMotion>();
    rm->rootNode = T(0);
    // The scene file keeps the hips by NAME (the rig itself is rebuilt on load), so a pointer alone is lost on the first
    // save and reopen: Foot IK finds its bones again by path, root motion only by this name.
    if (Transform* hips = T(0)) if (hips->gameObject) rm->rootNodeName = hips->gameObject->name;
    rm->mode = (int)RootMotion::Mode::Disabled;
}

void Platformer(Scene& scene) {
    scene.Clear();
    scene.SetName("Platformer");

    GameObject* camObj = scene.CreateGameObject("MainCamera");
    auto* cam = camObj->AddComponent<Camera>();
    cam->projection = Camera::Projection::Orthographic;
    cam->orthographicSize = 6.0f;
    cam->main = true;
    auto* follow = camObj->AddComponent<CameraFollow>();
    follow->targetName = "Player";
    follow->offset = {0, 1, 0};
    follow->smoothing = 5.0f;

    GameObject* player = scene.CreateGameObject("Player");
    player->transform->localPosition = {0, 1, 0};
    auto* psr = player->AddComponent<SpriteRenderer>();
    psr->color = Color::FromBytes(80, 160, 240);
    auto* rb = player->AddComponent<Rigidbody2D>();
    rb->bodyType = Rigidbody2D::BodyType::Dynamic;
    player->AddComponent<BoxCollider2D>();
    // Movement: left/right + jump (Space / W), no scripting needed. This was the
    // missing piece — the player had a body but nothing drove it.
    auto* cc = player->AddComponent<CharacterController2D>();
    cc->mode = CharacterController2D::Mode::Platformer;
    cc->speed = 5.0f;
    cc->jumpForce = 9.0f;

    GameObject* ground = scene.CreateGameObject("Ground");
    ground->transform->localPosition = {0, -3, 0};
    auto* gsr = ground->AddComponent<SpriteRenderer>();
    gsr->color = Color::FromBytes(90, 110, 90);
    gsr->size = {20, 1};
    auto* gbc = ground->AddComponent<BoxCollider2D>();
    gbc->size = {20, 1};
    auto* grb = ground->AddComponent<Rigidbody2D>();
    grb->bodyType = Rigidbody2D::BodyType::Static;

    GameObject* coin = scene.CreateGameObject("Coin");
    coin->transform->localPosition = {4, 0, 0};
    auto* csr = coin->AddComponent<SpriteRenderer>();
    csr->color = Color::FromBytes(240, 210, 70);
    csr->size = {0.6f, 0.6f};
    coin->AddComponent<Spinner>()->angularVelocity = {0, 0, 120};
}

void Platformer3D(Scene& scene) {
    scene.Clear();
    scene.SetName("Platformer 3D");

    GameObject* camObj = scene.CreateGameObject("MainCamera");
    auto* cam = camObj->AddComponent<Camera>();
    cam->projection = Camera::Projection::Perspective;
    cam->main = true;
    camObj->transform->localPosition = {0, 6, 12};
    camObj->transform->localRotation = Quat::Euler({-25, 0, 0});
    // Follow the player (keeps the same down-tilt; just trails its position).
    auto* follow = camObj->AddComponent<CameraFollow>();
    follow->targetName = "Player";
    follow->offset = {0, 6, 12};
    follow->smoothing = 6.0f;

    GameObject* light = scene.CreateGameObject("Directional Light");
    light->AddComponent<Light>();
    light->transform->localRotation = Quat::Euler({50, -30, 0});

    GameObject* ground = scene.CreateGameObject("Ground");
    ground->transform->localPosition = {0, -0.5f, 0};
    ground->transform->localScale = {24, 1, 24};
    auto* gmr = ground->AddComponent<MeshRenderer>();
    gmr->mesh = Mesh::Cube();        // solid block floor (visible ground == collider shape)
    gmr->color = Color::FromBytes(90, 110, 90);
    auto* gbc = ground->AddComponent<BoxCollider3D>();
    gbc->size = {1, 1, 1};   // unit cube; Transform scale (24) sizes the collider
    ground->AddComponent<Rigidbody3D>()->bodyType = Rigidbody3D::BodyType::Static;

    // The blocky Character as the player (instead of a plain cube).
    GameObject* player = scene.CreateGameObject("Player");
    player->transform->localPosition = {0, 2, 0};
    player->AddComponent<Character>()->Apply();
    HumanoidLibrary::EnsureAnimator(player);
    player->AddComponent<Rigidbody3D>();
    {
        auto* col = player->AddComponent<BoxCollider3D>();
        col->size = {0.6f, 1.8f, 0.6f};
        col->offset = {0.0f, 0.9f, 0.0f};   // origin is at the feet — wrap feet->head
    }
    auto* cc = player->AddComponent<CharacterController3D>();
    cc->speed = 5.0f; cc->jumpForce = 7.0f;
}

void ThirdPerson(Scene& scene) {
    scene.Clear();
    scene.SetName("Third Person");

    GameObject* light = scene.CreateGameObject("Directional Light");
    light->AddComponent<Light>();
    light->transform->localRotation = Quat::Euler({50, -30, 0});

    GameObject* ground = scene.CreateGameObject("Ground");
    ground->transform->localPosition = {0, -0.5f, 0};
    ground->transform->localScale = {40, 1, 40};
    auto* gmr = ground->AddComponent<MeshRenderer>();
    gmr->mesh = Mesh::Cube();        // solid block floor: the visible ground and the
                                     // collider are the same solid shape (no hanging box)
    gmr->color = Color::FromBytes(95, 110, 95);
    ground->AddComponent<BoxCollider3D>()->size = {1, 1, 1};   // unit cube; Transform scale sizes it
    ground->AddComponent<Rigidbody3D>()->bodyType = Rigidbody3D::BodyType::Static;

    const Vec3 crates[4] = {{3, 0.5f, -3}, {-3, 0.5f, -4}, {3, 0.5f, 3}, {-3, 0.5f, 4}};
    for (int i = 0; i < 4; ++i) {
        GameObject* c = scene.CreateGameObject("Crate");
        c->transform->localPosition = crates[i];
        auto* mr = c->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Cube();
        mr->color = Color::FromBytes(150, 120, 80);
        c->AddComponent<BoxCollider3D>();
        c->AddComponent<Rigidbody3D>()->bodyType = Rigidbody3D::BodyType::Static;
    }

    GameObject* player = scene.CreateGameObject("Player");
    player->transform->localPosition = {0, 1.0f, 0};
    player->AddComponent<Character>()->Apply();
    HumanoidLibrary::EnsureAnimator(player);
    player->AddComponent<Rigidbody3D>();
    {
        auto* col = player->AddComponent<BoxCollider3D>();
        col->size = {0.6f, 1.8f, 0.6f};
        col->offset = {0.0f, 0.9f, 0.0f};   // wrap the body feet->head
    }
    AddSharedView(player, PlayerView::View::Third, 0.45f);   // V switches to the eyes
    PoseRestingOrbit(MountEyeCamera(scene, player, "Main Camera"));
    AddTemplateHoldables(scene, player);
}

void ThirdPersonShooter(Scene& scene) {
    scene.Clear();
    scene.SetName("Third Person Shooter");

    GameObject* light = scene.CreateGameObject("Directional Light");
    light->AddComponent<Light>();
    light->transform->localRotation = Quat::Euler({50, -35, 0});

    GameObject* ground = scene.CreateGameObject("Ground");
    ground->transform->localPosition = {0, -0.5f, 0};
    ground->transform->localScale = {40, 1, 40};
    auto* gmr = ground->AddComponent<MeshRenderer>();
    gmr->mesh = Mesh::Cube();
    gmr->color = Color::FromBytes(88, 96, 104);
    ground->AddComponent<BoxCollider3D>()->size = {1, 1, 1};
    ground->AddComponent<Rigidbody3D>()->bodyType = Rigidbody3D::BodyType::Static;

    // Cover crates to strafe around.
    const Vec3 crates[4] = {{4, 0.5f, -5}, {-4, 0.5f, -6}, {6, 0.5f, 2}, {-6, 0.5f, 3}};
    for (int i = 0; i < 4; ++i) {
        GameObject* c = scene.CreateGameObject("Crate");
        c->transform->localPosition = crates[i];
        auto* mr = c->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Cube();
        mr->color = Color::FromBytes(150, 120, 80);
        c->AddComponent<BoxCollider3D>();
        c->AddComponent<Rigidbody3D>()->bodyType = Rigidbody3D::BodyType::Static;
    }

    // A row of red "targets" downrange to aim at. They take damage, disappear when shot to pieces and come back.
    for (int i = 0; i < 5; ++i) {
        GameObject* t = scene.CreateGameObject("Target");
        t->transform->localPosition = {(float)(i - 2) * 2.5f, 1.0f, -12.0f};
        auto* mr = t->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Sphere();
        mr->color = Color::FromBytes(200, 70, 60);
        mr->emissive = Color::FromBytes(60, 10, 10);
        t->AddComponent<SphereCollider3D>();
        auto* hp = t->AddComponent<HealthStat>();
        hp->maxHealth = hp->health = 50.0f;
        hp->respawn = true; hp->respawnDelay = 3.0f;
    }

    GameObject* player = scene.CreateGameObject("Player");
    player->transform->localPosition = {0, 1.0f, 0};
    player->AddComponent<Character>()->Apply();
    HumanoidLibrary::EnsureAnimator(player);
    player->AddComponent<Rigidbody3D>();
    {
        auto* col = player->AddComponent<BoxCollider3D>();
        col->size = {0.6f, 1.8f, 0.6f};
        col->offset = {0.0f, 0.9f, 0.0f};
    }
    player->AddComponent<ThirdPersonShooterController>();

    // The gun. The shooter controller only aims and announces a shot (on_fire for a script); a Ranged Weapon is what
    // fires. It fires along its own +Z while the player faces -Z, so it is turned round, and it sits 0.6 m ahead of
    // the player so the shot does not start inside the player's own collider. Hold the left mouse button to fire.
    GameObject* gun = scene.CreateGameObject("Gun");
    gun->transform->SetParent(player->transform, false);
    gun->transform->localPosition = {0.0f, 0.0f, -0.6f};
    gun->transform->localRotation = Quat::Euler({0.0f, 180.0f, 0.0f});
    auto* rw = gun->AddComponent<RangedWeapon>();
    rw->damage = 20.0f; rw->fireRate = 6.0f; rw->range = 80.0f;
    rw->magazine = 12; rw->reserve = -1; rw->reloadTime = 1.2f;   // 12 rounds, R reloads, spare rounds never run out
    rw->muzzleHeight = 1.4f;                                     // chest height

    GameObject* camObj = scene.CreateGameObject("Main Camera");
    auto* cam = camObj->AddComponent<Camera>();
    cam->projection = Camera::Projection::Perspective;
    cam->main = true;
    camObj->transform->localPosition = {0, 2, 5};
}

void PointAndClick(Scene& scene) {
    scene.Clear();
    scene.SetName("Point & Click");

    GameObject* light = scene.CreateGameObject("Directional Light");
    light->AddComponent<Light>();
    light->transform->localRotation = Quat::Euler({55, -30, 0});

    GameObject* ground = scene.CreateGameObject("Ground");
    ground->transform->localPosition = {0, -0.5f, 0};
    ground->transform->localScale = {40, 1, 40};
    auto* gmr = ground->AddComponent<MeshRenderer>();
    gmr->mesh = Mesh::Cube();        // solid block floor: the visible ground and the
                                     // collider are the same solid shape (no hanging box)
    gmr->color = Color::FromBytes(95, 110, 95);
    ground->AddComponent<BoxCollider3D>()->size = {1, 1, 1};   // unit cube; Transform scale sizes it
    ground->AddComponent<Rigidbody3D>()->bodyType = Rigidbody3D::BodyType::Static;

    const Vec3 crates[4] = {{4, 0.5f, -3}, {-4, 0.5f, -4}, {4, 0.5f, 4}, {-4, 0.5f, 3}};
    for (int i = 0; i < 4; ++i) {
        GameObject* c = scene.CreateGameObject("Crate");
        c->transform->localPosition = crates[i];
        auto* mr = c->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Cube();
        mr->color = Color::FromBytes(150, 120, 80);
        c->AddComponent<BoxCollider3D>();
        c->AddComponent<Rigidbody3D>()->bodyType = Rigidbody3D::BodyType::Static;
    }

    GameObject* player = scene.CreateGameObject("Player");
    player->transform->localPosition = {0, 1.0f, 0};
    player->AddComponent<Character>()->Apply();
    HumanoidLibrary::EnsureAnimator(player);
    player->AddComponent<Rigidbody3D>();
    {
        auto* col = player->AddComponent<BoxCollider3D>();
        col->size = {0.6f, 1.8f, 0.6f};
        col->offset = {0.0f, 0.9f, 0.0f};
    }
    player->AddComponent<ClickToMoveController>();

    // A high, angled camera reads the click target well (isometric-ish).
    GameObject* camObj = scene.CreateGameObject("Main Camera");
    auto* cam = camObj->AddComponent<Camera>();
    cam->projection = Camera::Projection::Perspective;
    cam->main = true;
    camObj->transform->localPosition = {0, 12, 10};
    camObj->transform->localRotation = Quat::Euler({50, 0, 0});
}

void FPS(Scene& scene) {
    scene.Clear();
    scene.SetName("First Person");

    GameObject* light = scene.CreateGameObject("Directional Light");
    light->AddComponent<Light>();
    light->transform->localRotation = Quat::Euler({50, -30, 0});

    GameObject* ground = scene.CreateGameObject("Ground");
    ground->transform->localPosition = {0, -0.5f, 0};
    ground->transform->localScale = {40, 1, 40};
    auto* gmr = ground->AddComponent<MeshRenderer>();
    gmr->mesh = Mesh::Cube();        // solid block floor: the visible ground and the
                                     // collider are the same solid shape (no hanging box)
    gmr->color = Color::FromBytes(95, 110, 95);
    ground->AddComponent<BoxCollider3D>()->size = {1, 1, 1};   // unit cube; Transform scale sizes it
    ground->AddComponent<Rigidbody3D>()->bodyType = Rigidbody3D::BodyType::Static;

    const Vec3 crates[5] = {{4, 0.5f, -2}, {-4, 0.5f, -3}, {2, 0.5f, -6}, {-2, 0.5f, -7}, {0, 0.5f, -10}};
    for (int i = 0; i < 5; ++i) {
        GameObject* c = scene.CreateGameObject("Crate");
        c->transform->localPosition = crates[i];
        auto* mr = c->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Cube();
        mr->color = Color::FromBytes(150, 120, 80);
        c->AddComponent<BoxCollider3D>();
        c->AddComponent<Rigidbody3D>()->bodyType = Rigidbody3D::BodyType::Static;
    }

    // Player: the blocky Character + a first-person controller + physics body.
    GameObject* player = scene.CreateGameObject("Player");
    player->transform->localPosition = {0, 1.0f, 0};
    player->AddComponent<Character>()->Apply();
    HumanoidLibrary::EnsureAnimator(player);
    player->AddComponent<Rigidbody3D>();
    {
        auto* col = player->AddComponent<BoxCollider3D>();
        col->size = {0.6f, 1.8f, 0.6f};
        col->offset = {0.0f, 0.9f, 0.0f};   // the character's origin is at its feet,
                                            // so lift the box to wrap feet->head
    }
    AddSharedView(player, PlayerView::View::First, 0.45f);   // V switches to over the shoulder
    // Same eye camera as the third-person template. Starting here only means
    // the view begins at the eyes, level, just in front of the face.
    MountEyeCamera(scene, player, "FPS Camera");
    AddTemplateHoldables(scene, player);
}

void TopDown(Scene& scene) {
    scene.Clear();
    scene.SetName("Top-Down");

    GameObject* camObj = scene.CreateGameObject("MainCamera");
    auto* cam = camObj->AddComponent<Camera>();
    cam->projection = Camera::Projection::Orthographic;
    cam->orthographicSize = 6.0f;
    cam->main = true;
    auto* follow = camObj->AddComponent<CameraFollow>();
    follow->targetName = "Player";
    follow->smoothing = 8.0f;

    GameObject* player = scene.CreateGameObject("Player");
    auto* psr = player->AddComponent<SpriteRenderer>();
    psr->color = Color::FromBytes(230, 120, 90);
    // A body that collides: the controller drives this Rigidbody2D's velocity (without one it just moves the Transform
    // and walks through everything). No gravity: the view is from above.
    auto* prb = player->AddComponent<Rigidbody2D>();
    prb->bodyType = Rigidbody2D::BodyType::Dynamic;
    prb->gravityScale = 0.0f;
    player->AddComponent<BoxCollider2D>();
    // Native, full-featured top-down movement (momentum + sprint + dash + facing) —
    // no script needed. Shift to sprint, Space to dash.
    auto* tdc = player->AddComponent<TopDownController2D>();
    tdc->speed = 5.0f; tdc->runSpeed = 8.0f;
    tdc->dashKey = ' ';             // Space to dash
    tdc->acceleration = 60.0f; tdc->deceleration = 55.0f;

    for (int i = 0; i < 2; ++i) {
        GameObject* wall = scene.CreateGameObject(i == 0 ? "WallA" : "WallB");
        wall->transform->localPosition = {i == 0 ? -4.0f : 4.0f, 0, 0};
        auto* wsr = wall->AddComponent<SpriteRenderer>();
        wsr->color = Color::FromBytes(110, 110, 130);
        wsr->size = {1, 4};
        wall->AddComponent<BoxCollider2D>()->size = {1, 4};   // solid: the player stops at it
        wall->AddComponent<Rigidbody2D>()->bodyType = Rigidbody2D::BodyType::Static;
    }
}

void TopDownShooter(Scene& scene) {
    scene.Clear();
    scene.SetName("Top-Down Shooter");

    GameObject* light = scene.CreateGameObject("Directional Light");
    light->AddComponent<Light>();
    light->transform->localRotation = Quat::Euler({60, -30, 0});

    detail::Block(scene, "Ground", {0, -0.5f, 0}, {40, 1, 40}, Color::FromBytes(70, 76, 86));
    // Arena walls.
    const Color wall = Color::FromBytes(110, 116, 128);
    detail::Block(scene, "Wall N", {0, 1, -20}, {40, 3, 1}, wall);
    detail::Block(scene, "Wall S", {0, 1, 20}, {40, 3, 1}, wall);
    detail::Block(scene, "Wall E", {20, 1, 0}, {1, 3, 40}, wall);
    detail::Block(scene, "Wall W", {-20, 1, 0}, {1, 3, 40}, wall);
    // Cover.
    const Vec3 cover[] = {{-6, 0.6f, -5}, {6, 0.6f, -5}, {0, 0.6f, -10}, {-9, 0.6f, 6}, {9, 0.6f, 6}};
    for (const auto& c : cover) detail::Block(scene, "Cover", c, {3, 1.2f, 1}, Color::FromBytes(150, 120, 80));
    // Crates the bullets push around.
    for (int i = 0; i < 4; ++i)
        detail::Block(scene, "Crate", {-3.0f + (float)i * 2.0f, 0.4f, 4.0f}, {0.8f, 0.8f, 0.8f},
                      Color::FromBytes(180, 140, 90), Rigidbody3D::BodyType::Dynamic);
    // Target dummies: they take damage, disappear and come back.
    const Vec3 dummies[] = {{-8, 0.9f, -13}, {-3, 0.9f, -15}, {3, 0.9f, -15}, {8, 0.9f, -13}, {12, 0.9f, -2}, {-12, 0.9f, -2}};
    for (const auto& d : dummies) {
        GameObject* t = detail::Block(scene, "Target Dummy", d, {0.9f, 1.8f, 0.9f}, Color::FromBytes(205, 70, 60));
        t->GetComponent<MeshRenderer>()->emissive = Color::FromBytes(50, 8, 8);
        auto* hp = t->AddComponent<HealthStat>();
        hp->maxHealth = hp->health = 50.0f;
        hp->respawn = true; hp->respawnDelay = 3.0f;
    }

    AddTopDownShooterPlayer(scene, {0, 0.05f, 8});
    if (GameObject* cam = scene.Find("Main Camera"))
        if (auto* c = cam->GetComponent<Camera>()) { c->projection = Camera::Projection::Perspective; c->main = true; }
}

void Platformer25D(Scene& scene) {
    scene.Clear();
    scene.SetName("2.5D Platformer");

    GameObject* light = scene.CreateGameObject("Directional Light");
    light->AddComponent<Light>();
    light->transform->localRotation = Quat::Euler({40, 155, 0});   // from in front, so the faces you see are lit

    const float sp = 1.5f;                       // layer spacing (matches the controller)
    auto lz = [&](int layer) { return -(float)layer * sp; };
    // Floor across all three layers, and a backdrop.
    detail::Block(scene, "Ground", {10, -0.5f, lz(1)}, {60, 1, sp * 3.0f}, Color::FromBytes(120, 150, 95));
    detail::Block(scene, "Backdrop", {10, 4, lz(2) - 1.5f}, {60, 10, 0.5f}, Color::FromBytes(150, 170, 200));
    const Color wood = Color::FromBytes(170, 125, 80), stone = Color::FromBytes(130, 130, 140);
    // A wall on the front layer only: hop back (W) to walk past it.
    detail::Block(scene, "Front Wall", {6, 1.25f, lz(0)}, {1, 2.5f, sp * 0.95f}, stone);
    // Steps up on the middle layer to a ledge.
    detail::Block(scene, "Step 1", {11, 0.4f, lz(1)}, {2, 0.8f, sp * 0.95f}, wood);
    detail::Block(scene, "Step 2", {13, 0.9f, lz(1)}, {2, 1.8f, sp * 0.95f}, wood);
    detail::Block(scene, "Ledge", {17, 1.4f, lz(1)}, {6, 0.4f, sp * 0.95f}, wood);
    // A back-layer platform reached by jumping and hopping back.
    detail::Block(scene, "Back Platform", {21, 2.6f, lz(2)}, {4, 0.4f, sp * 0.95f}, wood);
    // A pushable crate on the front layer (hold E to drag it).
    detail::Block(scene, "Crate", {3, 0.5f, lz(0)}, {1, 1, 1}, Color::FromBytes(200, 160, 90), Rigidbody3D::BodyType::Dynamic);
    // A bar to hang from (jump, then hold E).
    detail::Block(scene, "Hang Bar", {26, 3.4f, lz(0)}, {3, 0.25f, 0.25f}, stone);
    // A gap and a far platform.
    detail::Block(scene, "Far Platform", {32, 1.0f, lz(0)}, {6, 0.4f, sp * 0.95f}, wood);

    AddPlatformer25DPlayer(scene, {0, 0.05f, lz(0)});
    if (GameObject* cam = scene.Find("Main Camera"))
        if (auto* c = cam->GetComponent<Camera>()) { c->projection = Camera::Projection::Perspective; c->main = true; }
}

void Vehicle3D(Scene& scene) {
    scene.Clear();
    scene.SetName("Vehicle 3D");

    GameObject* light = scene.CreateGameObject("Directional Light");
    light->AddComponent<Light>();
    light->transform->localRotation = Quat::Euler({50, -30, 0});

    GameObject* ground = scene.CreateGameObject("Ground");
    ground->transform->localPosition = {0, -0.5f, 0};
    ground->transform->localScale = {120, 1, 120};
    auto* gmr = ground->AddComponent<MeshRenderer>();
    gmr->mesh = Mesh::Cube(); gmr->color = Color::FromBytes(80, 84, 92);
    ground->AddComponent<BoxCollider3D>()->size = {1, 1, 1};
    ground->AddComponent<Rigidbody3D>()->bodyType = Rigidbody3D::BodyType::Static;

    const Vec3 blocks[] = {{8, 0.5f, -10}, {-9, 0.5f, -14}, {12, 0.5f, 6}, {-12, 0.5f, 10}, {0, 0.5f, -22}};
    for (const auto& b : blocks) {
        GameObject* o = scene.CreateGameObject("Block");
        o->transform->localPosition = b;
        o->transform->localScale = {2, 1, 2};
        auto* mr = o->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Cube(); mr->color = Color::FromBytes(150, 120, 80);
        o->AddComponent<BoxCollider3D>();
        o->AddComponent<Rigidbody3D>()->bodyType = Rigidbody3D::BodyType::Static;
    }

    GameObject* car = scene.CreateGameObject("Car");
    car->transform->localPosition = {0, 0.6f, 0};
    car->transform->localScale = {1.6f, 0.6f, 3.0f};   // a car-shaped block
    auto* cmr = car->AddComponent<MeshRenderer>();
    cmr->mesh = Mesh::Cube(); cmr->color = Color::FromBytes(205, 60, 55);
    car->AddComponent<Rigidbody3D>();
    car->AddComponent<BoxCollider3D>()->size = {1, 1, 1};   // sized by the Transform scale
    auto* vc = car->AddComponent<VehicleController>();
    vc->followCamera = true;

    GameObject* camObj = scene.CreateGameObject("Main Camera");
    auto* cam = camObj->AddComponent<Camera>();
    cam->projection = Camera::Projection::Perspective;
    cam->main = true;
    camObj->transform->localPosition = {0, 4, -8};         // the controller keeps it behind the car
}

void VehicleSeats3D(Scene& scene) {
    scene.Clear();
    scene.SetName("Vehicle Test");

    GameObject* light = scene.CreateGameObject("Directional Light");
    light->AddComponent<Light>();
    light->transform->localRotation = Quat::Euler({50, -30, 0});

    // A plain look-only block: no collider.
    auto block = [&](const char* name, Transform* parent, Vec3 pos, Vec3 size, Color col, Vec3 rot = {0, 0, 0}) {
        GameObject* o = scene.CreateGameObject(name);
        if (parent) o->transform->SetParent(parent, false);
        o->transform->localPosition = pos;
        o->transform->localScale = size;
        o->transform->localRotation = Quat::Euler(rot);
        auto* mr = o->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Cube(); mr->color = col;
        return o;
    };
    auto rgb = [](int r, int g, int b, int a = 255) { return Color::FromBytes(r, g, b, a); };

    GameObject* ground = scene.CreateGameObject("Ground");
    ground->transform->localPosition = {0, -0.5f, 0};
    ground->transform->localScale = {300, 1, 300};
    auto* gmr = ground->AddComponent<MeshRenderer>();
    gmr->mesh = Mesh::Cube(); gmr->color = rgb(84, 128, 70);
    ground->AddComponent<BoxCollider3D>()->size = {1, 1, 1};
    ground->AddComponent<Rigidbody3D>()->bodyType = Rigidbody3D::BodyType::Static;

    // Road along +Z: asphalt (a look-only slab on the ground), edge lines and a dashed centre line.
    block("Road", nullptr, {0, 0.01f, 40}, {9.0f, 0.04f, 150}, rgb(58, 60, 66));
    block("Road Edge Left", nullptr, {-4.2f, 0.03f, 40}, {0.15f, 0.02f, 150}, rgb(225, 225, 220));
    block("Road Edge Right", nullptr, {4.2f, 0.03f, 40}, {0.15f, 0.02f, 150}, rgb(225, 225, 220));
    for (int i = 0; i < 24; ++i)
        block("Lane Dash", nullptr, {0, 0.03f, -20.0f + 6.0f * (float)i}, {0.18f, 0.02f, 2.6f}, rgb(235, 215, 90));

    // Slalom cones and a pair of crates to drive around (solid, they do not move).
    const Vec2 cones[] = {{1.8f, 46}, {3.4f, 53}, {1.8f, 60}, {3.4f, 67}, {-1.8f, 74}, {-3.4f, 81}};
    for (const Vec2& c : cones) {
        GameObject* o = scene.CreateGameObject("Cone");
        o->transform->localPosition = {c.x, 0.35f, c.y};
        o->transform->localScale = {0.4f, 0.7f, 0.4f};
        auto* mr = o->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Cone(); mr->color = rgb(238, 120, 30);
        o->AddComponent<BoxCollider3D>()->size = {1, 1, 1};
        o->AddComponent<Rigidbody3D>()->bodyType = Rigidbody3D::BodyType::Static;
        block("Cone Base", o->transform, {0, -0.5f, 0}, {1.5f, 0.06f, 1.5f}, rgb(40, 40, 44));   // child of the cone: scales with it
    }
    const Vec3 crates[] = {{-3.2f, 0.4f, 92}, {-3.2f, 1.2f, 92}, {3.0f, 0.4f, 94}};
    for (const Vec3& c : crates) {
        GameObject* o = scene.CreateGameObject("Crate");
        o->transform->localPosition = c;
        o->transform->localScale = {0.8f, 0.8f, 0.8f};
        auto* mr = o->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Cube(); mr->color = rgb(176, 122, 72);
        o->AddComponent<BoxCollider3D>()->size = {1, 1, 1};
        o->AddComponent<Rigidbody3D>()->bodyType = Rigidbody3D::BodyType::Static;
    }

    // ---- The car. The root is unscaled, so everything below is in metres. Local axes: +Z forward, +X toward the car's LEFT side seen from behind (the engine is right-handed, so a car driving +Z has -X on its right). Object names "Left"/"Right" below mean -X/+X, not the driver's view.
    // Y = 0 at the wheel axles (the root sits one wheel radius, 0.35 m, above the road).
    // Cabin floor is at y = 0.10. A seated person's hip joint is 0.57 m above their feet (sit clip), the seat cushion top 0.45 m.
    GameObject* car = scene.CreateGameObject("Car");
    car->transform->localPosition = {2.2f, 0.35f, 0};
    Transform* ct = car->transform;
    car->AddComponent<Rigidbody3D>();
    car->AddComponent<BoxCollider3D>()->size = {1.8f, 0.7f, 4.1f};   // wheels to hood line; the roof is for looks
    auto* vc = car->AddComponent<VehicleController>();
    vc->camDistance = 6.0f; vc->camHeight = 1.9f; vc->camLerp = 5.0f;
    auto* driverSeat = car->AddComponent<VehicleSeat>();     // the -X front seat (the car's right side seen from behind): get in here to drive
    driverSeat->sitPoint = {-0.45f, 0.10f, -0.20f};
    driverSeat->exitPoint = {-1.6f, -0.30f, -0.20f};
    driverSeat->useRadius = 2.3f;
    driverSeat->prompt = "Drive";

    const Color paint = rgb(205, 60, 55), dark = rgb(38, 38, 42), trim = rgb(52, 54, 60);
    GameObject* body = block("Car Body", ct, {0, -0.01f, 0}, {1.8f, 0.22f, 4.0f}, dark);          // floor slab
    block("Hood", ct, {0, 0.325f, 1.375f}, {1.8f, 0.45f, 1.25f}, paint);
    block("Trunk", ct, {0, 0.325f, -1.675f}, {1.8f, 0.45f, 0.65f}, paint);
    block("Dashboard", ct, {0, 0.38f, 0.66f}, {1.56f, 0.56f, 0.22f}, trim);
    block("Door Left", ct, {-0.85f, 0.35f, -0.3f}, {0.1f, 0.5f, 2.1f}, paint);
    block("Door Right", ct, {0.85f, 0.35f, -0.3f}, {0.1f, 0.5f, 2.1f}, paint);
    block("Bumper Front", ct, {0, 0.0f, 2.04f}, {1.84f, 0.22f, 0.12f}, dark);
    block("Bumper Rear", ct, {0, 0.0f, -2.04f}, {1.84f, 0.22f, 0.12f}, dark);
    {
        auto* hl = block("Headlight Left", ct, {-0.6f, 0.4f, 2.01f}, {0.34f, 0.13f, 0.06f}, rgb(250, 240, 190));
        hl->GetComponent<MeshRenderer>()->emissive = rgb(120, 110, 70);
        auto* hr = block("Headlight Right", ct, {0.6f, 0.4f, 2.01f}, {0.34f, 0.13f, 0.06f}, rgb(250, 240, 190));
        hr->GetComponent<MeshRenderer>()->emissive = rgb(120, 110, 70);
        auto* tl = block("Taillight Left", ct, {-0.65f, 0.4f, -2.01f}, {0.3f, 0.12f, 0.06f}, rgb(220, 30, 30));
        tl->GetComponent<MeshRenderer>()->emissive = rgb(110, 10, 10);
        auto* tr = block("Taillight Right", ct, {0.65f, 0.4f, -2.01f}, {0.3f, 0.12f, 0.06f}, rgb(220, 30, 30));
        tr->GetComponent<MeshRenderer>()->emissive = rgb(110, 10, 10);
    }

    // Seats: cushion (top at floor + 0.45), backrest, headrest. The driver's is at -X.
    for (int i = 0; i < 2; ++i) {
        const float x = i == 0 ? -0.45f : 0.45f;
        const char* side = i == 0 ? "Driver" : "Passenger";
        block((std::string(side) + " Seat Cushion").c_str(), ct, {x, 0.325f, -0.20f}, {0.5f, 0.45f, 0.5f}, rgb(70, 74, 86));
        block((std::string(side) + " Seat Back").c_str(), ct, {x, 0.85f, -0.46f}, {0.5f, 0.62f, 0.1f}, rgb(70, 74, 86), {-6, 0, 0});
        block((std::string(side) + " Headrest").c_str(), ct, {x, 1.27f, -0.47f}, {0.2f, 0.2f, 0.09f}, rgb(60, 64, 76));
    }
    // Steering wheel (a ring, tilted to face the driver) on a short column.
    {
        GameObject* sw = scene.CreateGameObject("Steering Wheel");
        sw->transform->SetParent(ct, false);
        sw->transform->localPosition = {-0.45f, 0.93f, 0.28f};
        sw->transform->localRotation = Quat::Euler(-62.0f, 0.0f, 0.0f);
        sw->transform->localScale = {0.3f, 0.3f, 0.3f};
        auto* smr = sw->AddComponent<MeshRenderer>();
        smr->mesh = Mesh::Torus(); smr->color = rgb(22, 22, 24);
        block("Steering Column", ct, {-0.45f, 0.8f, 0.43f}, {0.06f, 0.06f, 0.4f}, rgb(30, 30, 32), {35, 0, 0});
    }

    // Wheels, 0.35 m radius, 0.25 m wide, tucked at the corners. A "Wheel" is an empty at the axle
    // (it turns for steering); its "Tire" is the cylinder lying on its side (it rolls). The rim and
    // the dark bar across it are children of the tyre so the roll can be seen.
    const char* wname[4] = {"Wheel Front Left", "Wheel Front Right", "Wheel Rear Left", "Wheel Rear Right"};
    const float wx[4] = {-0.84f, 0.84f, -0.84f, 0.84f}, wz[4] = {1.3f, 1.3f, -1.3f, -1.3f};
    for (int i = 0; i < 4; ++i) {
        GameObject* w = scene.CreateGameObject(wname[i]);
        w->transform->SetParent(ct, false);
        w->transform->localPosition = {wx[i], 0.0f, wz[i]};
        GameObject* tire = scene.CreateGameObject("Tire");
        tire->transform->SetParent(w->transform, false);
        tire->transform->localScale = {0.7f, 0.25f, 0.7f};           // Cylinder is radius 0.5, height 1 along Y
        tire->transform->localRotation = Quat::Euler(0.0f, 0.0f, 90.0f);   // axle along X
        auto* tmr = tire->AddComponent<MeshRenderer>();
        tmr->mesh = Mesh::Cylinder(); tmr->color = rgb(24, 24, 27);
        GameObject* rim = scene.CreateGameObject("Rim");
        rim->transform->SetParent(tire->transform, false);
        rim->transform->localScale = {0.62f, 1.06f, 0.62f};
        auto* rmr = rim->AddComponent<MeshRenderer>();
        rmr->mesh = Mesh::Cylinder(); rmr->color = rgb(190, 192, 198);
        block("Rim Bar", tire->transform, {0, 0, 0}, {0.95f, 1.1f, 0.14f}, rgb(70, 72, 80));
    }

    GameObject* passenger = scene.CreateGameObject("Passenger Seat");
    passenger->transform->SetParent(ct, false);
    auto* ps = passenger->AddComponent<VehicleSeat>();       // the +X front seat: rides along, does not drive
    ps->driver = false;
    ps->sitPoint = {0.45f, 0.10f, -0.20f};
    ps->exitPoint = {1.6f, -0.30f, -0.20f};
    ps->useRadius = 2.3f;
    ps->prompt = "Ride";
    (void)body;

    AddThirdPersonPlayer(scene, {-0.25f, 1.0f, 0.0f});       // standing in the road by the driver door

    // Glass last: see-through objects blend over what was drawn before them, so the seated people show through.
    const Color glass = rgb(150, 205, 235, 48);
    auto pane = [&](const char* name, Vec3 pos, Vec3 size, Vec3 rot = {0, 0, 0}) {
        GameObject* g = block(name, ct, pos, size, glass, rot);
        return g;
    };
    pane("Windshield", {0, 1.075f, 0.525f}, {1.6f, 1.05f, 0.03f}, {-25, 0, 0});
    pane("Window Left", {-0.86f, 1.07f, -0.45f}, {0.03f, 0.95f, 1.7f});
    pane("Window Right", {0.86f, 1.07f, -0.45f}, {0.03f, 0.95f, 1.7f});
    pane("Rear Window", {0, 1.07f, -1.33f}, {1.6f, 0.95f, 0.03f});
    pane("Roof", {0, 1.57f, -0.45f}, {1.78f, 0.05f, 1.75f});
    block("Pillar Left Front", ct, {-0.83f, 1.075f, 0.525f}, {0.07f, 1.05f, 0.05f}, trim, {-25, 0, 0});
    block("Pillar Right Front", ct, {0.83f, 1.075f, 0.525f}, {0.07f, 1.05f, 0.05f}, trim, {-25, 0, 0});
    block("Pillar Left Rear", ct, {-0.83f, 1.07f, -1.32f}, {0.07f, 1.0f, 0.07f}, trim);
    block("Pillar Right Rear", ct, {0.83f, 1.07f, -1.32f}, {0.07f, 1.0f, 0.07f}, trim);
}

void DrivingWorld(Scene& scene) {
    scene.Clear();
    scene.SetName("Driving World");
    auto rgb = [](int r, int g, int b, int a = 255) { return Color::FromBytes(r, g, b, a); };
    GameObject* light = scene.CreateGameObject("Directional Light");
    light->AddComponent<Light>();
    light->transform->localRotation = Quat::Euler({50, -30, 0});

    auto slab = [&](const char* name, Vec3 pos, Vec3 size, Color col, bool solid, const char* tag = "", Vec3 rot = {0, 0, 0}) {
        GameObject* o = scene.CreateGameObject(name);
        o->transform->localPosition = pos; o->transform->localScale = size;
        o->transform->localRotation = Quat::Euler(rot);
        auto* mr = o->AddComponent<MeshRenderer>(); mr->mesh = Mesh::Cube(); mr->color = col;
        if (solid) { o->AddComponent<BoxCollider3D>()->size = {1, 1, 1}; o->AddComponent<Rigidbody3D>()->bodyType = Rigidbody3D::BodyType::Static; }
        if (tag[0]) o->SetTag(tag);
        return o;
    };
    slab("Ground", {0, -0.5f, 0}, {300, 1, 300}, rgb(84, 128, 70), true);
    // Roads: a 3 x 3 grid, 12 m wide, look-only slabs on the ground.
    for (int i = -1; i <= 1; ++i) {
        slab("Road (across)", {0, 0.01f, i * 70.0f}, {300, 0.04f, 12}, rgb(58, 60, 66), false);
        slab("Road (along)", {i * 70.0f, 0.01f, 0}, {12, 0.04f, 300}, rgb(58, 60, 66), false);
    }
    for (int i = -4; i <= 4; ++i) slab("Lane Dash", {i * 16.0f, 0.04f, 0}, {5, 0.02f, 0.2f}, rgb(235, 215, 90), false);
    // City blocks between the roads.
    const float bx[4] = {-35, 35, -35, 35}, bz[4] = {-35, -35, 35, 35};
    for (int i = 0; i < 4; ++i) {
        const float h = 8.0f + 5.0f * (float)i;
        slab("Building", {bx[i], h * 0.5f, bz[i]}, {40, h, 40}, rgb(150 + i * 20, 140, 130), true);
    }
    // Ramps (a tilted slab), a mud patch and an ice patch (surfaces change the grip).
    slab("Ramp", {0, 0.9f, 120}, {8, 0.3f, 10}, rgb(190, 150, 70), true, "", {-14, 0, 0});
    slab("Ramp", {-70, 0.9f, 120}, {8, 0.3f, 10}, rgb(190, 150, 70), true, "", {-14, 0, 0});
    slab("Mud Patch", {100, 0.02f, 40}, {30, 0.04f, 20}, rgb(96, 70, 44), true, "Mud");
    slab("Ice Patch", {100, 0.02f, -30}, {30, 0.04f, 30}, rgb(190, 225, 245), true, "Ice");
    // A drift circle of cones.
    for (int i = 0; i < 20; ++i) {
        const float a = (float)i / 20.0f * 6.2831853f;
        GameObject* o = scene.CreateGameObject("Cone");
        o->transform->localPosition = {-110.0f + 24.0f * std::cos(a), 0.35f, -60.0f + 24.0f * std::sin(a)};
        o->transform->localScale = {0.4f, 0.7f, 0.4f};
        auto* mr = o->AddComponent<MeshRenderer>(); mr->mesh = Mesh::Cone(); mr->color = rgb(238, 120, 30);
        o->AddComponent<BoxCollider3D>()->size = {1, 1, 1};
        o->AddComponent<Rigidbody3D>()->bodyType = Rigidbody3D::BodyType::Static;
    }
    // Parked vehicles, one of each kind, side by side along the east-west road, facing +X; the Sedan is at the east end with the road clear ahead.
    const char* kinds[] = {"Sedan", "Sports Car", "Muscle Car", "Pickup", "Buggy", "Bus", "Heavy Truck", "Rally Car", "Drift Car"};
    const Color paints[] = {rgb(205, 60, 55), rgb(240, 200, 40), rgb(40, 90, 200), rgb(90, 140, 90), rgb(230, 130, 40), rgb(230, 230, 235), rgb(120, 60, 150), rgb(40, 170, 180), rgb(30, 30, 34)};
    for (int i = 0; i < 9; ++i) VehicleBuilder::Make(scene, kinds[i], {40.0f - 11.0f * (float)i, 0.0f, -3.5f}, 90.0f, paints[i], true, false);
    AddThirdPersonPlayer(scene, {40.0f, 1.0f, -0.8f});    // standing at the first car's driver door
    // A speedometer in the corner: the UI kit's Text Bind reads the numbers the driven vehicle publishes.
    GameObject* hud = scene.CreateGameObject("Speedometer");
    auto* htr = hud->AddComponent<TextRenderer>();
    htr->screenSpace = true; htr->screenPos = {16, kHudTop}; htr->pixelSize = 3.0f; htr->vcenter = false;
    htr->text = "0 km/h  Gear N";
    hud->AddComponent<UITextBind>()->format = "{vehicle_speed|0} {vehicle_unit|km/h}   Gear {vehicle_gear|N}";
    GameObject* help = scene.CreateGameObject("Help");
    auto* htx = help->AddComponent<TextRenderer>();
    htx->screenSpace = true; htx->screenPos = {16, kHudTop + 34.0f}; htx->pixelSize = 2.0f; htx->vcenter = false;
    htx->text = "WASD walk / drive   E get in or out   Space handbrake   Shift boost   C camera   R recover   H horn   L lights";
}

void Vehicle2D(Scene& scene) {
    scene.Clear();
    scene.SetName("Vehicle 2D");

    GameObject* camObj = scene.CreateGameObject("Main Camera");
    auto* cam = camObj->AddComponent<Camera>();
    cam->projection = Camera::Projection::Orthographic;
    cam->orthographicSize = 8.0f;
    cam->main = true;
    auto* follow = camObj->AddComponent<CameraFollow>();
    follow->targetName = "Car";
    follow->smoothing = 6.0f;

    const Vec2 cones[] = {{-6, 4}, {6, 4}, {-6, -4}, {6, -4}, {0, 7}, {0, -7}};
    for (const auto& c : cones) {
        GameObject* o = scene.CreateGameObject("Cone");
        o->transform->localPosition = {c.x, c.y, 0};
        auto* sr = o->AddComponent<SpriteRenderer>();
        sr->color = Color::FromBytes(230, 150, 60);
        sr->size = {0.6f, 0.6f};
    }

    GameObject* car = scene.CreateGameObject("Car");
    auto* sr = car->AddComponent<SpriteRenderer>();
    sr->color = Color::FromBytes(70, 140, 210);
    sr->size = {1.0f, 1.8f};                                // longer than wide = nose up (+Y)
    auto* rb = car->AddComponent<Rigidbody2D>();
    rb->gravityScale = 0.0f;                                // top-down: no gravity
    car->AddComponent<BoxCollider2D>()->size = {1.0f, 1.8f};
    car->AddComponent<VehicleController2D>();               // top-down (drives along +Y)
}

void Multiplayer(Scene& scene) {
    scene.Clear();
    scene.SetName("Multiplayer");

    GameObject* camObj = scene.CreateGameObject("MainCamera");
    auto* cam = camObj->AddComponent<Camera>();
    cam->projection = Camera::Projection::Orthographic;
    cam->orthographicSize = 6.0f;
    cam->main = true;

    GameObject* player = scene.CreateGameObject("Player");
    player->AddComponent<SpriteRenderer>()->color = Color::FromBytes(90, 170, 240);
    auto* sc = player->AddComponent<ScriptComponent>("okayscript");
    // Host with H, join 127.0.0.1 with J, then move with WASD. Every connected peer
    // appears automatically (the NetworkManager spawns a sprite per peer and keeps
    // it in sync), so two windows show each other move with zero extra wiring.
    sc->LoadSource(
        "# Multiplayer starter — H host, J join, WASD move.\n"
        "var started = 0;\n"
        "function on_start() { net_name(\"Player\"); }\n"
        "function on_update(d) {\n"
        "  if (started == 0) {\n"
        "    if (key_down(\"h\")) { net_host(45000); started = 1; }\n"
        "    if (key_down(\"j\")) { net_join(\"127.0.0.1\", 45000); started = 1; }\n"
        "  }\n"
        "  var speed = 5;\n"
        "  move(axis_x() * speed * d, axis_y() * speed * d);\n"
        "}\n");

    GameObject* help = scene.CreateGameObject("Help");
    auto* htr = help->AddComponent<TextRenderer>();
    htr->text = "H = host    J = join 127.0.0.1    WASD = move";
    htr->screenSpace = true; htr->screenPos = {12, kHudTop}; htr->pixelSize = 2.0f; htr->vcenter = false;

    // Live status line driven by the net_* builtins — a ready-made connection HUD.
    GameObject* status = scene.CreateGameObject("NetStatus");
    auto* str = status->AddComponent<TextRenderer>();
    str->text = "Net: offline"; str->screenSpace = true; str->screenPos = {12, kHudTop + 28.0f}; str->pixelSize = 2.0f; str->vcenter = false;
    auto* ssc = status->AddComponent<ScriptComponent>("okayscript");
    ssc->LoadSource(
        "function on_update(d) {\n"
        "  if (net_connected() == 0) { set_text(\"Net: offline\"); }\n"
        "  else if (net_is_server() == 1) { set_text($\"Net: HOSTING   peers: {net_peers()}\"); }\n"
        "  else { set_text($\"Net: CLIENT   ping: {net_ping()} ms\"); }\n"
        "}\n");
}

void CoinCollector(Scene& scene) {
    scene.Clear();
    scene.SetName("Coin Collector");

    GameObject* camObj = scene.CreateGameObject("MainCamera");
    auto* cam = camObj->AddComponent<Camera>();
    cam->projection = Camera::Projection::Orthographic;
    cam->orthographicSize = 6.0f;
    cam->main = true;
    auto* follow = camObj->AddComponent<CameraFollow>();
    follow->targetName = "Player";
    follow->smoothing = 6.0f;

    GameObject* player = scene.CreateGameObject("Player");
    player->AddComponent<SpriteRenderer>()->color = Color::FromBytes(80, 160, 240);
    player->AddComponent<BoxCollider2D>()->size = {1, 1};
    auto* psc = player->AddComponent<ScriptComponent>("okayscript");
    psc->LoadSource(
        "function on_start() { prefs_set(\"score\", 0); }\n"
        "function on_update(d) {\n"
        "  var speed = 6;\n"
        "  move(axis_x() * speed * d, axis_y() * speed * d);\n"
        "}\n");

    GameObject* hud = scene.CreateGameObject("HUD");
    auto* txt = hud->AddComponent<TextRenderer>();
    txt->screenSpace = true;
    txt->screenPos = {16, kHudTop};
    txt->pixelSize = 3.0f;
    txt->vcenter = false;
    txt->text = "Score: 0";
    hud->AddComponent<ScriptComponent>("okayscript")->LoadSource(
        "function on_update(d) { set_text(\"Score: \" + prefs_get(\"score\")); }\n");

    // A few collectible coins.
    const float xs[] = {-3.0f, 0.0f, 3.0f};
    for (int i = 0; i < 3; ++i) {
        GameObject* coin = scene.CreateGameObject("Coin");
        coin->transform->localPosition = {xs[i], 2.0f, 0.0f};
        auto* sr = coin->AddComponent<SpriteRenderer>();
        sr->color = Color::FromBytes(240, 210, 70);
        sr->size = {0.6f, 0.6f};
        auto* cc = coin->AddComponent<BoxCollider2D>();
        cc->size = {0.6f, 0.6f};
        cc->isTrigger = true;
        coin->AddComponent<Spinner>()->angularVelocity = {0, 0, 120};
        coin->AddComponent<ScriptComponent>("okayscript")->LoadSource(
            "function on_overlap_begin() { prefs_set(\"score\", prefs_get(\"score\") + 1); destroy(); }\n");
    }
}

void MainMenu(Scene& scene) {
    scene.Clear();
    scene.SetName("Main Menu");

    GameObject* camObj = scene.CreateGameObject("MainCamera");
    auto* cam = camObj->AddComponent<Camera>();
    cam->projection = Camera::Projection::Orthographic;
    cam->main = true;
    cam->backgroundColor = Color::FromBytes(18, 20, 28);

    // UI root: a Canvas holding the widgets, plus an Event System.
    GameObject* canvas = scene.CreateGameObject("Canvas");
    auto* cv = canvas->AddComponent<Canvas>();
    cv->scaleMode = Canvas::ScaleMode::ScaleWithScreenSize;
    // The reference is the card plus padding, not a 1280-wide HUD. Expand then
    // shrinks only as far as a narrow (9:16) view needs, and the card stays
    // inside 16:9 and 4:3 without filling the whole portrait width.
    cv->referenceResolution = {480.0f, 560.0f};
    cv->screenMatch = Canvas::ScreenMatch::Expand;
    scene.CreateGameObject("EventSystem")->AddComponent<EventSystem>();

    // A styled card, centred. Center + {0,0} is the card's centre on the screen centre.
    GameObject* panel = scene.CreateGameObject("Panel");
    auto* pn = panel->AddComponent<UIPanel>();
    pn->anchor = UIAnchor::Center;
    pn->position = {0, 0};
    pn->size = {400, 460};
    pn->color = Color::FromBytes(34, 40, 58, 235);
    pn->cornerRadius = 14.0f;
    pn->borderWidth = 1.0f;
    pn->useGradient = true;
    pn->colorBottom = Color::FromBytes(20, 24, 38, 235);
    panel->transform->SetParent(canvas->transform, false);

    GameObject* title = scene.CreateGameObject("Title");
    auto* tr = title->AddComponent<TextRenderer>();
    tr->text = "MY GAME";
    tr->screenSpace = true;
    tr->anchor = UIAnchor::TopLeft;
    tr->screenPos = {24, 28};
    tr->size = {352, 56};
    tr->align = 1;
    tr->pixelSize = 5.0f;
    tr->outline = true;
    title->transform->SetParent(panel->transform, false);

    GameObject* start = scene.CreateGameObject("StartButton");
    auto* b = start->AddComponent<UIButton>();
    b->label = "Start";
    b->anchor = UIAnchor::TopLeft;
    b->position = {32, 110};
    b->size = {336, 56};
    b->cornerRadius = 10.0f;
    b->fontScale = 3.0f;
    start->AddComponent<ScriptComponent>("okayscript")->LoadSource(
        "# Start: hide the menu and show the game part of this scene (the Game object).\n"
        "# To load a level from a file instead: load_scene(\"<path of your scene file>\");\n"
        "function on_click() {\n"
        "  set_active_of(\"Panel\", 0);\n"
        "  set_active_of(\"Game\", 1);\n"
        "}\n");
    start->AddComponent<UITooltip>()->text = "Hide the menu and show the Game object";
    start->transform->SetParent(panel->transform, false);

    GameObject* vol = scene.CreateGameObject("Volume");
    auto* sl = vol->AddComponent<UISlider>();
    sl->anchor = UIAnchor::TopLeft;
    sl->position = {32, 190}; sl->size = {336, 18};
    sl->value = 0.8f; sl->showValue = true; sl->cornerRadius = 6.0f;
    vol->AddComponent<ScriptComponent>("okayscript")->LoadSource(
        "function on_change() { prefs_set(\"volume\", ui_slider_value(\"Volume\")); }\n");
    vol->transform->SetParent(panel->transform, false);

    GameObject* fs = scene.CreateGameObject("Fullscreen");
    auto* tg = fs->AddComponent<UIToggle>();
    tg->anchor = UIAnchor::TopLeft;
    tg->position = {32, 230}; tg->size = {26, 26};
    tg->label = "Fullscreen"; tg->cornerRadius = 5.0f;
    fs->transform->SetParent(panel->transform, false);

    GameObject* q = scene.CreateGameObject("Quality");
    auto* dd = q->AddComponent<UIDropdown>();
    dd->anchor = UIAnchor::TopLeft;
    dd->position = {32, 276}; dd->size = {220, 32};
    dd->options = {"Low", "Medium", "High"}; dd->value = 2;
    q->transform->SetParent(panel->transform, false);

    GameObject* quit = scene.CreateGameObject("QuitButton");
    auto* qb = quit->AddComponent<UIButton>();
    qb->label = "Quit";
    qb->anchor = UIAnchor::TopLeft;
    qb->position = {32, 360}; qb->size = {336, 48};
    qb->cornerRadius = 10.0f;
    qb->color = Color::FromBytes(110, 60, 70);
    quit->AddComponent<ScriptComponent>("okayscript")->LoadSource(
        "function on_click() { print(\"Quit\"); quit(); }\n");
    quit->transform->SetParent(panel->transform, false);

    // The game part: what Start shows. It begins hidden. Put your game here, or point Start at a scene file.
    GameObject* game = scene.CreateGameObject("Game");
    game->transform->SetParent(canvas->transform, false);
    game->active = false;
    GameObject* gameLabel = scene.CreateGameObject("GameLabel");
    auto* gl = gameLabel->AddComponent<TextRenderer>();
    gl->text = "Your game starts here";
    gl->screenSpace = true;
    gl->anchor = UIAnchor::Center;
    gl->screenPos = {0, -50};
    gl->size = {440, 56};
    gl->align = 1;
    gl->pixelSize = 4.0f;
    gl->outline = true;
    gameLabel->transform->SetParent(game->transform, false);
    GameObject* back = scene.CreateGameObject("BackButton");
    auto* bb = back->AddComponent<UIButton>();
    bb->label = "Back to menu";
    bb->anchor = UIAnchor::Center;
    bb->position = {0, 40};
    bb->size = {260, 48};
    bb->cornerRadius = 10.0f;
    back->AddComponent<ScriptComponent>("okayscript")->LoadSource(
        "function on_click() {\n"
        "  set_active_of(\"Game\", 0);\n"
        "  set_active_of(\"Panel\", 1);\n"
        "}\n");
    back->transform->SetParent(game->transform, false);
}

void Inventory(Scene& scene) {
    scene.Clear();
    scene.SetName("Inventory");

    GameObject* camObj = scene.CreateGameObject("MainCamera");
    auto* cam = camObj->AddComponent<Camera>();
    cam->projection = Camera::Projection::Orthographic;
    cam->main = true;
    cam->backgroundColor = Color::FromBytes(18, 20, 28);

    GameObject* player = AddTopDown2DPlayer(scene, {0, 0, 0});
    player->tag = "Player";
    auto* bag = player->AddComponent<okay::Inventory>();
    bag->capacity = 36;   // = the UI's 9 hotbar + 27 backpack slots
    bag->Add("Wood", 8); bag->Add("Stone", 4); bag->Add("Torch", 2);

    GameObject* canvas = scene.CreateGameObject("Canvas");
    auto* cv = canvas->AddComponent<Canvas>();
    cv->screenMatch = Canvas::ScreenMatch::Expand;
    cv->scaleMode = Canvas::ScaleMode::ScaleWithScreenSize;
    scene.CreateGameObject("EventSystem")->AddComponent<EventSystem>();
    GameObject* hud = scene.CreateGameObject("InventoryUI");
    hud->AddComponent<InventoryUI>()->inventoryTarget = "Player";
    hud->transform->SetParent(canvas->transform, false);

    GameObject* chest = scene.CreateGameObject("Chest");
    chest->transform->localPosition = {3.0f, 0.0f, 0.0f};
    auto* csr = chest->AddComponent<SpriteRenderer>();
    csr->color = Color::FromBytes(150, 100, 60);
    auto* loot = chest->AddComponent<okay::Inventory>();
    loot->capacity = 18;
    loot->Add("Apple", 5); loot->Add("Iron", 6); loot->Add("Sword", 1);
    chest->AddComponent<ChestInventory>()->title = "Chest";

    GameObject* bench = scene.CreateGameObject("Workbench");
    bench->transform->localPosition = {-3.0f, 0.0f, 0.0f};
    auto* bsr = bench->AddComponent<SpriteRenderer>();
    bsr->color = Color::FromBytes(120, 150, 90);
    auto* cs = bench->AddComponent<CraftingStation>();
    cs->title = "Workbench";
    cs->recipes.push_back({{{"Wood", 2}}, "Plank", 4});
    cs->recipes.push_back({{{"Wood", 1}, {"Stone", 1}}, "Torch", 2});
    cs->recipes.push_back({{{"Plank", 4}, {"Iron", 2}}, "Pickaxe", 1});

    GameObject* help = scene.CreateGameObject("Help");
    auto* ht = help->AddComponent<TextRenderer>();
    ht->text = "WASD to move. E: bag. Walk to the chest and press F, to the bench and press C.";
    ht->screenSpace = true;
    ht->anchor = UIAnchor::StretchHorizontal;
    ht->screenPos = {16, kHudTop};
    ht->size = {16, 64};
    ht->vcenter = false;
    ht->wrap = true;
    ht->pixelSize = 2.4f;
    ht->outline = true;
    ht->color = Color::FromBytes(235, 238, 245);
}

void Snake(Scene& scene) {
    scene.Clear();
    scene.SetName("Snake");

    const int W = 16, H = 16;
    GameObject* camObj = scene.CreateGameObject("MainCamera");
    auto* cam = camObj->AddComponent<Camera>();
    cam->projection = Camera::Projection::Orthographic;
    cam->orthographicSize = H * 0.5f + 1.0f;
    cam->main = true;
    cam->backgroundColor = Color::FromBytes(15, 18, 24);
    camObj->transform->localPosition = {W * 0.5f, H * 0.5f, 0};

    GameObject* board = scene.CreateGameObject("Board");
    board->AddComponent<Tilemap>();
    board->AddComponent<ScriptComponent>("okayscript")->LoadSource(R"OKAY(
var W = 16; var H = 16;
var bx = []; var by = [];      # snake body cells (index 0 = tail, last = head)
var dx = 1; var dy = 0;
var fx = 0; var fy = 0;
var timer = 0; var step = 0.14;

function place_food() { fx = randi(0, W - 1); fy = randi(0, H - 1); }

function reset_game() {
    bx = []; by = [];
    push(bx, 7); push(by, 8);
    push(bx, 8); push(by, 8);   # head at (8,8) moving right
    dx = 1; dy = 0;
    prefs_set("score", 0);
    place_food();
}

function redraw() {
    for (var y = 0; y < H; y = y + 1) {
        for (var x = 0; x < W; x = x + 1) { set_tile(x, y, 0); }
    }
    for (var i = 0; i < count(bx); i = i + 1) { set_tile(bx[i], by[i], 1); }
    set_tile(fx, fy, 2);
}

function set_dir(nx, ny) {
    if (nx == 0 - dx && ny == 0 - dy) { return; }   # no instant reverse
    dx = nx; dy = ny;
}

function on_start() { tile_resize(W, H); reset_game(); redraw(); }

function on_update(d) {
    if (key("w")) { set_dir(0, 1); }
    if (key("s")) { set_dir(0, 0 - 1); }
    if (key("a")) { set_dir(0 - 1, 0); }
    if (key("d")) { set_dir(1, 0); }

    timer = timer + d;
    if (timer < step) { return; }
    timer = 0;

    var n = count(bx);
    var hx = bx[n - 1] + dx;
    var hy = by[n - 1] + dy;
    if (hx < 0 || hy < 0 || hx >= W || hy >= H) { reset_game(); redraw(); return; }
    for (var i = 0; i < count(bx); i = i + 1) {
        if (bx[i] == hx && by[i] == hy) { reset_game(); redraw(); return; }
    }
    push(bx, hx); push(by, hy);
    if (hx == fx && hy == fy) {
        prefs_set("score", prefs_get("score") + 1);
        place_food();
    } else {
        remove_at(bx, 0); remove_at(by, 0);
    }
    redraw();
}
)OKAY");

    GameObject* hud = scene.CreateGameObject("HUD");
    auto* tr = hud->AddComponent<TextRenderer>();
    tr->screenSpace = true; tr->screenPos = {12, kHudTop}; tr->pixelSize = 3.0f; tr->vcenter = false;
    tr->text = "Score: 0";
    hud->AddComponent<ScriptComponent>("okayscript")->LoadSource(
        "function on_update(d) { set_text(\"Score: \" + prefs_get(\"score\")); }\n");
}

void BrickBreaker(Scene& scene) {
    scene.Clear();
    scene.SetName("Brick Breaker");

    GameObject* camObj = scene.CreateGameObject("MainCamera");
    auto* cam = camObj->AddComponent<Camera>();
    cam->projection = Camera::Projection::Orthographic;
    cam->orthographicSize = 7.0f;
    cam->main = true;
    cam->backgroundColor = Color::FromBytes(16, 18, 28);

    GameObject* paddle = scene.CreateGameObject("Paddle");
    paddle->transform->localPosition = {0.0f, -5.2f, 0.0f};
    auto* psr = paddle->AddComponent<SpriteRenderer>();
    psr->color = Color::FromBytes(90, 170, 240);
    psr->size = {2.4f, 0.32f};
    psr->sortOrder = 1;
    paddle->AddComponent<ScriptComponent>("okayscript")->LoadSource(
        "function on_update(d) {\n"
        "  var x = pos_x() + axis_x() * 9 * d;\n"
        "  if (x < -6.2) { x = -6.2; }\n"
        "  if (x > 6.2) { x = 6.2; }\n"
        "  set_x(x);\n"
        "}\n");

    // 3 rows x 6 columns. The ball script's prefs "bricks" starts at 18 to match.
    const Color rowColor[] = {
        Color::FromBytes(230, 90, 90),
        Color::FromBytes(240, 180, 70),
        Color::FromBytes(80, 190, 130),
    };
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 6; ++col) {
            const int n = row * 6 + col;
            GameObject* brick = scene.CreateGameObject("Brick" + std::to_string(n));
            brick->transform->localPosition = {-5.0f + col * 2.0f, 2.0f + row * 1.15f, 0.0f};
            auto* sr = brick->AddComponent<SpriteRenderer>();
            sr->color = rowColor[row];
            sr->size = {1.7f, 0.62f};
            auto* box = brick->AddComponent<BoxCollider2D>();
            box->size = {1.7f, 0.62f};
            box->isTrigger = true;
        }
    }

    GameObject* ball = scene.CreateGameObject("Ball");
    ball->transform->localPosition = {0.0f, -3.6f, 0.0f};
    auto* bsr = ball->AddComponent<SpriteRenderer>();
    bsr->color = Color::White;
    bsr->size = {0.34f, 0.34f};
    bsr->sortOrder = 2;
    auto* bcol = ball->AddComponent<BoxCollider2D>();
    bcol->size = {0.34f, 0.34f};
    ball->AddComponent<ScriptComponent>("okayscript")->LoadSource(
        "var vx = 2.4;\n"
        "var vy = 6.4;\n"
        "var bounced = 0;\n"
        "function on_start() {\n"
        "  prefs_set(\"score\", 0);\n"
        "  prefs_set(\"bricks\", 18);\n"
        "}\n"
        "function on_update(d) {\n"
        "  bounced = 0;\n"
        "  if (prefs_get(\"bricks\") <= 0) { return; }\n"
        "  var x = pos_x() + vx * d;\n"
        "  var y = pos_y() + vy * d;\n"
        "  if (x < -7.2) { x = -7.2; if (vx < 0) { vx = 0 - vx; } }\n"
        "  if (x > 7.2) { x = 7.2; if (vx > 0) { vx = 0 - vx; } }\n"
        "  if (y > 6.2) { y = 6.2; if (vy > 0) { vy = 0 - vy; } }\n"
        "  if (y < -6.4) { x = 0; y = -3.6; vx = 2.4; vy = 6.4; }\n"
        "  var px = obj_x(\"Paddle\");\n"
        "  var py = obj_y(\"Paddle\");\n"
        "  if (vy < 0 && y <= py + 0.5 && y >= py - 0.2 && x >= px - 1.4 && x <= px + 1.4) {\n"
        "    vy = 0 - vy;\n"
        "    vx = vx + (x - px) * 2.5;\n"
        "    y = py + 0.55;\n"
        "  }\n"
        "  set_pos(x, y);\n"
        "}\n"
        "function on_overlap_begin(other) {\n"
        "  if (bounced == 1) { return; }\n"
        "  bounced = 1;\n"
        "  var dx = pos_x() - obj_x(other);\n"
        "  var dy = pos_y() - obj_y(other);\n"
        "  if (dx < 0) { dx = 0 - dx; }\n"
        "  if (dy < 0) { dy = 0 - dy; }\n"
        "  if (dy >= dx) { vy = 0 - vy; } else { vx = 0 - vx; }\n"
        "  prefs_set(\"score\", prefs_get(\"score\") + 1);\n"
        "  prefs_set(\"bricks\", prefs_get(\"bricks\") - 1);\n"
        "  destroy_obj(other);\n"
        "}\n");

    GameObject* hud = scene.CreateGameObject("HUD");
    auto* tr = hud->AddComponent<TextRenderer>();
    tr->screenSpace = true; tr->screenPos = {12, kHudTop}; tr->pixelSize = 3.0f; tr->vcenter = false;
    tr->text = "Score: 0";
    hud->AddComponent<ScriptComponent>("okayscript")->LoadSource(
        "function on_update(d) {\n"
        "  var left = prefs_get(\"bricks\");\n"
        "  if (left <= 0) { set_text(\"Cleared!  Score: \" + prefs_get(\"score\")); }\n"
        "  else { set_text(\"Score: \" + prefs_get(\"score\")); }\n"
        "}\n");

    GameObject* help = scene.CreateGameObject("Help");
    auto* ht = help->AddComponent<TextRenderer>();
    ht->text = "A / D move the paddle. Clear the bricks.";
    ht->screenSpace = true; ht->screenPos = {12, kHudTop + 32.0f}; ht->pixelSize = 2.0f; ht->vcenter = false;
}

void TerrainSandbox(Scene& scene) {
    scene.Clear();
    scene.SetName("Terrain Sandbox");

    GameObject* light = scene.CreateGameObject("Directional Light");
    light->AddComponent<Light>();
    light->transform->localRotation = Quat::Euler({50, -30, 0});

    // The terrain: a generated hilly landscape, lightly eroded so it reads natural.
    GameObject* ground = scene.CreateGameObject("Terrain");
    auto* terr = ground->AddComponent<Terrain>();
    terr->resolution = 64;
    terr->Resize(64);
    terr->size = 100.0f;
    terr->Generate(1, 10.0f, 3.0f, 5, 2024u);   // rolling hills
    terr->Erode(20000, 0.35f, 7u);              // carve a few valleys
    terr->autoColor = true;
    terr->Apply();

    // The digger lives on the terrain object: hold Left Mouse to dig, with a ring
    // marker showing the brush. (It finds the main camera for the aim ray.)
    auto* dig = ground->AddComponent<TerrainDigger>();
    dig->mode = TerrainDigger::Mode::Dig;
    dig->radius = 4.0f;
    dig->strength = 12.0f;
    dig->showBrush = true;

    // A first-person player that walks on the terrain (Physics3D grounds it on the
    // heightmap) and aims the digger with the camera.
    GameObject* player = scene.CreateGameObject("Player");
    player->transform->localPosition = {0, 12, 0};   // drop in from above; it settles
    player->AddComponent<Character>()->Apply();
    HumanoidLibrary::EnsureAnimator(player);
    player->AddComponent<Rigidbody3D>();
    {
        auto* col = player->AddComponent<BoxCollider3D>();
        col->size = {0.6f, 1.8f, 0.6f};
        col->offset = {0.0f, 0.9f, 0.0f};
    }
    // Right mouse raises terrain (TerrainDigger). Aim-down-sights zoom uses that
    // same button, and it pulled the view in while building up ground.
    PlayerController::Add(player, PlayerController::ViewMode::First)->first()->zoomWithRightMouse = false;

    GameObject* camObj = scene.CreateGameObject("FPS Camera");
    auto* cam = camObj->AddComponent<Camera>();
    cam->projection = Camera::Projection::Perspective;
    cam->main = true;
    camObj->transform->SetParent(player->transform, false);
    camObj->transform->localPosition = {0, 1.62f, 0.0f};   // eye height

    // A lake: animated reflective water sitting in the low ground.
    GameObject* lake = scene.CreateGameObject("Water");
    lake->transform->localPosition = {0, 3.0f, 0};
    auto* water = lake->AddComponent<Water>();
    water->size = 110.0f;
    water->Apply();

    GameObject* help = scene.CreateGameObject("Help");
    auto* ht = help->AddComponent<TextRenderer>();
    ht->text = "WASD + mouse to move    Left Mouse dig / Right Mouse raise    Space jump";
    ht->screenSpace = true;
    ht->anchor = UIAnchor::StretchHorizontal;
    ht->screenPos = {16, kHudTop}; ht->size = {16, 56};
    ht->vcenter = false;
    ht->wrap = true; ht->pixelSize = 2.4f; ht->outline = true;

    scene.CreateGameObject("Pause Menu")->AddComponent<PauseMenu>();   // Esc to pause / quit
}

void VoxelSandbox(Scene& scene, int gridX, int gridY, int gridZ,
                         float hillHeight, unsigned seed) {
    scene.Clear();
    scene.SetName("Sandbox");

    GameObject* light = scene.CreateGameObject("Directional Light");
    light->AddComponent<Light>();
    light->transform->localRotation = Quat::Euler({50, -30, 0});

    // Atmospheric distance fog so the far edges of a big voxel world melt into
    // the horizon instead of popping at the camera's far clip plane. Now honoured
    // by all four renderers (software, GL, D3D11, D3D12).
    scene.renderSettings.fog      = true;
    scene.renderSettings.fogColor = scene.renderSettings.skyHorizon;
    scene.renderSettings.fogStart = 120.0f;
    scene.renderSettings.fogEnd   = 520.0f;

    // The single terrain: a voxel field with rolling hills and a cave network.
    GameObject* ground = scene.CreateGameObject("Terrain");
    auto* vox = ground->AddComponent<VoxelTerrain>();
    vox->Resize(gridX, gridY, gridZ);
    vox->voxelSize = 1.5f;
    vox->Generate(0.55f, hillHeight, 0.0f, seed);   // solid hills — NO pre-cut caves; dig your own
    // A scene file stores each density as one byte. Round the field to that now, so the terrain in memory is exactly what
    // a save and reopen gives back (otherwise the first Play and Stop, or the first reopen, changes the terrain's text
    // and the editor asks to save a scene nobody changed).
    vox->DecodeDensity(vox->EncodeDensity());
    vox->Apply();
    auto* dig = ground->AddComponent<VoxelDigger>();
    dig->radius = 3.0f; dig->strength = 10.0f; dig->reach = 14.0f;   // left = dig, right = add; reach is measured from the player

    // A lake in the low ground. 0.32 * SizeY is below every hill this Generate
    // builds (surface = SizeY * 0.55 ± amplitude), so the water used to sit
    // inside solid terrain and never showed. Use the real surface instead:
    // low enough that valleys flood, high enough that the peaks stay dry.
    float minSurf = 1.0e9f, maxSurf = -1.0e9f;
    const float sample = 4.0f;
    for (float z = -vox->HalfZ(); z <= vox->HalfZ(); z += sample)
        for (float x = -vox->HalfX(); x <= vox->HalfX(); x += sample) {
            float y = 0.0f;
            if (!vox->SurfaceY(x, z, y)) continue;
            if (y < minSurf) minSurf = y;
            if (y > maxSurf) maxSurf = y;
        }
    const float waterY = (minSurf < maxSurf) ? minSurf + (maxSurf - minSurf) * 0.22f
                                              : vox->SizeY() * 0.5f;
    GameObject* lake = scene.CreateGameObject("Water");
    lake->transform->localPosition = {0, waterY, 0};
    auto* water = lake->AddComponent<Water>();
    water->size = vox->HalfX() * 2.4f;
    water->depth = 6.0f;            // deeper than the valleys, so the volume reaches the floor
    water->fluidDensity = 1.0f;     // a 1 m cube of mass 1 is neutral
    water->Apply();

    // One light crate and one heavy stone, dropped in the deepest sampled pool
    // so the crate floats and the stone sinks instead of landing on a hill.
    float poolX = 0.0f, poolZ = 0.0f, poolBed = 1.0e9f;
    for (float z = -vox->HalfZ(); z <= vox->HalfZ(); z += sample)
        for (float x = -vox->HalfX(); x <= vox->HalfX(); x += sample) {
            float y = 0.0f;
            if (!vox->SurfaceY(x, z, y)) continue;
            if (y < poolBed) { poolBed = y; poolX = x; poolZ = z; }
        }
    auto buoy = [&](const char* name, Vec3 pos, float scale, Color color, float mass) {
        GameObject* o = scene.CreateGameObject(name);
        o->transform->localPosition = pos;
        o->transform->localScale = {scale, scale, scale};
        auto* mr = o->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Cube();
        mr->color = color;
        o->AddComponent<BoxCollider3D>();
        o->AddComponent<Rigidbody3D>()->mass = mass;
    };
    buoy("Float Crate", {poolX + 1.6f, waterY + 1.5f, poolZ}, 0.8f, Color::FromBytes(196, 150, 90), 0.25f);
    buoy("Sink Stone", {poolX - 1.6f, waterY + 1.5f, poolZ + 0.8f}, 0.7f, Color::FromBytes(80, 82, 90), 8.0f);

    // First-person player. Spawned above a solid column so it drops onto the
    // surface (voxel collision in Physics3D catches it).
    GameObject* player = scene.CreateGameObject("Player");
    float surfY = 0.0f; vox->SurfaceY(0, 0, surfY);
    player->transform->localPosition = {0, surfY + 3.0f, 0};
    { auto* pc = player->AddComponent<Character>(); pc->Apply(); pc->separateParts = true; }   // part rig: the owner's camera skips the head and neck; the body stays solid
    HumanoidLibrary::EnsureAnimator(player);
    player->AddComponent<Rigidbody3D>();
    {
        auto* col = player->AddComponent<BoxCollider3D>();
        col->size = {0.6f, 1.8f, 0.6f};
        col->offset = {0.0f, 0.9f, 0.0f};
    }
    // Right mouse fills terrain (VoxelDigger). The controller's aim-down-sights
    // zoom is the same button, and it pulled the view from 60° to 40° while placing.
    // View = Both: starts in first person, V (or Back on a pad) switches to the third-person orbit. Digging and building
    // aim through the crosshair in both views (VoxelDigger / VoxelAim.hpp).
    {
        auto* pc = PlayerController::Add(player, PlayerController::ViewMode::Both, PlayerView::View::First);
        if (pc->first()) pc->first()->zoomWithRightMouse = false;
        if (pc->third()) pc->third()->aimWithRightMouse = false;
        if (auto* pv = pc->toggle()) pv->defaultView = PlayerView::View::First;
        player->AddComponent<FirstPersonHands>();
    }
    player->AddComponent<ProceduralObjectHolding>();   // G / middle mouse / pad X: pick up, hold to throw

    // Something to pick up and throw, a step in front of the spawn.
    {
        GameObject* crate = scene.CreateGameObject("Crate");
        crate->transform->localPosition = {0.7f, surfY + 0.6f, -0.9f};
        crate->transform->localScale = {0.45f, 0.45f, 0.45f};
        auto* mr = crate->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Cube();
        mr->color = Color::FromBytes(176, 112, 64);
        crate->AddComponent<BoxCollider3D>();
        crate->AddComponent<Rigidbody3D>();
        crate->AddComponent<HoldableObject>();
    }

    GameObject* camObj = scene.CreateGameObject("FPS Camera");
    auto* cam = camObj->AddComponent<Camera>();
    cam->projection = Camera::Projection::Perspective;
    cam->main = true;
    camObj->transform->SetParent(player->transform, false);
    camObj->transform->localPosition = {0, 1.62f, 0.0f};
    camObj->AddComponent<Flashlight>();   // F to toggle — so you can see inside caves
    camObj->AddComponent<Crosshair>()->dot = true;   // the aim point in both views (third person aims through the screen centre)

    GameObject* help = scene.CreateGameObject("Help");
    auto* ht = help->AddComponent<TextRenderer>();
    ht->text = "WASD + mouse. Dig: left mouse / RT. Build: right mouse / LT. Pick material: T. Material: 1-9, wheel or bumpers. View: V. Jump: Space. Throw: hold G. Light: F. Pause: Esc.";
    ht->screenSpace = true;
    ht->anchor = UIAnchor::StretchHorizontal;
    // Top-aligned under the PLAYING badge. Centering a wrapped line in this
    // short box pulled "WASD + mouse" back to the top of a 9:16 view.
    ht->screenPos = {16, kHudTop}; ht->size = {16, 72};
    ht->vcenter = false;
    ht->wrap = true; ht->pixelSize = 2.4f; ht->outline = true;

    scene.CreateGameObject("Pause Menu")->AddComponent<PauseMenu>();
}

GameObject* AddBoat(Scene& scene, const Vec3& pos, float yawDegrees) {
    if (scene.FindObjectsOfType<Water>().empty()) {
        GameObject* lake = scene.CreateGameObject("Lake");
        lake->transform->localPosition = {pos.x, pos.y, pos.z};
        auto* w = lake->AddComponent<Water>();
        w->size = 120.0f; w->resolution = 64; w->depth = 8.0f;
        w->style = Water::WaveStyle::Ocean;
        w->waveHeight = 0.5f; w->waveLength = 14.0f; w->waveSteepness = 0.35f; w->waveSpeed = 1.0f;
        w->Apply();
    }
    auto block = [&](GameObject* parent, const char* name, Vec3 at, Vec3 scale, Color col, Vec3 euler = {0, 0, 0}) {
        GameObject* o = scene.CreateGameObject(name);
        o->transform->SetParent(parent->transform, false);
        o->transform->localPosition = at;
        o->transform->localScale = scale;
        if (euler.x != 0.0f || euler.y != 0.0f || euler.z != 0.0f) o->transform->localRotation = Quat::Euler(euler);
        auto* mr = o->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Cube(); mr->color = col;
        return o;
    };
    GameObject* boat = scene.CreateGameObject("Boat");
    boat->transform->localPosition = pos;
    boat->transform->localRotation = Quat::Euler({0, yawDegrees, 0});
    auto* rb = boat->AddComponent<Rigidbody3D>();
    rb->mass = 2.5f;
    rb->freezeRotation = false;
    rb->allowSleep = false;               // it always rocks a little
    rb->angularDrag = 0.2f;
    auto* col = boat->AddComponent<BoxCollider3D>();
    col->size = {2.0f, 0.9f, 4.6f};       // half of it under the water line when it floats
    auto* bu = boat->AddComponent<Buoyancy>();
    bu->fullness = 0.55f;                 // a boat is a shell, not a block
    bu->gridX = 3; bu->gridZ = 5;
    bu->dragForward = 0.15f; bu->dragForward2 = 0.02f;   // slips forward ...
    bu->dragSide = 1.5f; bu->dragSide2 = 0.5f;            // ... and grips sideways (the keel)
    bu->angularDamping = 2.0f;
    auto* bc = boat->AddComponent<BoatController>();
    bc->followCamera = true;
    const Color white = Color::FromBytes(236, 238, 240), red = Color::FromBytes(200, 50, 48);
    block(boat, "Hull", {0, -0.1f, -0.2f}, {2.0f, 0.7f, 3.9f}, white);
    block(boat, "Bow", {0, -0.1f, 1.55f}, {1.43f, 0.7f, 1.43f}, white, {0, 45, 0});
    block(boat, "Stripe", {0, 0.27f, -0.2f}, {2.04f, 0.1f, 3.94f}, red);
    block(boat, "Cabin", {0, 0.75f, 0.0f}, {1.5f, 0.8f, 1.5f}, Color::FromBytes(225, 228, 232));
    block(boat, "Windscreen", {0, 0.85f, 0.76f}, {1.4f, 0.45f, 0.06f}, Color::FromBytes(120, 170, 210, 200));
    block(boat, "Seat", {0, 0.45f, -1.2f}, {1.3f, 0.2f, 0.5f}, Color::FromBytes(60, 70, 90));
    block(boat, "Engine", {0, 0.15f, -2.35f}, {0.45f, 0.55f, 0.35f}, Color::FromBytes(40, 42, 48));
    return boat;
}

void BoatLake(Scene& scene) {
    scene.Clear();
    scene.SetName("Boat Lake");
    GameObject* light = scene.CreateGameObject("Directional Light");
    light->AddComponent<Light>();
    light->transform->localRotation = Quat::Euler({50, -30, 0});

    GameObject* lake = scene.CreateGameObject("Lake");
    auto* w = lake->AddComponent<Water>();
    w->size = 96.0f; w->resolution = 80; w->depth = 8.0f;
    w->style = Water::WaveStyle::Ocean;
    w->waveHeight = 0.6f; w->waveLength = 14.0f; w->waveSteepness = 0.35f; w->waveCount = 4;
    w->waveSpeed = 1.0f; w->waveDirection = 20.0f; w->waveSeed = 11;
    w->Apply();

    auto solid = [&](const char* name, Vec3 at, Vec3 size, Color c) {
        GameObject* o = scene.CreateGameObject(name);
        o->transform->localPosition = at;
        o->transform->localScale = size;
        auto* mr = o->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Cube(); mr->color = c;
        o->AddComponent<BoxCollider3D>()->size = {1, 1, 1};
        o->AddComponent<Rigidbody3D>()->bodyType = Rigidbody3D::BodyType::Static;
        return o;
    };
    const Color sand = Color::FromBytes(210, 190, 140), wood = Color::FromBytes(140, 100, 60);
    solid("Lake Floor", {0, -9.5f, 0}, {200, 1, 200}, Color::FromBytes(120, 110, 90));
    solid("Shore West", {-72, -3.0f, 0}, {48, 6.0f, 200}, sand);     // banks around the 96 m lake (top at y = 0)
    solid("Shore East", {72, -3.0f, 0}, {48, 6.0f, 200}, sand);
    solid("Shore North", {0, -3.0f, 72}, {200, 6.0f, 48}, sand);
    solid("Shore South", {0, -3.0f, -72}, {200, 6.0f, 48}, sand);
    // A dock reaching out from the west bank: planks on posts.
    solid("Dock Planks", {-43.0f, 0.35f, -6.0f}, {10.0f, 0.3f, 3.0f}, wood);
    for (int i = 0; i < 3; ++i) {
        solid("Dock Post", {-39.5f + i * -3.5f, -0.6f, -4.7f}, {0.4f, 2.0f, 0.4f}, Color::FromBytes(100, 70, 45));
        solid("Dock Post", {-39.5f + i * -3.5f, -0.6f, -7.3f}, {0.4f, 2.0f, 0.4f}, Color::FromBytes(100, 70, 45));
    }

    // Crates that float (light for their size) and a stone that sinks.
    const Vec3 crates[] = {{-30, 1.0f, 0}, {-28, 1.0f, 3.5f}, {-24, 1.0f, -3}, {-20, 1.0f, 6}, {-26, 1.0f, -8}, {-18, 1.0f, -4}};
    for (const Vec3& c : crates) {
        GameObject* o = scene.CreateGameObject("Floating Crate");
        o->transform->localPosition = c;
        auto* mr = o->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Cube(); mr->color = Color::FromBytes(176, 128, 74);
        o->AddComponent<BoxCollider3D>()->size = {1, 1, 1};
        auto* rb = o->AddComponent<Rigidbody3D>();
        rb->mass = 0.5f; rb->freezeRotation = false; rb->allowSleep = false;
        o->AddComponent<Buoyancy>();
    }
    {
        GameObject* o = scene.CreateGameObject("Heavy Stone (sinks)");
        o->transform->localPosition = {-16, 2.0f, 4};
        auto* mr = o->AddComponent<MeshRenderer>();
        mr->mesh = Mesh::Cube(); mr->color = Color::FromBytes(110, 112, 118);
        o->AddComponent<BoxCollider3D>()->size = {1, 1, 1};
        auto* rb = o->AddComponent<Rigidbody3D>();
        rb->mass = 3.0f; rb->freezeRotation = false;
        o->AddComponent<Buoyancy>();
    }

    AddBoat(scene, {-33.0f, 0.0f, -11.0f}, 90.0f);   // beside the dock, nose out over the lake

    GameObject* camObj = scene.CreateGameObject("Main Camera");
    auto* cam = camObj->AddComponent<Camera>();
    cam->projection = Camera::Projection::Perspective;
    cam->main = true;
    camObj->transform->localPosition = {-45, 4, -11};    // the boat keeps it behind itself
    camObj->transform->localRotation = Quat::Euler({15, 90, 0});
}

} // namespace Templates
} // namespace okay
