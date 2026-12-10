#include <TrussC.h>
#include "internal/tcObservedClassesInternal.h"

namespace trussc {
std::vector<ObservedClass> getObservedClasses(const Node& root) {
    TC_ASSERT_MAIN_THREAD("getObservedClasses");
    internal::ObservedClasses classes;
    std::vector<const Node*> pending{&root};
    while (!pending.empty()) {
        const Node& node = *pending.back();
        pending.pop_back();
        classes.add(typeid(node), 1);
        for (const auto& child : node.getChildren()) pending.push_back(child.get());
    }
    return classes.take();
}
} // namespace trussc
