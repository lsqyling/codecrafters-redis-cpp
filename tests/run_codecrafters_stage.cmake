# Runs one CodeCrafters redis-tester stage with an isolated working directory.
#
# Invoked by CTest as:
#   cmake -DTESTER=... -DSERVER=... -DSLUG=... -DCASES_FILE=... -DWORK_DIR=... \
#         [-DBWRAP=...] -P tests/run_codecrafters_stage.cmake

foreach(_required TESTER SERVER SLUG CASES_FILE WORK_DIR)
    if(NOT DEFINED ${_required} OR "${${_required}}" STREQUAL "")
        message(FATAL_ERROR "Missing required argument -D${_required}=...")
    endif()
endforeach()

file(READ "${CASES_FILE}" _redis_cases_json)
string(JSON _redis_case_count LENGTH "${_redis_cases_json}")
set(_redis_title "")
math(EXPR _redis_last_index "${_redis_case_count} - 1")
foreach(_redis_index RANGE 0 ${_redis_last_index})
    string(JSON _redis_case GET "${_redis_cases_json}" ${_redis_index})
    string(JSON _redis_slug GET "${_redis_case}" slug)
    if(_redis_slug STREQUAL "${SLUG}")
        string(JSON _redis_title GET "${_redis_case}" title)
        break()
    endif()
endforeach()
if(_redis_title STREQUAL "")
    message(FATAL_ERROR "Stage slug '${SLUG}' not found in ${CASES_FILE}")
endif()

file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")

file(WRITE "${WORK_DIR}/codecrafters.yml" "debug: false\nbuildpack: cpp-23\n")
file(WRITE "${WORK_DIR}/your_program.sh"
     "#!/bin/sh\nexec \"${SERVER}\" \"$@\"\n")
file(CHMOD "${WORK_DIR}/your_program.sh"
     PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE
                 GROUP_READ GROUP_EXECUTE
                 WORLD_READ WORLD_EXECUTE)

# Build the one-element test-case descriptor expected by redis-tester.
string(REPLACE "\\" "\\\\" _redis_title_json "${_redis_title}")
string(REPLACE "\"" "\\\"" _redis_title_json "${_redis_title_json}")
set(_redis_cases_json
    "[{\"slug\":\"${SLUG}\",\"tester_log_prefix\":\"${SLUG}\",\"title\":\"${_redis_title_json}\"}]")

set(_redis_test_command
    "${CMAKE_COMMAND}" -E env
    "CODECRAFTERS_REPOSITORY_DIR=${WORK_DIR}"
    "CODECRAFTERS_TEST_CASES_JSON=${_redis_cases_json}"
    "CODECRAFTERS_SKIP_ANTI_CHEAT=true"
    "${TESTER}")

if(DEFINED BWRAP AND NOT BWRAP STREQUAL "")
    set(_redis_exec_command
        "${BWRAP}" --unshare-net --bind / / --dev /dev --proc /proc --
        ${_redis_test_command})
else()
    set(_redis_exec_command ${_redis_test_command})
endif()

message(STATUS "Running CodeCrafters stage ${SLUG}: ${_redis_title}")
execute_process(
    COMMAND ${_redis_exec_command}
    WORKING_DIRECTORY "${WORK_DIR}"
    RESULT_VARIABLE _redis_result)

if(_redis_result EQUAL 0)
    file(REMOVE_RECURSE "${WORK_DIR}")
    message(STATUS "Stage ${SLUG} passed")
else()
    message(FATAL_ERROR "Stage ${SLUG} failed with exit code ${_redis_result}; "
                        "work directory kept at ${WORK_DIR}")
endif()
