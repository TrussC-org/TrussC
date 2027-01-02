#include "tc/utils/tcAnnotations.h"
struct TC_PLATFORMS_PTHREADS("macos, windows, linux") Worker {
    TC_PLATFORMS_PTHREADS("macos, windows, linux") Worker();
};
TC_PLATFORMS_PTHREADS("macos, windows, linux") void asyncTimer();
void app() { Worker worker; asyncTimer(); }
