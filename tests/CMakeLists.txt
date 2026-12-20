# CTest integration for the official CodeCrafters Redis tester.
#
# tests/codecrafters_cases.json is generated from the tester's Go test-case
# definitions by scripts/generate_codecrafters_test_cases.py. Each stage is a
# separate CTest test that runs `redis-tester` against the just-built server.

set(CODECRAFTERS_TESTER "" CACHE FILEPATH
    "Path to the codecrafters-io/redis-tester executable used by CTest")

if(NOT CODECRAFTERS_TESTER AND DEFINED ENV{CODECRAFTERS_TESTER})
    set(CODECRAFTERS_TESTER "$ENV{CODECRAFTERS_TESTER}" CACHE FILEPATH
        "Path to the codecrafters-io/redis-tester executable used by CTest" FORCE)
endif()

if(NOT CODECRAFTERS_TESTER)
    find_program(REDIS_TESTER_PROGRAM NAMES redis-tester)
    if(REDIS_TESTER_PROGRAM)
        set(CODECRAFTERS_TESTER "${REDIS_TESTER_PROGRAM}" CACHE FILEPATH
            "Path to the codecrafters-io/redis-tester executable used by CTest" FORCE)
    endif()
endif()

option(REDIS_ENABLE_CODECRAFTERS_TESTS
    "Register the CodeCrafters redis-tester stages as CTest tests" ON)

if(NOT REDIS_ENABLE_CODECRAFTERS_TESTS)
    message(STATUS "CodeCrafters CTest stages disabled")
    return()
endif()

if(NOT CODECRAFTERS_TESTER)
    message(STATUS "CodeCrafters CTest stages skipped: set CODECRAFTERS_TESTER "
                   "to the redis-tester executable")
    return()
endif()

if(NOT EXISTS "${CODECRAFTERS_TESTER}")
    message(WARNING "CodeCrafters CTest stages skipped: "
                    "CODECRAFTERS_TESTER does not exist: ${CODECRAFTERS_TESTER}")
    return()
endif()

if(DEFINED ENV{REDIS_CODECRAFTERS_TEST_ISOLATE_NETWORK})
    set(_redis_isolate_default "$ENV{REDIS_CODECRAFTERS_TEST_ISOLATE_NETWORK}")
else()
    set(_redis_isolate_default OFF)
endif()
option(REDIS_CODECRAFTERS_TEST_ISOLATE_NETWORK
    "Run each CodeCrafters stage in a private network namespace (requires bwrap)"
    ${_redis_isolate_default})
set(_redis_isolation_arg "")
if(REDIS_CODECRAFTERS_TEST_ISOLATE_NETWORK)
    find_program(REDIS_BWRAP_EXECUTABLE NAMES bwrap)
    if(NOT REDIS_BWRAP_EXECUTABLE)
        message(FATAL_ERROR "REDIS_CODECRAFTERS_TEST_ISOLATE_NETWORK is ON but "
                            "bwrap was not found")
    endif()
    set(_redis_isolation_arg "-DBWRAP=${REDIS_BWRAP_EXECUTABLE}")
    message(STATUS "CodeCrafters CTest stages run in a private network namespace "
                   "via ${REDIS_BWRAP_EXECUTABLE}")
endif()

set(REDIS_CODECRAFTERS_CASES_FILE
    "${CMAKE_CURRENT_SOURCE_DIR}/codecrafters_cases.json")
if(NOT EXISTS "${REDIS_CODECRAFTERS_CASES_FILE}")
    message(FATAL_ERROR "Missing ${REDIS_CODECRAFTERS_CASES_FILE}; regenerate it with "
                        "scripts/generate_codecrafters_test_cases.py")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${REDIS_CODECRAFTERS_CASES_FILE}")

file(READ "${REDIS_CODECRAFTERS_CASES_FILE}" _redis_cases_json)
string(JSON _redis_case_count LENGTH "${_redis_cases_json}")
set(_redis_registered 0)
math(EXPR _redis_last_index "${_redis_case_count} - 1")

foreach(_redis_index RANGE 0 ${_redis_last_index})
    string(JSON _redis_case GET "${_redis_cases_json}" ${_redis_index})
    string(JSON _redis_slug GET "${_redis_case}" slug)
    string(JSON _redis_ctest_name GET "${_redis_case}" ctest_name)
    string(JSON _redis_group GET "${_redis_case}" group)

    add_test(NAME "${_redis_ctest_name}"
        COMMAND "${CMAKE_COMMAND}"
                "-DTESTER=${CODECRAFTERS_TESTER}"
                "-DSERVER=$<TARGET_FILE:redis>"
                "-DSLUG=${_redis_slug}"
                "-DCASES_FILE=${REDIS_CODECRAFTERS_CASES_FILE}"
                "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/stages/${_redis_slug}"
                ${_redis_isolation_arg}
                -P "${CMAKE_CURRENT_SOURCE_DIR}/run_codecrafters_stage.cmake")
    set_tests_properties("${_redis_ctest_name}" PROPERTIES
        LABELS "codecrafters;${_redis_group}"
        RUN_SERIAL TRUE
        TIMEOUT 120)
    math(EXPR _redis_registered "${_redis_registered} + 1")
endforeach()

message(STATUS "Registered ${_redis_registered} CodeCrafters CTest stages")
