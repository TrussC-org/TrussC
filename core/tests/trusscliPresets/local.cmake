# core/tests/trusscliPresets: compile trusscli's project-generation sources
# (tools/trusscli/src) into this test, so it checks the real code that trusscli runs.
# tools/trusscli/src/main.cpp (trusscli's own main) and the GUI (tcApp) are left out.
set(_TC_TRUSSCLI_SRC "${CMAKE_CURRENT_SOURCE_DIR}/../../../tools/trusscli/src")
target_sources(${PROJECT_NAME} PRIVATE
    "${_TC_TRUSSCLI_SRC}/ProjectGenerator.cpp"
    "${_TC_TRUSSCLI_SRC}/ProjectOps.cpp"
    "${_TC_TRUSSCLI_SRC}/ProjectBuild.cpp"
    "${_TC_TRUSSCLI_SRC}/UpdateAdvice.cpp"
    "${_TC_TRUSSCLI_SRC}/BuildOutputFilter.cpp"
    "${_TC_TRUSSCLI_SRC}/ProjectState.cpp"
    "${_TC_TRUSSCLI_SRC}/BuildSetup.cpp"
    "${_TC_TRUSSCLI_SRC}/IdeHelper.cpp"
    "${_TC_TRUSSCLI_SRC}/VsDetector.cpp"
    "${_TC_TRUSSCLI_SRC}/GeneratedFile.cpp"
    "${_TC_TRUSSCLI_SRC}/TrussCVersion.cpp"
    "${_TC_TRUSSCLI_SRC}/AddonVersions.cpp"
    "${_TC_TRUSSCLI_SRC}/ProcessCapture.cpp"
)
# Keep the private tools headers on this fixture when built into allCoreTests.
set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp"
    APPEND PROPERTY INCLUDE_DIRECTORIES "${_TC_TRUSSCLI_SRC}")
