// ECC self-test counters are process-global and are not thread-safe.
// Production handshakes need no self-test entry points or counters.
#undef MBEDTLS_SELF_TEST

// All clients share the PSA subsystem, including its RNG and key slots.
#define MBEDTLS_THREADING_C
#if defined(_WIN32)
#define MBEDTLS_THREADING_ALT
#else
#define MBEDTLS_THREADING_PTHREAD
#endif
