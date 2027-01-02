# Scene3D

A Scene3D holds an independent world. Register each camera explicitly. Its
children draw once per camera, in camera registration order. Its own transform
places neither the cameras nor the contents; move a parent Node inside the scene.

All snippets use the tcApp layout, with `using namespace std;` and
`using namespace tc;` in tcApp.h.

```cpp
// tcApp.cpp
void tcApp::setup() {
    auto scene = make_shared<Scene3D>();
    addChild(scene);
    auto rig = make_shared<Node>();
    scene->addChild(rig);
    rig->setPos(100, 0, 0);
}
```

A scene without a registered camera skips its children and warns. Add the
camera to the tree for its pose and register it for rendering:

```cpp
// tcApp.cpp
void tcApp::setup() {
    auto scene = make_shared<Scene3D>();
    addChild(scene);
    auto camera = make_shared<CameraNode>();
    camera->setPos(0, 0, 400);
    scene->addChild(camera);
    scene->addCamera(camera);
}
```

Add a LightNode as a child of the scene or of any Node inside it. No light
registration call is needed. Meshes may precede lights in the tree. Draw callbacks
keep their existing order. Cameras remain explicitly registered.

```cpp
// tcApp.cpp
void tcApp::setup() {
    auto scene = make_shared<Scene3D>();
    addChild(scene);
    auto camera = make_shared<CameraNode>();
    camera->setPos(0, 0, 400);
    scene->addChild(camera);
    scene->addCamera(camera);

    auto sun = make_shared<LightNode>();
    sun->setDirectional(-0.5f, -1, -0.8f);
    sun->setIntensity(2);
    scene->addChild(sun);

    auto bulb = make_shared<LightNode>();
    bulb->setPoint(0, 60, 100);
    bulb->setDiffuse(0.3f, 0.5f, 1);
    scene->addChild(bulb);
}
```

Node position is light position. Node rotation supplies direction along −Z,
including parent rotation and scale. With no rotation a light shines along −Z.
Use the direction setters to aim it, or set its Node rotation with
`setEuler(pitch, yaw, roll)` in radians:

```cpp
// tcApp.cpp
void tcApp::setup() {
    auto spot = make_shared<LightNode>();
    spot->setSpot();
    spot->setEuler(-TAU / 4, 0, 0);
    scene->addChild(spot);
}
```

`setDirectional(direction)` and `setSpot(position, direction, ...)` rotate the
Node with +Y up, selecting a fallback axis for a vertical direction. The
no-pose forms preserve the Node pose. `setSpot(innerHalfAngle, outerHalfAngle)`
sets the cone in radians. Parent scale affects pose, while intensity and
attenuation retain their settings. Projector roll follows the Node rotation.

A scene scans once before its first camera, so draw-time light edits take effect
on the next traversal. Keep the light in a tcApp member and animate it in update():

```cpp
// tcApp.h
shared_ptr<Scene3D> scene;
shared_ptr<LightNode> bulb;

// tcApp.cpp
void tcApp::setup() {
    scene = make_shared<Scene3D>();
    addChild(scene);
    bulb = make_shared<LightNode>();
    bulb->setPoint(0, 60, 100);
    scene->addChild(bulb);
}

void tcApp::update() {
    bulb->setX(sin(getElapsedTimef()) * 100);
}
```

A LightNode belongs to its nearest parent Scene3D. Collection skips inactive or
hidden subtrees and stops at nested scenes. Nested scenes inherit the outer
lights, in their already resolved world coordinates, and collect their own.
An unattached light has no effect; attach it to the scene:

```cpp
// tcApp.cpp
void tcApp::setup() {
    auto scene = make_shared<Scene3D>();
    addChild(scene);
    auto light = make_shared<LightNode>();
    scene->addChild(light);
}
```

The eight slots are shared by entering manual lights, inherited lights, and
local lights, in that order and then tree order. Later lights are ignored, with
one warning per scene lifetime. Disabled lights still occupy slots. Use Node
activity to remove a member light and its subtree from collection:

```cpp
// tcApp.cpp
void tcApp::update() {
    bulb->setActive(false);
}
```

For a light that should keep its slot while turned off, use emission controls:

```cpp
// tcApp.cpp
void tcApp::update() {
    bulb->disable();
}
```

Each camera starts with the entering list plus the collected lights. It restores
its entering list on exit. Manual addLight()/clearLights() calls inside a camera
pass affect the rest of that pass. Destruction also removes lights from saved
lists, so an exit cannot restore a destroyed light.

Enable shadows on an attached directional or spot LightNode. Its filled triangle
Mesh draws cast automatically, including Material Cutout and per-draw textures.
For example, after creating the scene and registering its cameras:

```cpp
void tcApp::setup() {
    auto sun = make_shared<LightNode>();
    sun->setDirectional(-0.5f, -1, -0.8f);
    sun->enableShadow();
    scene->addChild(sun);
}
```

The defaults match Light: resolution 1024, bias 1 world unit, softness 0, samples
16, and a directional area centered at the origin with radius 500. LightNode
has matching setters and getters, and setters return `LightNode&`.

A scene prepares its local maps once before its first camera in each window
frame. More cameras and repeated entries reuse that frame's light snapshot,
including failed or overflow requests. Changes during drawing apply next frame.
For C color camera passes and S successful shadow lights, caster `draw()` runs C + S times. Nested scenes keep their existing color-pass repetition.
Move state changes to `update()`. Here `caster` is a `shared_ptr<Node>` member
that setup attached to the scene:

```cpp
void tcApp::update() {
    caster->setY(sin(getElapsedTimef()) * 30);
}
```

Invisible and inactive subtrees are skipped. To exclude a subtree only from
automatic casting, keeping its color drawing and shadow reception:

```cpp
void tcApp::setup() {
    caster->setCastShadow(false);
}
```

`isCastShadow()` returns the flag, which defaults to true. `isShadowPass()` is
true while the current destination is a manual or automatic shadow map. It is
false for ordinary views and child render targets.

Replay preserves model transforms and material state, starts at the Scene3D
identity boundary, and leaves picking camera stamps alone. It drops 2D shapes,
text, images, lines and points. It skips viewport, Fbo/layer and compositing
subtrees, draw hooks and Mods. Arbitrary custom render-target or shader callbacks
need to exclude their subtree from replay:

```cpp
void tcApp::setup() {
    caster->setCastShadow(false);
}
```

Nested Scene3D stops the parent's replay. It prepares only its own LightNodes,
while receiving the outer lights and their maps. It does not add its geometry
to an inherited map. For independent shadow worlds, attach the scenes as
siblings (`inner` is another Scene3D member):

```cpp
void tcApp::setup() {
    addChild(scene);
    addChild(inner);
}
```

Directional bounds are fixed in world space. Moving or scaling the LightNode
does not move or resize the area; rotation aims it. Geometry outside the area
is unshadowed. Set the bounds to enclose casters and receivers; here `sun` is a
LightNode member attached to the scene:

```cpp
void tcApp::setup() {
    sun->setShadowArea(Vec3(0, 100, 0), 400);
}
```

Spot maps use the resolved pose, cone, projector aspect and lens shift. Their
clips are fixed at 0.1 and 10000; there is no persistent spot shadow clip setter.
Point-light shadows have no API. An enabled point request warns once and uses
no slot. Use a directional light for a single fixed shadow area:

```cpp
void tcApp::setup() {
    sun->setDirectional(0, -1, 0);
    sun->enableShadow();
}
```

The window's four shadow slots are shared with manual `beginShadowPass(Light&)`
calls, first successful request first. Overflow still illuminates and warns once.
Disable shadows on a light that does not need a slot:

```cpp
void tcApp::setup() {
    sun->disableShadow();
}
```

Larger resolutions preserve already rendered layers. Light destruction removes
slot associations, so a sibling scene cannot sample a different light's map.
Automatic maps are not reused across frames without preparation. Existing manual
pre-pass sampling from the previous frame is unchanged.

Blend materials cast opaque silhouettes; there is no translucent-shadow API.
Exclude glass from automatic casting with the same subtree switch:

```cpp
void tcApp::setup() {
    caster->setCastShadow(false);
}
```

With no enabled local shadow LightNode, the existing light scan adds only an
eligibility check: no shadow traversal, cache allocation, matrix calculation or
GPU pass is added. The manual shadow API with a plain `Light` is unchanged.

TextureNode-to-world picking has no API; picking uses screen camera views.
