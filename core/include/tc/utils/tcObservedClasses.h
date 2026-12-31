#pragma once
#include "tcAnnotations.h"
#include <cstdint>
#include <string>
#include <vector>

namespace trussc {
class Node;

struct TC_LUA_SKIP ObservedClass {
    std::string type;
    uint64_t instances = 0; // Exact dynamic type in the selected live subtree, not base subobjects.
    std::vector<std::string> bases; // Direct bases; base-only rows have zero instances.
    bool inheritanceAvailable = false;
};

// Main thread only. Includes root, all descendants, and recursively reached base
// types, sorted/merged by full type name (also across hot reload generations).
// Returned values contain no Node/RTTI pointers. MSVC bases unavailable.
TC_LUA_SKIP std::vector<ObservedClass> getObservedClasses(const Node& root);
} // namespace trussc
