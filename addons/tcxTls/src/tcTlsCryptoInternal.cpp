#include "tcTlsCryptoInternal.h"
#include <mbedtls/threading.h>
#include <mutex>

namespace tcx::tls::tls_internal {
namespace {
#if defined(MBEDTLS_THREADING_ALT) && defined(_WIN32)
int mutexInit(mbedtls_platform_mutex_t* mutex) { InitializeSRWLock(mutex); return 0; }
void mutexDestroy(mbedtls_platform_mutex_t*) {}
int mutexLock(mbedtls_platform_mutex_t* mutex) { AcquireSRWLockExclusive(mutex); return 0; }
int mutexUnlock(mbedtls_platform_mutex_t* mutex) { ReleaseSRWLockExclusive(mutex); return 0; }
int conditionInit(mbedtls_platform_condition_variable_t* condition) {
    InitializeConditionVariable(condition);
    return 0;
}
void conditionDestroy(mbedtls_platform_condition_variable_t*) {}
int conditionSignal(mbedtls_platform_condition_variable_t* condition) {
    WakeConditionVariable(condition);
    return 0;
}
int conditionBroadcast(mbedtls_platform_condition_variable_t* condition) {
    WakeAllConditionVariable(condition);
    return 0;
}
int conditionWait(mbedtls_platform_condition_variable_t* condition,
                  mbedtls_platform_mutex_t* mutex) {
    return SleepConditionVariableSRW(condition, mutex, INFINITE, 0)
        ? 0 : MBEDTLS_ERR_THREADING_USAGE_ERROR;
}
#endif
}

psa_status_t initializeCrypto() {
    static std::once_flag once;
    static psa_status_t status = PSA_ERROR_BAD_STATE;
    std::call_once(once, [] {
#if defined(MBEDTLS_THREADING_ALT) && defined(_WIN32)
        mbedtls_threading_set_alt(mutexInit, mutexDestroy, mutexLock, mutexUnlock,
                                 conditionInit, conditionDestroy, conditionSignal,
                                 conditionBroadcast, conditionWait);
#endif
        status = psa_crypto_init();
    });
    return status;
}
}
