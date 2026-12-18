#pragma once
#include <cstddef>

namespace embeddedLicenses {
struct Notice {
    const unsigned char* data;
    std::size_t size;
};

extern const Notice TrussC;
extern const Notice Inter;
extern const Notice JetBrainsMono;
}
