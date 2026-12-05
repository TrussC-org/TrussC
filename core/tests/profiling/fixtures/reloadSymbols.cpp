// Equal layouts encourage the loader to reuse the mapping; names differ.
#if GENERATION == 0
#define RELOAD_FUNCTION profilerGenerationZero
#else
#define RELOAD_FUNCTION profilerGenerationOne
#endif
static __attribute__((noinline)) int RELOAD_FUNCTION(int value) { return value + 7; }
extern "C" void* profilerReloadAddress() { return reinterpret_cast<void*>(&RELOAD_FUNCTION); }
