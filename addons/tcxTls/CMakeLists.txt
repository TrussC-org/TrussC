# =============================================================================
# tcxTls - TLS/SSL Support Addon
# =============================================================================

cmake_minimum_required(VERSION 3.16)

set(ADDON_NAME tcxTls)

# Fetch mbedTLS via FetchContent
include(FetchContent)
FetchContent_Declare(
    mbedtls
    # Mbed TLS 4.1 LTS is supported until March 2029.
    URL https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-4.1.2/mbedtls-4.1.2.tar.bz2
    URL_HASH SHA256=392215e5e4846df04e2f4c4516079303bd73edde837d8f3e68fb4d4d7ddf0126
    # Extracted files get extraction time, so a changed URL always rebuilds (CMP0135).
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
# The official release includes generated sources; no Perl/Python is needed.
set(GEN_FILES OFF CACHE BOOL "" FORCE)
set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
set(DISABLE_PACKAGE_CONFIG_AND_INSTALL ON CACHE BOOL "" FORCE)
# TLS/X.509 configuration stays in Mbed TLS; crypto/platform options belong
# to TF-PSA-Crypto in 4.x.
if(NOT MBEDTLS_USER_CONFIG_FILE)
    set(MBEDTLS_USER_CONFIG_FILE "${CMAKE_CURRENT_SOURCE_DIR}/cmake/mbedtls_user_config.h"
        CACHE FILEPATH "Mbed TLS user configuration" FORCE)
endif()
# The crypto self-test counters are process-global; omit them in threaded clients.
if(NOT TF_PSA_CRYPTO_USER_CONFIG_FILE)
    set(TF_PSA_CRYPTO_USER_CONFIG_FILE "${CMAKE_CURRENT_SOURCE_DIR}/cmake/tfpsacrypto_user_config.h"
        CACHE FILEPATH "TF-PSA-Crypto user configuration" FORCE)
endif()
include("${CMAKE_CURRENT_LIST_DIR}/../../core/cmake/tc_fetch_quiet.cmake")
# TF-PSA-Crypto compiles its sources in separate OBJECT libraries. They do
# not inherit tfpsacrypto's usage requirements. Seed the fetched directory's
# include property before any of those targets are created, then restore it
# so later targets/subdirectories do not inherit this private build detail.
get_property(_tc_tls_saved_includes DIRECTORY PROPERTY INCLUDE_DIRECTORIES)
set_property(DIRECTORY APPEND PROPERTY INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
tc_fetch_quiet(mbedtls)
set_property(DIRECTORY PROPERTY INCLUDE_DIRECTORIES "${_tc_tls_saved_includes}")
unset(_tc_tls_saved_includes)
# Consumers of the public crypto headers also need threading_alt.h on Windows.
target_include_directories(tfpsacrypto PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
if(NOT WIN32)
    find_package(Threads REQUIRED)
    target_link_libraries(tfpsacrypto PUBLIC Threads::Threads)
endif()

# Embed the Mozilla CA bundle as a generated .cpp: Windows adds it to ROOT,
# and POSIX uses it as a fallback when no OS bundle file can be loaded.
# Refresh with addons/tcxTls/scripts/update_ca_bundle.sh.
set(_CA_BUNDLE_PEM "${CMAKE_CURRENT_SOURCE_DIR}/data/cacert.pem")
if(NOT EXISTS "${_CA_BUNDLE_PEM}")
    message(FATAL_ERROR "tcxTls: bundled cacert.pem missing at ${_CA_BUNDLE_PEM}. "
                        "Run addons/tcxTls/scripts/update_ca_bundle.sh.")
endif()
file(READ "${_CA_BUNDLE_PEM}" CA_BUNDLE_CONTENT)
# Parse out the Mozilla date line for logging.
string(REGEX MATCH "Certificate data from Mozilla[^\n]*" CA_BUNDLE_DATE "${CA_BUNDLE_CONTENT}")

# Convert PEM to a byte-array (hex) literal. MSVC enforces a 65535-byte limit
# on string literals (error C2026) which applies to raw strings as well, so
# the PEM is emitted as `unsigned char[]` instead.
file(READ "${_CA_BUNDLE_PEM}" _CA_BUNDLE_HEX HEX)
# Split each hex pair into `0x??,` and append `0x00` as null terminator.
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _CA_BUNDLE_HEX "${_CA_BUNDLE_HEX}")
# Wrap ~16 bytes per line to keep the generated .cpp readable.
string(REGEX REPLACE "(0x[0-9a-f][0-9a-f],){16}" "\\0\n" _CA_BUNDLE_HEX "${_CA_BUNDLE_HEX}")
set(CA_BUNDLE_HEX "${_CA_BUNDLE_HEX}0x00")

set(_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(_GEN_CPP "${_GEN_DIR}/tcTlsCaBundle.cpp")
file(MAKE_DIRECTORY "${_GEN_DIR}")
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/tcTlsCaBundle.cpp.in"
    "${_GEN_CPP}"
    @ONLY
)

# Source files
file(GLOB ADDON_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)
file(GLOB ADDON_HEADERS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.h)

add_library(${ADDON_NAME} STATIC ${ADDON_SOURCES} ${ADDON_HEADERS} ${_GEN_CPP})
add_library(tc::tcxTls ALIAS ${ADDON_NAME})

target_include_directories(${ADDON_NAME} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(${ADDON_NAME} PUBLIC TrussC PRIVATE mbedtls mbedx509 tfpsacrypto)
if(WIN32)
    # Needed for CertOpenSystemStoreW / CertEnumCertificatesInStore.
    target_link_libraries(${ADDON_NAME} PRIVATE crypt32)
endif()
