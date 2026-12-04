# dladdr in Linux slice 1 can name only dynamic symbols. Export this fixture.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ANDROID)
    target_link_options(${PROJECT_NAME} PRIVATE "-Wl,--export-dynamic-symbol=tcProfilerLinuxBusy")
endif()
