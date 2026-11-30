cmake_minimum_required(VERSION 3.16)
project(stl_inspect LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
  add_compile_options(/W4 /utf-8)
else()
  add_compile_options(-Wall -Wextra -Wpedantic)
endif()

add_library(stlcore STATIC src/stl.cpp)
target_include_directories(stlcore PUBLIC src)

add_executable(stl-inspect src/main.cpp)
target_link_libraries(stl-inspect PRIVATE stlcore)

enable_testing()

add_executable(stl_tests tests/test_stl.cpp)
target_link_libraries(stl_tests PRIVATE stlcore)
target_compile_definitions(stl_tests PRIVATE SAMPLES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/samples")

# Unit checks.
add_test(NAME unit COMMAND stl_tests)

# CLI checks: exit code 0 for a clean mesh, nonzero for a mesh with defects.
add_test(NAME cli_clean_cube COMMAND stl-inspect ${CMAKE_CURRENT_SOURCE_DIR}/samples/cube.stl)
add_test(NAME cli_defects_exit_nonzero COMMAND stl-inspect --json ${CMAKE_CURRENT_SOURCE_DIR}/samples/mixed_defects.stl)
set_tests_properties(cli_defects_exit_nonzero PROPERTIES WILL_FAIL TRUE)
add_test(NAME cli_json_content COMMAND stl-inspect --json ${CMAKE_CURRENT_SOURCE_DIR}/samples/mixed_defects.stl)
set_tests_properties(cli_json_content PROPERTIES PASS_REGULAR_EXPRESSION "\"nonmanifold_edges\": 1, ")
add_test(NAME cli_missing_file COMMAND stl-inspect ${CMAKE_CURRENT_SOURCE_DIR}/samples/no_such_file.stl)
set_tests_properties(cli_missing_file PROPERTIES WILL_FAIL TRUE)
add_test(NAME cli_generate COMMAND stl-inspect --generate cube-hole ${CMAKE_CURRENT_BINARY_DIR}/gen_hole.stl --ascii)
add_test(NAME cli_demo COMMAND stl-inspect --demo ${CMAKE_CURRENT_BINARY_DIR}/demo-out)
