#include "tc/utils/internal/tcProfilerInternal.h"
namespace trussc::internal {
bool checkGuestProfileScope(const ProfileScope* expected) {
    if (currentProfileScope().load() != expected) return false;
    {
        ProfileScope inner(99, &typeid(int), ProfilePhase::Draw);
        if (currentProfileScope().load() != &inner || inner.prev != expected) return false;
    }
    return currentProfileScope().load() == expected;
}
} // namespace trussc::internal
