# Synthetic LUT/Hap draw paths are shared by multiple core tests. Declare
# their source-tree outputs once when those tests are combined into one app.
include_guard(DIRECTORY)
trussc_compile_shaders(coreTestLut "${TRUSSC_DIR}/../addons/tcxLut/src/shaders")
# Reuse tcxHap's own shader target: textureNode links tcxHap, and compiling the same
# headers here as well gave allCoreTests two rules for ycocg.glsl.h (#1855).
if(NOT TARGET tcxHap)
    add_subdirectory("${TRUSSC_DIR}/../addons/tcxHap" "${CMAKE_BINARY_DIR}/tcxHap")
endif()
target_link_libraries(${PROJECT_NAME} PRIVATE coreTestLut_shaders tcxHap_shaders)
