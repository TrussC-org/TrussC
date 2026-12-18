# This source must define TRUSSC_SHOW_CONSOLE before including TrussC.h on Windows.
set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp" PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
