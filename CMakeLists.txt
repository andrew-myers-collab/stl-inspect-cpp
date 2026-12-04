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

add_library(stlcore STATIC src/stl.cpp src/ops.cpp)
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

# Feature round CLI checks.
set(SMP ${CMAKE_CURRENT_SOURCE_DIR}/samples)
set(OUT ${CMAKE_CURRENT_BINARY_DIR})

# OBJ input and --props (shells, center of mass, principal dims).
add_test(NAME cli_obj_clean COMMAND stl-inspect ${SMP}/pyramid.obj)
add_test(NAME cli_props COMMAND stl-inspect --props ${SMP}/pyramid.obj)
set_tests_properties(cli_props PROPERTIES PASS_REGULAR_EXPRESSION "Center of mass: +5 5 1.5 \\(volume\\)")

add_test(NAME cli_gen_two_cubes COMMAND stl-inspect --generate two-cubes ${OUT}/two_cubes.stl)
set_tests_properties(cli_gen_two_cubes PROPERTIES FIXTURES_SETUP two_cubes)
add_test(NAME cli_shells_json COMMAND stl-inspect --json --props ${OUT}/two_cubes.stl)
set_tests_properties(cli_shells_json PROPERTIES FIXTURES_REQUIRED two_cubes PASS_REGULAR_EXPRESSION "\"shells\": 2, ")

# Printability: overhang area and build volume.
add_test(NAME cli_overhang COMMAND stl-inspect --overhang 45 ${OUT}/two_cubes.stl)
set_tests_properties(cli_overhang PROPERTIES FIXTURES_REQUIRED two_cubes
  PASS_REGULAR_EXPRESSION "Overhang area: +100 \\(2 faces past 45 deg\\)")
add_test(NAME cli_build_volume_fits COMMAND stl-inspect --build-volume 220x220x250 ${SMP}/cube.stl)
add_test(NAME cli_build_volume_too_small COMMAND stl-inspect --build-volume 5x5x5 ${SMP}/cube.stl)
set_tests_properties(cli_build_volume_too_small PROPERTIES WILL_FAIL TRUE)
add_test(NAME cli_build_volume_text COMMAND stl-inspect --build-volume 5x5x5 ${SMP}/cube.stl)
set_tests_properties(cli_build_volume_text PROPERTIES PASS_REGULAR_EXPRESSION "FAIL \\(exceeds build volume\\)")
add_test(NAME cli_build_volume_bad_arg COMMAND stl-inspect --build-volume 5x5 ${SMP}/cube.stl)
set_tests_properties(cli_build_volume_bad_arg PROPERTIES WILL_FAIL TRUE)

# Repair: the flipped face is fixed, and the new file passes on its own.
add_test(NAME cli_repair COMMAND stl-inspect --repair ${SMP}/flipped_face.stl ${OUT}/repaired.stl)
set_tests_properties(cli_repair PROPERTIES FIXTURES_SETUP repaired PASS_REGULAR_EXPRESSION "Flipped faces: +2")
add_test(NAME cli_repaired_file_passes COMMAND stl-inspect ${OUT}/repaired.stl)
set_tests_properties(cli_repaired_file_passes PROPERTIES FIXTURES_REQUIRED repaired)
add_test(NAME cli_repair_keeps_fin COMMAND stl-inspect --repair ${SMP}/mixed_defects.stl ${OUT}/mixed_fixed.stl --ascii)
set_tests_properties(cli_repair_keeps_fin PROPERTIES WILL_FAIL TRUE)

# Conversion with a unit scale: a 10 in cube becomes a 254 mm cube in binary STL.
add_test(NAME cli_convert COMMAND stl-inspect --convert ${SMP}/cube.stl ${OUT}/cube_mm.stl --units in:mm)
set_tests_properties(cli_convert PROPERTIES FIXTURES_SETUP converted)
add_test(NAME cli_converted_size COMMAND stl-inspect ${OUT}/cube_mm.stl)
set_tests_properties(cli_converted_size PROPERTIES FIXTURES_REQUIRED converted
  PASS_REGULAR_EXPRESSION "Size: +254 x 254 x 254")
add_test(NAME cli_convert_obj_to_ascii COMMAND stl-inspect --convert ${SMP}/pyramid.obj ${OUT}/pyramid.stl --ascii --scale 2)
add_test(NAME cli_convert_bad_units COMMAND stl-inspect --convert ${SMP}/cube.stl ${OUT}/bad.stl --units in:furlong)
set_tests_properties(cli_convert_bad_units PROPERTIES WILL_FAIL TRUE)
add_test(NAME cli_repair_rejects_scale COMMAND stl-inspect --repair ${SMP}/cube.stl ${OUT}/x.stl --scale 2)
set_tests_properties(cli_repair_rejects_scale PROPERTIES WILL_FAIL TRUE)

# SVG wireframe.
add_test(NAME cli_svg COMMAND stl-inspect --svg ${SMP}/pyramid.obj ${OUT}/pyramid.svg)
set_tests_properties(cli_svg PROPERTIES PASS_REGULAR_EXPRESSION "wrote .*pyramid.svg \\(svg, front/top/right views, 6 triangles\\)")

# Round 1: self-intersection check.
add_test(NAME cli_self_intersect_cube COMMAND stl-inspect --self-intersect 5000 ${SMP}/cube.stl)
add_test(NAME cli_self_intersect_cube_text COMMAND stl-inspect --self-intersect ${SMP}/cube.stl)
set_tests_properties(cli_self_intersect_cube_text PROPERTIES PASS_REGULAR_EXPRESSION "Self-intersections: +0[\r\n]")
add_test(NAME cli_self_intersect_overlap COMMAND stl-inspect --self-intersect ${SMP}/overlap_cubes.obj)
set_tests_properties(cli_self_intersect_overlap PROPERTIES WILL_FAIL TRUE)
add_test(NAME cli_self_intersect_overlap_text COMMAND stl-inspect --self-intersect ${SMP}/overlap_cubes.obj)
set_tests_properties(cli_self_intersect_overlap_text PROPERTIES PASS_REGULAR_EXPRESSION "FAIL \\(self-intersections\\)")
add_test(NAME cli_self_intersect_json COMMAND stl-inspect --json --self-intersect ${SMP}/overlap_cubes.obj)
set_tests_properties(cli_self_intersect_json PROPERTIES PASS_REGULAR_EXPRESSION "\"self_intersections\": [1-9][0-9]*, ")
add_test(NAME cli_self_intersect_cap COMMAND stl-inspect --self-intersect 5 ${SMP}/overlap_cubes.obj)
add_test(NAME cli_self_intersect_cap_text COMMAND stl-inspect --self-intersect 5 ${SMP}/overlap_cubes.obj)
set_tests_properties(cli_self_intersect_cap_text PROPERTIES PASS_REGULAR_EXPRESSION "Self-intersections: +skipped \\(5 triangles cap\\)")

# Round 1: hole filling in repair.
add_test(NAME cli_fill_holes COMMAND stl-inspect --repair ${SMP}/cube_hole.stl ${OUT}/hole_filled.stl --fill-holes)
set_tests_properties(cli_fill_holes PROPERTIES FIXTURES_SETUP hole_filled PASS_REGULAR_EXPRESSION "Holes filled: +1[\r\n]")
add_test(NAME cli_fill_holes_file_passes COMMAND stl-inspect ${OUT}/hole_filled.stl)
set_tests_properties(cli_fill_holes_file_passes PROPERTIES FIXTURES_REQUIRED hole_filled)
add_test(NAME cli_fill_holes_max_skips COMMAND stl-inspect --repair ${SMP}/cube_hole.stl ${OUT}/hole_max3.stl --fill-holes 3)
set_tests_properties(cli_fill_holes_max_skips PROPERTIES WILL_FAIL TRUE)
add_test(NAME cli_fill_holes_bad_max COMMAND stl-inspect --repair ${SMP}/cube_hole.stl ${OUT}/hole_bad.stl --fill-holes 2)
set_tests_properties(cli_fill_holes_bad_max PROPERTIES WILL_FAIL TRUE)

# Round 1: mass properties on the clean mesh.
add_test(NAME cli_props_clean_json COMMAND stl-inspect --json --props --props-clean ${SMP}/mixed_defects.stl)
set_tests_properties(cli_props_clean_json PROPERTIES PASS_REGULAR_EXPRESSION "\"props_clean\": true, ")
add_test(NAME cli_props_clean_needs_props COMMAND stl-inspect --props-clean ${SMP}/cube.stl)
set_tests_properties(cli_props_clean_needs_props PROPERTIES WILL_FAIL TRUE)

# Round 2: exact exit codes. add_exit_test(NAME CODE ARG...) runs stl-inspect with the args through
# tests/expect_exit.cmake and fails unless the exit code is CODE.
function(add_exit_test name code)
  string(REPLACE ";" "|" joined "${ARGN}")
  add_test(NAME ${name} COMMAND ${CMAKE_COMMAND} "-DEXE=$<TARGET_FILE:stl-inspect>" "-DARGS=${joined}"
           "-DEXPECT=${code}" -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/expect_exit.cmake)
endfunction()

# Round 2: weld across grid lines. One corner of near_split.stl is 0.009 from the cube corner, across
# the grid line of a 0.01 weld.
add_exit_test(cli_weld_near_merges 0 --weld 0.01 --weld-near ${SMP}/near_split.stl)
add_exit_test(cli_weld_near_off_splits 1 --weld 0.01 ${SMP}/near_split.stl)
add_test(NAME cli_weld_near_vertices COMMAND stl-inspect --weld 0.01 --weld-near ${SMP}/near_split.stl)
set_tests_properties(cli_weld_near_vertices PROPERTIES PASS_REGULAR_EXPRESSION "Unique vertices: +8[\r\n]")
add_exit_test(cli_weld_near_needs_weld 2 --weld-near ${SMP}/cube.stl)
add_exit_test(cli_weld_near_overflow 2 --weld 0.001 --weld-near ${SMP}/huge_coords.stl)
add_test(NAME cli_weld_near_overflow_text COMMAND stl-inspect --weld 0.001 --weld-near ${SMP}/huge_coords.stl)
set_tests_properties(cli_weld_near_overflow_text PROPERTIES PASS_REGULAR_EXPRESSION "coordinates too large for the weld grid")

# Round 2: unit size table.
add_test(NAME cli_size_table COMMAND stl-inspect --size-table ${SMP}/cube.stl)
set_tests_properties(cli_size_table PROPERTIES PASS_REGULAR_EXPRESSION "Size if in: +254 x 254 x 254 mm[\r\n]")
add_exit_test(cli_size_table_exit 0 --size-table ${SMP}/cube.stl)
add_test(NAME cli_size_table_fits COMMAND stl-inspect --size-table --build-volume 300x300x300 ${SMP}/cube.stl)
set_tests_properties(cli_size_table_fits PROPERTIES
  PASS_REGULAR_EXPRESSION "Size if in: +254 x 254 x 254 mm: fits[\r\n]+  Size if ft: +3048 x 3048 x 3048 mm: too big")
add_exit_test(cli_size_table_fits_exit 0 --size-table --build-volume 300x300x300 ${SMP}/cube.stl)
add_test(NAME cli_size_table_json COMMAND stl-inspect --json --size-table ${SMP}/cube.stl)
set_tests_properties(cli_size_table_json PROPERTIES
  PASS_REGULAR_EXPRESSION "\"size_table\": \[{\"unit\": \"mm\", \"factor\": 1, \"size_mm\": \[10, 10, 10\]}, ")
add_exit_test(cli_size_table_no_mesh 2 --size-table)

# Round 2: triangle quality.
add_test(NAME cli_quality COMMAND stl-inspect --quality ${SMP}/cube.stl)
set_tests_properties(cli_quality PROPERTIES PASS_REGULAR_EXPRESSION "Min angle: +45 deg[\r\n]")
add_test(NAME cli_quality_json COMMAND stl-inspect --json --quality ${SMP}/cube.stl)
set_tests_properties(cli_quality_json PROPERTIES PASS_REGULAR_EXPRESSION "\"quality\": {\"triangles\": 12, ")
add_test(NAME cli_sliver_deg COMMAND stl-inspect --quality --sliver-deg 50 ${SMP}/cube.stl)
set_tests_properties(cli_sliver_deg PROPERTIES PASS_REGULAR_EXPRESSION "Sliver triangles: +12 \(min angle below 50 deg\)")
add_exit_test(cli_sliver_deg_exit 0 --quality --sliver-deg 50 ${SMP}/cube.stl)
add_exit_test(cli_sliver_deg_needs_quality 2 --sliver-deg 5 ${SMP}/cube.stl)

# Round 2: table output for many files.
add_test(NAME cli_table COMMAND stl-inspect --table ${SMP}/cube.stl ${SMP}/cube_hole.stl ${SMP}/flipped_face.stl)
set_tests_properties(cli_table PROPERTIES PASS_REGULAR_EXPRESSION "3 files: 1 pass, 2 fail, 0 unreadable")
add_test(NAME cli_table_columns COMMAND stl-inspect --table ${SMP}/cube.stl ${SMP}/cube_hole.stl)
set_tests_properties(cli_table_columns PROPERTIES PASS_REGULAR_EXPRESSION
  "name +format +triangles +shells +watertight +defects[\r\n]+[^\r\n]*cube.stl +ascii +12 +1 +yes +none[\r\n]+[^\r\n]*cube_hole.stl +ascii +10 +1 +no +open edges")
add_test(NAME cli_table_missing COMMAND stl-inspect --table ${SMP}/cube.stl ${SMP}/no_such_file.stl)
set_tests_properties(cli_table_missing PROPERTIES PASS_REGULAR_EXPRESSION "no_such_file.stl +- +- +- +- +error: cannot open file")
add_exit_test(cli_table_exit_0 0 --table ${SMP}/cube.stl ${SMP}/pyramid.obj)
add_exit_test(cli_table_exit_1 1 --table ${SMP}/cube.stl ${SMP}/cube_hole.stl)
add_exit_test(cli_table_exit_2 2 --table ${SMP}/cube_hole.stl ${SMP}/no_such_file.stl)
add_exit_test(cli_table_rejects_json 2 --table --json ${SMP}/cube.stl)
