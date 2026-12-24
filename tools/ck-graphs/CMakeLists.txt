# The graph runner against a real CK2 (docs/spec/ck-graphs.md). Its own project:
# reCK2's build has no real CK2. The caller says which one:
# CK2_INCLUDE_DIRS, CK2_DEFINITIONS, CK2_LIBRARIES; RECK2_LEAN when it has
# hosts/ck2/0108, 0114 and 0118, for ck_graphs --lean: that builds only at the
# commit the reference player is made from, whose code sits on CK2's own objects.
cmake_minimum_required(VERSION 3.25)
project(ck_graphs LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(ck_graphs ck_graphs.cpp ${CK_GRAPHS_EXTRA_SOURCES})
target_include_directories(ck_graphs PRIVATE ${CK2_INCLUDE_DIRS})
target_compile_definitions(ck_graphs PRIVATE ${CK2_DEFINITIONS})
if(RECK2_LEAN)
    # The library links its engine's targets by their names.
    add_library(CK2Static INTERFACE)
    target_include_directories(CK2Static INTERFACE ${CK2_INCLUDE_DIRS})
    target_compile_definitions(CK2Static INTERFACE ${CK2_DEFINITIONS})
    target_link_libraries(CK2Static INTERFACE ${CK2_LIBRARIES})
    add_library(VxMathStatic INTERFACE)
    include(../../src/blocks/CMakeLists.txt)
    add_subdirectory(../../hosts/lean reck2_lean)
    target_compile_definitions(ck_graphs PRIVATE RECK2_LEAN)
    target_link_libraries(ck_graphs PRIVATE reck2_lean_ck)
endif()
target_link_libraries(ck_graphs PRIVATE ${CK2_LIBRARIES})
if(MSVC)
    # The CK headers bind string literals to char*.
    target_compile_options(ck_graphs PRIVATE /Zc:strictStrings-)
endif()

# The recorded results of the original (tests/data). The cases of
# ck_graphs_differ.txt are not tested here: the rebuilt CK2 is known to fail them.
enable_testing()
set(DATA ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/data)
add_test(NAME ck_graphs COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:ck_graphs>
         -DTABLE=${DATA}/ck_graphs.txt -DEXPECTED=${DATA}/ck_graphs.expected -DRESULT=ck_graphs.result
         -P ${CMAKE_CURRENT_SOURCE_DIR}/compare.cmake)
if(RECK2_LEAN)
    add_test(NAME ck_graphs_lean COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:ck_graphs> "-DOPTIONS=--lean;--check;--pair"
             -DTABLE=${DATA}/ck_graphs.txt -DEXPECTED=${DATA}/ck_graphs.expected -DRESULT=ck_graphs_lean.result
             -P ${CMAKE_CURRENT_SOURCE_DIR}/compare.cmake)
    add_test(NAME ck_graphs_kernels COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:ck_graphs> "-DOPTIONS=--lean;--kernels;--check"
             -DTABLE=${DATA}/ck_graphs.txt -DEXPECTED=${DATA}/ck_graphs.expected -DRESULT=ck_graphs_kernels.result
             -P ${CMAKE_CURRENT_SOURCE_DIR}/compare.cmake)
endif()
