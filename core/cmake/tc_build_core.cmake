# The only writer of a shared core entry. Manual builds should use this runner too.
include("${request}")
file(MAKE_DIRECTORY "${root}" "${entry}")
# Report the wait only when another build holds the lock.
file(LOCK "${root}/core.lock" GUARD PROCESS TIMEOUT 0 RESULT_VARIABLE lock_result)
if(NOT lock_result STREQUAL "0")
    message("[TrussC core] Waiting for ${root}/core.lock; another build is using the shared TrussC core")
    # Bound (core writer wait): 600 s allows a cold build; timeout fails this invocation without entering the entry.
    file(LOCK "${root}/core.lock" GUARD PROCESS TIMEOUT 600 RESULT_VARIABLE lock_result)
    if(NOT lock_result STREQUAL "0")
        message(FATAL_ERROR "[TrussC core] Could not acquire ${root}/core.lock within 10 minutes (${lock_result}).\n"
            "Another build may have held the shared core lock for over 10 minutes. Wait for it to finish (or stop it), then build again.")
    endif()
    message(STATUS "[TrussC core] Acquired ${root}/core.lock")
endif()
function(tc_run)
    execute_process(COMMAND ${ARGV} RESULT_VARIABLE rc)
    if(NOT "${rc}" STREQUAL "0")
        message(FATAL_ERROR "TrussC core command failed (${rc}): ${ARGV}")
    endif()
endfunction()
if(NOT EXISTS "${entry}/CMakeCache.txt")
    message("[TrussC core] Building the shared TrussC core for the first time (once per machine and configuration)...")
elseif(EXISTS "${entry}/tc_app_settings.cmake")
    file(READ "${entry}/tc_app_settings.cmake" old_settings)
    file(READ "${settings}" new_settings)
    if(NOT old_settings STREQUAL new_settings)
        message("[TrussC core] This app's core settings differ from the last build (compiler, flags or options); reconfiguring ${entry}. Affected core files rebuild. To keep a private core per app, see BUILD_SYSTEM.md > Shared core build > Different settings per app.")
    endif()
endif()
tc_run("${CMAKE_COMMAND}" -E copy_if_different "${settings}" "${entry}/tc_app_settings.cmake")
if(mode STREQUAL "configure" OR NOT EXISTS "${entry}/CMakeCache.txt")
    tc_run("${CMAKE_COMMAND}" -S "${core}" -B "${entry}"
        -C "${entry}/tc_app_settings.cmake" ${generator_args} "-DTRUSSC_CORE_DIR:PATH=${root}")
endif()
if(mode STREQUAL "build")
    set(native_args)
    if(ios_xcode)
        set(sdk "$ENV{PLATFORM_NAME}")
        if(NOT sdk MATCHES "^(iphoneos|iphonesimulator)$")
            message(FATAL_ERROR "Missing/unsupported invoking Xcode SDK: ${sdk}")
        endif()
        set(native_args -- -sdk "${sdk}")
    endif()
    # Make carries outer --parallel/-j in MAKEFLAGS; it takes precedence over
    # the environment default. Never pass its closed jobserver descriptors.
    set(jobs "$ENV{CMAKE_BUILD_PARALLEL_LEVEL}")
    if("$ENV{MAKEFLAGS}" MATCHES "(^|[ ])(-j[ ]*|--jobs[= ]|--parallel[= ])([0-9]+)($|[ ])")
        set(jobs "${CMAKE_MATCH_3}")
    elseif("$ENV{MAKEFLAGS}" MATCHES "(^|[ ])(-j|--jobs|--parallel)($|[ ])"
            AND NOT jobs MATCHES "^[1-9][0-9]*$")
        # Bare Make -j has no numeric budget. Keep an environment limit when
        # supplied; otherwise use the host CPU count instead of running serially.
        # Bound (host CPU count): cap a bare -j request at the number of logical cores.
        cmake_host_system_information(RESULT jobs QUERY NUMBER_OF_LOGICAL_CORES)
    endif()
    set(parallel_args)
    if(jobs MATCHES "^[1-9][0-9]*$")
        set(parallel_args --parallel "${jobs}")
    endif()
    # Use the resolved budget explicitly; an empty parallel-level environment
    # value would otherwise request unlimited Make jobs instead of its default.
    tc_run("${CMAKE_COMMAND}" -E env --unset=MAKEFLAGS --unset=CMAKE_BUILD_PARALLEL_LEVEL "${CMAKE_COMMAND}" --build "${entry}" --config "${config}" --target TrussC ${parallel_args} ${native_args})
endif()
