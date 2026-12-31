# These sources use kernel termios headers that conflict with TrussC.h's termios.h.
set_source_files_properties(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/baudReadback.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/fakeDriver.cpp"
    PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
