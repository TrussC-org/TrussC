#include "tcApp.h"

int main() {
    WindowSettings settings;
    settings.setSize(960, 600);
    settings.setTitle("scrollContainerExample - TrussC");

    return TC_RUN_APP(tcApp, settings);
}
