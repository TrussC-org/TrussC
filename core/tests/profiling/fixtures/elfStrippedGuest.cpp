using Observe = void(*)(void*, void*);
static __attribute__((noinline)) int strippedOuter(Observe observe);
static __attribute__((noinline)) int strippedInner(Observe observe) {
    observe(reinterpret_cast<void*>(&strippedInner), __builtin_return_address(0));
    int value = 7;
    asm volatile("" : "+r"(value)); // Prevent constant propagation across the call.
    return value;
}
static __attribute__((noinline)) int strippedOuter(Observe observe) {
    return strippedInner(observe) + 1; // Retain the call, including in optimized builds.
}
extern "C" int tcProfilerElfStrippedRun(Observe observe) {
    return strippedOuter(observe);
}
