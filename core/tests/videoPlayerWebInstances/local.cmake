if(EMSCRIPTEN)
    target_link_options(${PROJECT_NAME} PRIVATE
        "--pre-js=${CMAKE_CURRENT_LIST_DIR}/fixtures.js")
    set_property(TARGET ${PROJECT_NAME} APPEND PROPERTY LINK_DEPENDS
        "${CMAKE_CURRENT_LIST_DIR}/fixtures.js")
endif()
