// =============================================================================
// tcxNodeInspector tests - headless behavioral test (no window, no GPU).
//
// Built and run by CI on every push/PR via examples/build_all.py
// --addon-tests-only (exit 0 = pass, non-zero = fail). Console only: hand
// edits are recorded through tcx::nodeinspector::internal::
// recordTouchedForTests() (what the Inspector panel calls), and the tree is
// updated through a headless Window's tickTree(), which runs updateTree() and
// so the sweep of destroyed children.
//
// Touched record (#326):
//   - a node destroyed while the test still holds it reports destroyed: true
//     with the value as of the last edit, right after destroy() and again
//     after the sweep; a child of a destroyed node does too after the sweep;
//     a live node reports its current value
//   - a removed mod reports modRemoved: true with the value as of the last edit
//   - a mod of the same type added again right away continues the same entry:
//     one entry, the new mod's value, no modRemoved, and a later edit updates
//     that entry
//   - a mod of another type added in place of a removed one leaves the entry
//     at modRemoved, under the old type, whatever address the new mod gets
//
// Derived members (#287):
//   - an edit of globalPos (TC_DERIVED, not saved by reflectToJson) is
//     reported with its current value, the world position
//
// Long strings (#341): a real ImGui frame (headless harness of the tcxImGui
// tests, input fed through ImGuiIO) edits a string member and the node name;
// a value over the old 255 / 127 byte buffers, ASCII or Japanese, keeps its
// full original plus the typed character, and is recorded as touched.
// =============================================================================

#include "../../../../core/tests/common/tcWindowTest.h"
#include <TrussC.h>
#include <tcxNodeInspector.h>
#include "../../../tcxImGui/tests/src/imguiHarness.h"

#include <cstdio>

using namespace std;
using namespace tc;
using tcx::nodeinspector::Inspector;

static int g_pass = 0, g_fail = 0;
static void check(const char* name, bool ok) {
    std::printf("%-64s %s\n", name, ok ? "PASS" : "FAIL");
    std::fflush(stdout);
    ok ? ++g_pass : ++g_fail;
}

static void check(const string& name, bool ok) { check(name.c_str(), ok); }

struct Ball : public Node {
    float radius = 10.0f;
    TC_REFLECT(Ball, Node) {
        TC_VALUE(radius)
    }
};

struct OutlineMod : public Mod {
    float gap = 6.0f;
    TC_REFLECT(OutlineMod, Mod) {
        TC_VALUE(gap)
    }
};

// Same layout and member name as OutlineMod, another type.
struct GlowMod : public Mod {
    float gap = 100.0f;
    TC_REFLECT(GlowMod, Mod) {
        TC_VALUE(gap)
    }
};

// A headless Window drives updateTree() (and so the sweep) on a root.
class Driver {
public:
    Driver() {
        prev_ = tc::internal::currentWindowCtx();
        tc::internal::currentWindowCtx() = &tc::internal::WindowRequestAccess::context(win_);
    }
    ~Driver() {
        tc::internal::WindowRequestAccess::context(win_).rootNode.reset();
        tc::internal::currentWindowCtx() = prev_;
    }
    void setRoot(const Node::Ptr& root) { tc::internal::WindowRequestAccess::context(win_).rootNode = root; }
    void tick() { tc::internal::WindowRequestAccess::tickTree(win_); }
private:
    Window win_;
    tc::internal::WindowContext* prev_ = nullptr;
};

// The entries for (node, mod type, member); modType "" = the node's own member.
static vector<Json> entries(uint64_t nodeId, const string& modType, const string& member) {
    vector<Json> out;
    for (auto& e : tcx::nodeinspector::Inspector::instance().getTouched()) {
        if (e.value("nodeId", uint64_t(0)) != nodeId) continue;
        if (e.value("mod", string()) != modType) continue;
        if (e.value("member", string()) != member) continue;
        out.push_back(e);
    }
    return out;
}

static bool flag(const Json& e, const char* key) {
    return e.contains(key) && e[key] == true;
}

static bool valueIs(const Json& e, float v) {
    return e.contains("value") && e["value"].is_number() && e["value"].get<float>() == v;
}

// ---------------------------------------------------------------------------
// Destroyed nodes the app still holds
// ---------------------------------------------------------------------------
static void testDestroyed() {
    auto& insp = tcx::nodeinspector::Inspector::instance();
    insp.resetTouched();

    Driver drv;
    auto root = make_shared<Node>();
    auto ball = make_shared<Ball>();      // held here, like an app's Ptr member
    auto other = make_shared<Ball>();     // stays alive
    auto parent = make_shared<Node>();
    auto child = make_shared<Ball>();     // child of a node that gets destroyed
    root->addChild(ball);
    root->addChild(other);
    root->addChild(parent);
    parent->addChild(child);
    drv.setRoot(root);
    drv.tick();

    ball->radius = 20.0f;
    tcx::nodeinspector::internal::recordTouchedForTests(insp, ball.get(), nullptr, "radius");
    other->radius = 30.0f;
    tcx::nodeinspector::internal::recordTouchedForTests(insp, other.get(), nullptr, "radius");
    child->radius = 40.0f;
    tcx::nodeinspector::internal::recordTouchedForTests(insp, child.get(), nullptr, "radius");

    auto e = entries(ball->getInstanceId(), "", "radius");
    check("live node: one entry, current value, no destroyed",
          e.size() == 1 && valueIs(e[0], 20.0f) && !flag(e[0], "destroyed"));

    ball->destroy();
    ball->radius = 99.0f;                 // a change after destroy() is not reported
    e = entries(ball->getInstanceId(), "", "radius");
    check("destroy(), still held: destroyed true", e.size() == 1 && flag(e[0], "destroyed"));
    check("destroy(), still held: value as of the last edit", e.size() == 1 && valueIs(e[0], 20.0f));

    parent->destroy();
    drv.tick();                           // sweep: removed from the tree, still held
    check("sweep removed the destroyed nodes from the tree",
          ball->getParent() == nullptr && parent->getParent() == nullptr);
    e = entries(ball->getInstanceId(), "", "radius");
    check("after the sweep, still held: destroyed true, last value",
          e.size() == 1 && flag(e[0], "destroyed") && valueIs(e[0], 20.0f));

    e = entries(child->getInstanceId(), "", "radius");
    check("child of a destroyed node after the sweep: destroyed true",
          e.size() == 1 && flag(e[0], "destroyed") && valueIs(e[0], 40.0f));

    other->radius = 31.0f;                // a change from code: reported as current value
    e = entries(other->getInstanceId(), "", "radius");
    check("live sibling: current value, no destroyed",
          e.size() == 1 && valueIs(e[0], 31.0f) && !flag(e[0], "destroyed"));

    const uint64_t ballId = ball->getInstanceId();
    ball.reset();                         // freed
    e = entries(ballId, "", "radius");
    check("freed node: destroyed true, last value",
          e.size() == 1 && flag(e[0], "destroyed") && valueIs(e[0], 20.0f));
}

// ---------------------------------------------------------------------------
// Mods: removed, re-added (same type), replaced (other type)
// ---------------------------------------------------------------------------
static void testMods() {
    auto& insp = tcx::nodeinspector::Inspector::instance();

    // (b) removed, not re-added
    {
        insp.resetTouched();
        auto node = make_shared<Ball>();
        auto* m = node->addMod<OutlineMod>();
        m->gap = 12.0f;
        tcx::nodeinspector::internal::recordTouchedForTests(insp, node.get(), m, "gap");
        auto e = entries(node->getInstanceId(), "OutlineMod", "gap");
        check("mod: entry under its type, current value, no modRemoved",
              e.size() == 1 && valueIs(e[0], 12.0f) && !flag(e[0], "modRemoved"));

        node->removeMod<OutlineMod>();
        e = entries(node->getInstanceId(), "OutlineMod", "gap");
        check("removed mod: modRemoved true, last value",
              e.size() == 1 && flag(e[0], "modRemoved") && valueIs(e[0], 12.0f));
    }

    // (c) removed, a mod of the same type added right away
    {
        insp.resetTouched();
        auto node = make_shared<Ball>();
        auto* m = node->addMod<OutlineMod>();
        m->gap = 12.0f;
        tcx::nodeinspector::internal::recordTouchedForTests(insp, node.get(), m, "gap");
        node->removeMod<OutlineMod>();
        auto* m2 = node->addMod<OutlineMod>();   // gap = 6 (default)
        std::printf("  (re-added mod %s the freed address)\n", m2 == m ? "reuses" : "does not reuse");

        auto e = entries(node->getInstanceId(), "OutlineMod", "gap");
        check("re-added same type: one entry, new mod's value, no modRemoved",
              e.size() == 1 && valueIs(e[0], 6.0f) && !flag(e[0], "modRemoved"));

        m2->gap = 8.0f;
        tcx::nodeinspector::internal::recordTouchedForTests(insp, node.get(), m2, "gap");
        e = entries(node->getInstanceId(), "OutlineMod", "gap");
        check("edit of the re-added mod updates the same entry",
              e.size() == 1 && valueIs(e[0], 8.0f) && !flag(e[0], "modRemoved"));
        check("one entry in the whole record", insp.getTouched().size() == 1);
    }

    // a mod of another type in place of the removed one
    {
        insp.resetTouched();
        auto node = make_shared<Ball>();
        auto* m = node->addMod<OutlineMod>();
        m->gap = 12.0f;
        tcx::nodeinspector::internal::recordTouchedForTests(insp, node.get(), m, "gap");
        node->removeMod<OutlineMod>();
        auto* g = node->addMod<GlowMod>();       // same size: may land at m's address
        std::printf("  (other-type mod %s the freed address)\n",
                    static_cast<void*>(g) == static_cast<void*>(m) ? "reuses" : "does not reuse");

        auto e = entries(node->getInstanceId(), "OutlineMod", "gap");
        check("other type in its place: old entry modRemoved, last value",
              e.size() == 1 && flag(e[0], "modRemoved") && valueIs(e[0], 12.0f));
        check("other type in its place: no entry under the new type",
              entries(node->getInstanceId(), "GlowMod", "gap").empty());
    }

    // a mod of a destroyed node: destroyed wins
    {
        insp.resetTouched();
        auto node = make_shared<Ball>();
        auto* m = node->addMod<OutlineMod>();
        m->gap = 12.0f;
        tcx::nodeinspector::internal::recordTouchedForTests(insp, node.get(), m, "gap");
        node->destroy();
        auto e = entries(node->getInstanceId(), "OutlineMod", "gap");
        check("mod of a destroyed node: destroyed true, last value",
              e.size() == 1 && flag(e[0], "destroyed") && valueIs(e[0], 12.0f));
    }
    insp.resetTouched();
}

// ---------------------------------------------------------------------------
// Derived members (TC_DERIVED) are reported like any other member
// ---------------------------------------------------------------------------
static void testDerived() {
    auto& insp = tcx::nodeinspector::Inspector::instance();
    insp.resetTouched();

    Driver drv;
    auto root = make_shared<Node>();
    auto parent = make_shared<Node>();
    auto node = make_shared<Node>();
    root->addChild(parent);
    parent->addChild(node);
    parent->setPos(100, 0, 0);
    drv.setRoot(root);
    drv.tick();

    node->setGlobalPos(Vec3(130, 5, 0));
    tcx::nodeinspector::internal::recordTouchedForTests(insp, node.get(), nullptr, "globalPos");
    auto e = entries(node->getInstanceId(), "", "globalPos");
    const bool ok = e.size() == 1 && e[0].contains("value") && e[0]["value"].is_array() &&
                    e[0]["value"].size() == 3 && e[0]["value"][0].get<float>() == 130.0f &&
                    e[0]["value"][1].get<float>() == 5.0f;
    check("derived globalPos edit: reported with its current world value", ok);
    insp.resetTouched();
}

// #236: inspector edits and the radian gizmo report the matching key/unit.
static void testRotationUnits() {
    auto& insp = tcx::nodeinspector::Inspector::instance();
    insp.resetTouched();
    auto node = make_shared<Node>();
    reflectFromJson(*node, Json{{"rotationDeg", {10, 20, 30}}});
    tcx::nodeinspector::internal::recordTouchedForTests(insp, node.get(), nullptr, "rotationDeg");
    auto degreeEntries = entries(node->getInstanceId(), "", "rotationDeg");
    check("rotationDeg edit: touched value is degrees", degreeEntries.size() == 1 &&
          std::abs(degreeEntries[0]["value"][2].get<float>() - 30.0f) < 0.0001f);
    node->setEuler(Vec3(0.1f, 0.2f, 0.3f)); // same write as the rotation gizmo
    tcx::nodeinspector::internal::recordTouchedForTests(insp, node.get(), nullptr, "rotation");
    auto radianEntries = entries(node->getInstanceId(), "", "rotation");
    check("rotation gizmo: touched value is radians", radianEntries.size() == 1 &&
          std::abs(radianEntries[0]["value"][2].get<float>() - 0.3f) < 0.0001f);
    degreeEntries = entries(node->getInstanceId(), "", "rotationDeg");
    check("derived rotationDeg tracks later radian edits", degreeEntries.size() == 1 &&
          std::abs(degreeEntries[0]["value"][2].get<float>() - rad2deg(0.3f)) < 0.0001f);
    insp.resetTouched();
}

// ---------------------------------------------------------------------------
// Long strings survive an edit (#341)
// ---------------------------------------------------------------------------
struct Label : public Node {
    string text;
    TC_REFLECT(Label, Node) {
        TC_VALUE(text)
    }
};

// Focus the field with a click, jump to the end, type one character.
static void typeAtEnd(harness::ImGuiHarness& h, const char* label, const char* utf8) {
    h.click(label, "Inspector");
    ImGuiIO& io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiKey_End, true);
    h.frame();
    io.AddKeyEvent(ImGuiKey_End, false);
    h.frame();
    io.AddInputCharactersUTF8(utf8);
    h.frames(2);
}

static void testLongStrings() {
    auto& insp = tcx::nodeinspector::Inspector::instance();
    for (bool japanese : {false, true}) {
        const char* kind = japanese ? "japanese" : "ascii";
        const string unit = japanese ? "日" : "a";
        string longText, longName;
        while (longText.size() < 600) longText += unit;    // well over 255 bytes
        while (longName.size() < 300) longName += unit;    // well over 127 bytes
        insp.resetTouched();

        tcCoreTest::WindowFixture window;   // addressed Window the harness's context belongs to
        harness::ImGuiHarness h;
        auto node = make_shared<Label>();
        node->text = longText;
        node->setName(longName);
        insp.select(node.get());
        h.setUi([&] { insp.drawInspector(); });
        h.frames(3);

        typeAtEnd(h, "text", "!");
        check(string("string member (") + kind + "): full value plus typed char", node->text == longText + "!");
        auto te = entries(node->getInstanceId(), "", "text");
        check(string("string member (") + kind + "): recorded as touched, full value",
              te.size() == 1 && te[0].value("value", string()) == longText + "!");

        typeAtEnd(h, "name", "!");
        check(string("node name (") + kind + "): full value plus typed char", node->getName() == longName + "!");
        auto ne = entries(node->getInstanceId(), "", "name");
        check(string("node name (") + kind + "): recorded as touched, full value",
              ne.size() == 1 && ne[0].value("value", string()) == longName + "!");
        insp.clearSelection();
    }
    insp.resetTouched();
}

// ---------------------------------------------------------------------------
// Image members (Fbo / Image listed with TC_VALUE)
// ---------------------------------------------------------------------------
// Headless: no GPU, so the images are unallocated and the inspector shows the
// "not allocated" row. The thumbnail path (and the destroyed-texture guard) is
// covered by core/tests/inspectorTextureLifetime under a display.
struct Picture : public Node {
    Fbo fbo;
    Image image;
    float gain = 1.0f;
    TC_REFLECT(Picture, Node) {
        TC_VALUE(fbo)
        TC_VALUE(image)
        TC_VALUE(gain)
    }
};

// Counts the images the inspector's reflector is shown.
struct CountingReflector : tcx::nodeinspector::Reflector {
    int images = 0;
    bool visit(const char* n, HasTexture& v) override {
        ++images;
        return tcx::nodeinspector::Reflector::visit(n, v);
    }
};

static void testImageMembers() {
    auto& insp = tcx::nodeinspector::Inspector::instance();
    insp.resetTouched();
    tcCoreTest::WindowFixture window;
    harness::ImGuiHarness h;
    auto node = make_shared<Picture>();
    insp.select(node.get());
    h.setUi([&] { insp.drawInspector(); });
    h.frames(3);
    check("image members: members after the images still draw", h.find("gain", "Inspector") != nullptr);
    check("image members: nothing is recorded as touched by drawing them",
          entries(node->getInstanceId(), "", "fbo").empty() && entries(node->getInstanceId(), "", "image").empty());

    // A reflector subclass sees the images through the overridden visit().
    CountingReflector counting;
    h.setUi([&] {
        ImGui::Begin("probe");
        node->reflectMembers(counting);
        ImGui::End();
    });
    h.frames(2);
    check("image members: a subclass override receives both images", counting.images >= 2 && counting.images % 2 == 0);
    check("image members: showing images edits nothing", counting.edited.empty());
    check("image members: the images stay unallocated", !node->fbo.isAllocated());
    insp.clearSelection();
    insp.resetTouched();
}

// #947 / PR 2 teardown lesson: real protected addon cleanup after App exit.
namespace {
int headlessExits = 0;
struct HeadlessInspectorApp : App {
    EventListener ordinaryExit;
    size_t keyListeners = 0;
    void setup() override {
        keyListeners = events().keyPressed.listenerCount();
        tcx::nodeinspector::Inspector::setToggleKey(KEY_F1);
        ordinaryExit = events().exit.listen([] { check("ordinary exit hook was cleared", false); }, EventPriority::AfterApp);
    }
    void update() override { exitApp(); }
    void exit() override {
        ++headlessExits;
        check("App-owned key listener is already released inside App exit", events().keyPressed.listenerCount() == keyListeners);
        events().exit.clear();
    }
    void cleanup() override {
        check("headless inspector teardown survives App exit clear", events().keyPressed.listenerCount() == keyListeners);
    }
};
static void testHeadlessInspector() {
    check("headless inspector runner exits", runHeadlessApp<HeadlessInspectorApp>(HeadlessSettings().setFps(1024)) == 0);
    check("headless inspector App exits once", headlessExits == 1);
    check("headless inspector mandatory teardown disconnects itself", events().exit.listenerCount() == 0);
}
} // namespace

int main() {
    testHeadlessInspector();
    std::printf("=== tcxNodeInspector tests ===\n");
    testDestroyed();
    testMods();
    testDerived();
    testRotationUnits();
    testLongStrings();
    testImageMembers();
    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
