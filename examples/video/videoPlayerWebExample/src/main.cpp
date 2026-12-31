// =============================================================================
// videoPlayerWebExample - Video playback sample for Web
// =============================================================================
// Web-only VideoPlayer sample. Loads the TrussC test pattern video on startup.

#include "tcApp.h"

int main() {
    WindowSettings settings;
    settings.setSize(960, 600);
    settings.setTitle("videoPlayerWebExample - TrussC");

    return TC_RUN_APP(tcApp, settings);
}
