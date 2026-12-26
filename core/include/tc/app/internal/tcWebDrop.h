#pragma once
#include <functional>
#include "tc/events/tcEventArgs.h"

namespace trussc::internal {
void beginWebDrop(DragDropEventArgs args, std::function<void(DragDropEventArgs)> completion);
void pumpWebDrops();
void shutdownWebDrops();
}
