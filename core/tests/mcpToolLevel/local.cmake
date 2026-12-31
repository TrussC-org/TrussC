# Standalone Linux test seam; combined core runs use the production reader.
# The wrapper forwards unless this test explicitly installs a synthetic store.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64|aarch64|arm64)$"
   AND PROJECT_NAME STREQUAL "mcpToolLevel")
    target_compile_definitions(${PROJECT_NAME} PRIVATE "$<$<NOT:$<CONFIG:Release,MinSizeRel>>:TC_PROFILE_SNAPSHOT_PROBE>")
    target_link_options(${PROJECT_NAME} PRIVATE "$<$<NOT:$<CONFIG:Release,MinSizeRel>>:-Wl,--wrap=_ZN6trussc8internal15snapshotProfileEdmb>")
endif()
