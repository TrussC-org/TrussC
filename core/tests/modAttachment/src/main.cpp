#include <TrussC.h>
#include "../../common/tcCoreTest.h"

#include <cstdio>
#include <string>

using namespace std;
using namespace tc;

namespace {
int failures = 0;
void check(const char* name, bool ok) {
    std::printf("%s: %s\n", name, ok ? "PASS" : "FAIL");
    if (!ok) ++failures;
}

struct Counts {
    int checked = 0;
    int setup = 0;
    int destroyed = 0;
    int released = 0;
    bool ownerUnsetAtCheck = true;
    bool registeredAtSetup = true;
};

class ProbeMod : public Mod {
public:
    ProbeMod(Counts& counts, bool accepts, bool exclusive)
        : counts_(counts), accepts_(accepts), exclusive_(exclusive) {}
    ~ProbeMod() override { ++counts_.released; }
protected:
    bool canAttachTo(Node* node) override {
        ++counts_.checked;
        counts_.ownerUnsetAtCheck = getOwner() == nullptr && node != nullptr;
        return accepts_;
    }
    bool isExclusive() const override { return exclusive_; }
    void setup() override {
        ++counts_.setup;
        counts_.registeredAtSetup = getOwner() && getOwner()->getMod<ProbeMod>() == this;
    }
    void onDestroy() override { ++counts_.destroyed; }
private:
    Counts& counts_;
    bool accepts_;
    bool exclusive_;
};

// The base's inherited protected overrides must also be callable by addMod.
class DerivedProbeMod : public ProbeMod {
public:
    explicit DerivedProbeMod(Counts& counts) : ProbeMod(counts, true, true) {}
};
}

TC_CORE_TEST_MAIN() {
    int warnings = 0;
    string lastWarning;
    auto listener = getLogger().onLog.listen([&](LogEventArgs& e) {
        if (e.level == LogLevel::Warning) {
            ++warnings;
            lastWarning = e.message;
        }
    });

    Node plain;
    check("LayoutMod rejects a plain Node", plain.addMod<LayoutMod>() == nullptr
          && !plain.hasMod<LayoutMod>() && plain.getMods().empty());
    check("LayoutMod refusal warns with type and reason", warnings == 1
          && lastWarning.find("LayoutMod") != string::npos
          && lastWarning.find("canAttachTo") != string::npos);

    RectNode rect;
    auto layout = rect.addMod<LayoutMod>();
    check("LayoutMod accepts RectNode", layout && layout->getOwner() == &rect);
    check("exclusive duplicate is refused and existing LayoutMod survives",
          rect.addMod<LayoutMod>(LayoutDirection::Horizontal, 12.0f) == nullptr && rect.getMod<LayoutMod>() == layout
          && rect.getMods().size() == 1 && warnings == 2
          && layout->getDirection() == LayoutDirection::Vertical && layout->getSpacing() == 0);
    rect.removeMod<LayoutMod>();
    auto replacementLayout = rect.addMod<LayoutMod>(LayoutDirection::Horizontal, 12.0f);
    check("LayoutMod replacement requires explicit removal", replacementLayout
          && replacementLayout->getDirection() == LayoutDirection::Horizontal
          && replacementLayout->getSpacing() == 12.0f && rect.getMods().size() == 1);

    Counts accepted, rejected, duplicate, inherited;
    auto root = make_shared<Node>();
    internal::setupNodeOnce(*root);
    auto node = make_shared<Node>();
    root->addChild(node);
    auto probe = node->addMod<ProbeMod>(accepted, true, true);
    check("accepted Mod checks before attachment and sets up once", probe
          && accepted.checked == 1 && accepted.ownerUnsetAtCheck
          && accepted.setup == 1 && accepted.registeredAtSetup);
    check("rejected candidate leaves existing Mod untouched",
          node->addMod<ProbeMod>(rejected, false, false) == nullptr
          && node->getMod<ProbeMod>() == probe && rejected.checked == 1
          && rejected.ownerUnsetAtCheck && rejected.setup == 0
          && rejected.destroyed == 0 && rejected.released == 1
          && accepted.destroyed == 0 && accepted.released == 0);
    check("existing exclusivity also blocks non-exclusive candidate",
          node->addMod<ProbeMod>(duplicate, true, false) == nullptr
          && node->getMod<ProbeMod>() == probe && duplicate.setup == 0
          && duplicate.released == 1 && duplicate.destroyed == 0);
    node->removeMod<ProbeMod>();
    check("preserved exclusive Mod receives normal removal lifecycle",
          accepted.destroyed == 1 && accepted.released == 1);
    auto derived = node->addMod<DerivedProbeMod>(inherited);
    check("inherited protected attachment overrides compile and run", derived != nullptr
          && inherited.checked == 1);
    node->removeMod<DerivedProbeMod>();

    Counts first, replacement, incomingExclusive;
    auto firstMod = node->addMod<ProbeMod>(first, true, false);
    auto nextMod = node->addMod<ProbeMod>(replacement, true, false);
    check("non-exclusive exact-type replacement is preserved", firstMod && nextMod
          && node->getMod<ProbeMod>() == nextMod && node->getMods().size() == 1
          && first.released == 1 && replacement.setup == 1);
    check("incoming exclusive candidate cannot replace an existing same type",
          node->addMod<ProbeMod>(incomingExclusive, true, true) == nullptr
          && node->getMod<ProbeMod>() == nextMod && replacement.released == 0);
    node->removeMod<ProbeMod>();

    Counts deferred;
    auto detached = make_shared<Node>();
    auto deferredMod = detached->addMod<ProbeMod>(deferred, true, true);
    check("detached Mod waits for tree setup", deferredMod && deferred.setup == 0);
    root->addChild(detached);
    check("accepted detached Mod retains deferred setup", deferred.setup == 1
          && deferred.registeredAtSetup);
    detached->removeMod<ProbeMod>();
    return failures ? 1 : 0;
}
