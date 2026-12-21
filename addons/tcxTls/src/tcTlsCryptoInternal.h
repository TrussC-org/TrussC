#pragma once
#include <psa/crypto.h>

namespace tcx::tls::tls_internal {
// Initialize the process-wide PSA subsystem once, before any TLS/X.509 use.
// The subsystem lives for the process lifetime; clients must not free it.
psa_status_t initializeCrypto();
}
