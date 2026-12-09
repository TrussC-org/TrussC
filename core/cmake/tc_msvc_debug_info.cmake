# Embed MSVC debug info in objects to avoid shared compile-PDB contention.
# Rewrite the legacy flags so this also works with CMake 3.20-3.24.
# Include after project() in each scope that creates core or app targets.
if(MSVC)
    foreach(_tc_lang C CXX)
        foreach(_tc_cfg DEBUG RELWITHDEBINFO)
            string(REGEX REPLACE "/Z[iI]" "/Z7"
                CMAKE_${_tc_lang}_FLAGS_${_tc_cfg} "${CMAKE_${_tc_lang}_FLAGS_${_tc_cfg}}")
        endforeach()
    endforeach()
endif()
