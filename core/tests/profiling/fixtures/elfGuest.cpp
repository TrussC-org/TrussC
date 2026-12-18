static __attribute__((noinline)) int tcProfilerElfGuest(int value) {
    return value + 7;
}
extern "C" void* tcProfilerElfGuestAddress() {
    return reinterpret_cast<void*>(&tcProfilerElfGuest);
}
