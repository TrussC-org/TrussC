# This source must define sapp_run before including TrussC.h.
set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp" PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
