#include "tcApp.h"

int main() {
    return TC_RUN_APP(tcApp,
        WindowSettings()
            .setSize(800, 600)
            .setTitle("TrussC WebSocket Server Example")
    );
}
