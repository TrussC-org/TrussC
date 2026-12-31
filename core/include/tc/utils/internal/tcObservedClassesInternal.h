#pragma once
#include "../tcObservedClasses.h"
#include "../tcTypeName.h"
#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <typeinfo>

// Itanium C++ ABI 2.9.5: class / single-base / multiple-or-virtual-base RTTI.
// Local layout copies also work with libc++abi's demangler-only cxxabi.h on
// Apple, Emscripten and Android. No private runtime class declarations needed.
#if defined(__GXX_ABI_VERSION) && !defined(_MSC_VER)
extern "C" {
// C linkage lets Mach-O add its platform underscore; asm labels would need
// that extra prefix explicitly. ELF and Web use these names unchanged.
extern const void* _ZTVN10__cxxabiv117__class_type_infoE[];
extern const void* _ZTVN10__cxxabiv120__si_class_type_infoE[];
extern const void* _ZTVN10__cxxabiv121__vmi_class_type_infoE[];
}
#endif

namespace trussc::internal {

// Copies avoid aliasing a runtime object through one of our layout types.
// All offsets are ABI layout offsets, not C++ inheritance casts or object offsets.
inline bool observedDirectBases(const std::type_info& type, std::vector<const std::type_info*>& bases) {
    bases.clear();
#if defined(__GXX_ABI_VERSION) && !defined(_MSC_VER)
    struct ClassLayout { const void* vptr; const char* name; };
    struct SingleLayout { ClassLayout type; const std::type_info* base; };
    struct MultipleLayout { ClassLayout type; unsigned int flags, count; };
    struct BaseLayout { const std::type_info* type; long offsetFlags; };
    const auto* bytes = reinterpret_cast<const unsigned char*>(&type);
    const void* vptr = nullptr;
    std::memcpy(&vptr, bytes, sizeof(vptr));
    // The address point follows offset-to-top and RTTI (two pointer-size slots).
    if (vptr == _ZTVN10__cxxabiv117__class_type_infoE + 2) return true;
    if (vptr == _ZTVN10__cxxabiv120__si_class_type_infoE + 2) {
        SingleLayout layout;
        std::memcpy(&layout, bytes, sizeof(layout));
        if (!layout.base) return false;
        bases.push_back(layout.base);
        return true;
    }
    if (vptr == _ZTVN10__cxxabiv121__vmi_class_type_infoE + 2) {
        MultipleLayout layout;
        std::memcpy(&layout, bytes, sizeof(layout));
        for (unsigned int i = 0; i < layout.count; ++i) {
            BaseLayout base;
            std::memcpy(&base, bytes + sizeof(layout) + size_t(i) * sizeof(base), sizeof(base));
            if (!base.type) { bases.clear(); return false; }
            bases.push_back(base.type);
        }
        return true;
    }
#else
    (void)type; // Microsoft COL -> CHD -> BCA is a separate implementation step.
#endif
    return false; // Unknown RTTI kind is unavailable, never a known leaf.
}

// Per-call pointer memoization only; row identity is the full name. Different
// hot reload generations may have distinct RTTI addresses for the same class.
struct ObservedClasses {
    std::map<std::string, ObservedClass> rows;
    std::set<const std::type_info*> visited;

    void add(const std::type_info& type, uint64_t instances = 0) {
        const auto name = typeName(type);
        auto [it, inserted] = rows.try_emplace(name);
        auto& row = it->second;
        row.type = name;
        row.instances += instances;
        if (!visited.insert(&type).second) return;
        std::vector<const std::type_info*> bases;
        const bool available = observedDirectBases(type, bases);
        row.inheritanceAvailable = inserted ? available : row.inheritanceAvailable && available;
        for (const auto* base : bases) {
            const auto baseName = typeName(*base);
            if (std::find(row.bases.begin(), row.bases.end(), baseName) == row.bases.end())
                row.bases.push_back(baseName);
            add(*base);
        }
        // A changed hierarchy across retained generations is represented by
        // its union of direct bases, with deterministic spelling/order.
        std::sort(row.bases.begin(), row.bases.end());
    }

    std::vector<ObservedClass> take() {
        std::vector<ObservedClass> result;
        result.reserve(rows.size());
        for (auto& [name, row] : rows) result.push_back(std::move(row));
        return result;
    }
};
} // namespace trussc::internal
