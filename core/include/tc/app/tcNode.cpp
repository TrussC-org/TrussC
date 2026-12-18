#include <TrussC.h>

// Cold scene-graph construction/destruction; dispatch stays inline.
namespace trussc {
Node::Node() : instanceId_(internal::nextNodeInstanceId()) { internal::nodeCount()++; }
Node::~Node() {
#if TC_PROFILER
    if (!profileRetired_) internal::retireProfileNode(instanceId_);
#endif
    cancelAllAsyncTimers();  // stop + await any in-flight async callbacks
    for (auto& [t, m] : mods_) m->onDestroy();  // mod cleanup on node destruction
    internal::nodeCount()--;
}
}
