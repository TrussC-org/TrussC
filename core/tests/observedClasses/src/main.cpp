#include <TrussC.h>
#include "tc/utils/internal/tcObservedClassesInternal.h"
#include "tc/utils/internal/tcProfilerInternal.h"
#include "../../common/tcCoreTest.h"
#include <cstdio>

namespace {
using namespace tc;
int failures = 0;
void check(bool ok, const char* description) {
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", description);
    if (!ok) ++failures;
}
struct Single : Node {};
struct Mixin { virtual ~Mixin() = default; };
struct Multiple : Mixin, Single {};
struct Left : virtual Node {};
struct Right : virtual Node {};
struct Diamond : Left, Right {};
struct Private : Node, private Mixin {};
struct TestApp : App {};

const ObservedClass& row(const std::vector<ObservedClass>& classes, const std::string& type) {
    const auto it = std::find_if(classes.begin(), classes.end(), [&](const auto& c) { return c.type == type; });
    static const ObservedClass missing;
    return it == classes.end() ? missing : *it;
}
template<class T> const ObservedClass& row(const std::vector<ObservedClass>& classes) {
    return row(classes, typeName<T>());
}
template<class T, class... Bases> void basesAre(const std::vector<ObservedClass>& classes) {
    std::vector<std::string> expected{typeName<Bases>()...};
    std::sort(expected.begin(), expected.end());
    const auto& found = row<T>(classes);
#if defined(__GXX_ABI_VERSION) && !defined(_MSC_VER)
    check(found.inheritanceAvailable && found.bases == expected, typeName<T>().c_str());
#else
    check(!found.inheritanceAvailable && found.bases.empty(), "unsupported ABI reports unavailable, not a leaf");
#endif
}
struct TestWindow : Window {
    TestWindow() { internal::WindowRequestAccess::bindForTests(*this, 961); }
    ~TestWindow() { internal::WindowRequestAccess::unbind(*this); }
};
Json treeCall(const Json& args) {
    const auto reply = Json::parse(mcp::internal::Server::instance().processMessage(
        Json{{"jsonrpc", "2.0"}, {"id", "observed-test"}, {"method", "tools/call"},
             {"params", {{"name", "tc_get_node_tree"}, {"arguments", args}}}}.dump()));
    return Json::parse(reply.at("result").at("content").at(0).at("text").get<std::string>());
}
void treeAndHeat() {
    TestWindow window;
    auto& ctx = internal::WindowRequestAccess::context(window);
    auto root = internal::makeConstructedAppAt<TestApp>(&ctx);
    internal::AppOwnerScope owner(internal::appOwner(*root));
    ctx.rootNode = root;
    auto group = std::make_shared<Single>();
    auto child = std::make_shared<Multiple>();
    child->setName("play");
    group->addChild(child);
    root->addChild(group);
    root->addChild(std::make_shared<Single>());
    root->addChild(std::make_shared<Diamond>());
    root->addChild(std::make_shared<Private>());
    auto detached = std::make_shared<Single>();
    auto classes = getObservedClasses(*root);
    check(row<Single>(classes).instances == 2 && row<Multiple>(classes).instances == 1,
          "exact live dynamic counts exclude base subobjects and detached Nodes");
    check(row<Node>(classes).instances == 0, "recursively reached base-only types have zero instances");
    basesAre<Single, Node>(classes);
    basesAre<Multiple, Mixin, Single>(classes);
    basesAre<Left, Node>(classes);
    basesAre<Right, Node>(classes);
    basesAre<Diamond, Left, Right>(classes);
    basesAre<Private, Node, Mixin>(classes);
    basesAre<Mixin>(classes);
    check(std::is_sorted(classes.begin(), classes.end(), [](const auto& a, const auto& b) { return a.type < b.type; }),
          "rows are sorted by full type spelling");

    const auto previousGrant = mcp::getToolLevel();
    mcp::setToolLevel(mcp::ToolLevel::ReadOnly);
    const auto ordinary = treeCall({{"window", 961}, {"depth", 0}});
    check(ordinary["status"] == "ok" && !ordinary.contains("classes"), "default MCP shape is unchanged under ReadOnly");
    const auto snapshot = treeCall({{"window", 961}, {"depth", 0}, {"includeClasses", true}});
    check(snapshot["tree"] == ordinary["tree"] && snapshot["classes"].size() == classes.size(),
          "class collection ignores tree display depth and preserves reflected tree");
    bool sameRows = snapshot["classes"].size() == classes.size();
    for (size_t i = 0; sameRows && i < classes.size(); ++i) {
        const auto& value = snapshot["classes"][i];
        const auto& expected = classes[i];
        sameRows = value["type"] == expected.type && value["instances"] == expected.instances &&
            value["bases"] == expected.bases && value["inheritanceAvailable"] == expected.inheritanceAvailable;
    }
    check(sameRows, "MCP serializes every owned class field without changing spelling or availability");
    const auto subtree = treeCall({{"window", 961}, {"id", group->getInstanceId()}, {"depth", -1}, {"includeClasses", true}});
    check(subtree["tree"]["type"] == group->getTypeName() && subtree["tree"]["children"][0]["name"] == "play",
          "MCP subtree selection preserves existing names and numeric IDs");
    uint64_t instances = 0;
    for (const auto& c : subtree["classes"]) instances += c.at("instances").get<uint64_t>();
    check(instances == 2, "MCP counts only selected subtree instances");
    check(treeCall({{"window", 961}, {"includeClasses", "true"}})["status"] == "error" &&
          treeCall({{"window", 961}, {"includeClasses", nullptr}})["status"] == "error",
          "MCP rejects non-boolean includeClasses");
    mcp::setToolLevel(previousGrant);

#if TC_PROFILER
    // The profiler is compiled out of Release builds; the heat join only exists with it.
    const Node& childNode = *child;  // typeid on a plain reference, not on an expression
    internal::ProfileSymbols symbols;
    internal::ProfileSample sample;
    sample.time = 1;
    sample.id = child->getInstanceId();
    sample.type = symbols.type(&typeid(childNode), internal::demangleTypeName);
    sample.phase = ProfilePhase::Draw;
    const auto heat = internal::aggregateProfile({sample}, symbols, 0, 2);
    const auto& node = subtree["tree"]["children"][0];
    check(heat.nodes.size() == 1 && heat.nodes[0].id == node["id"].get<uint64_t>() &&
          heat.nodes[0].type == node["type"].get<std::string>() && heat.classes[0].type == row<Multiple>(classes).type,
          "tree numeric ID and full type join existing ProfileNode/ProfileClass heat");
#endif
    group->removeChild(child);
    const auto after = getObservedClasses(*root);
    check(row<Multiple>(after).type.empty() && row<Multiple>(classes).instances == 1,
          "each query reflects current attachment; earlier result owns its values");
}
void generations() {
#if defined(__GLIBCXX__) && defined(__GXX_ABI_VERSION) && !defined(_MSC_VER)
    // Genuine ABI RTTI objects with distinct addresses and the same mangled
    // name model retained DSO generations, including an edited base list.
    static const abi::__si_class_type_info first("15CodegraphReload",
        static_cast<const abi::__class_type_info*>(&typeid(Single)));
    static const abi::__si_class_type_info second("15CodegraphReload",
        static_cast<const abi::__class_type_info*>(&typeid(Mixin)));
    internal::ObservedClasses observed;
    observed.add(first, 1);
    observed.add(second, 2);
    observed.add(first, 1);
    const auto classes = observed.take();
    const auto& merged = row(classes, "CodegraphReload");
    std::vector<std::string> expected{typeName<Single>(), typeName<Mixin>()};
    std::sort(expected.begin(), expected.end());
    check(&first != &second && merged.instances == 4 && merged.bases == expected && merged.inheritanceAvailable,
          "distinct generation RTTI merges by full name with union of direct bases");
#endif
    std::vector<const std::type_info*> bases;
    check(!internal::observedDirectBases(typeid(int), bases) && bases.empty(),
          "unknown/nonclass RTTI reports unavailable without reading class fields");
}
} // namespace

TC_CORE_TEST_MAIN() {
    treeAndHeat();
    generations();
    return failures ? 1 : 0;
}
