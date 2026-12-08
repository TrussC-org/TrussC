#pragma once

namespace gui2::embeddedFonts {
struct Face {
    const unsigned char* data;
    int size;
};

extern const Face InterRegular;
extern const Face InterSemiBold;
extern const Face JetBrainsMonoRegular;
extern const Face JetBrainsMonoMedium;
}
