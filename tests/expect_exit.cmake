# Run EXE with ARGS and fail unless the exit code is EXPECT.
# ARGS separates the arguments with "|", because a ";" does not survive add_test.
# Usage: cmake -DEXE=path -DARGS=a|b|c -DEXPECT=2 -P expect_exit.cmake
string(REPLACE "|" ";" arg_list "${ARGS}")
execute_process(COMMAND "${EXE}" ${arg_list} RESULT_VARIABLE rc)
if(NOT "${rc}" STREQUAL "${EXPECT}")
  message(FATAL_ERROR "exit code ${rc}, expected ${EXPECT}")
endif()
message(STATUS "exit code ${rc} as expected")
