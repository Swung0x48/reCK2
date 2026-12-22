cmake_minimum_required(VERSION 3.25)

project(reCK2 VERSION 0.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The project has no third-party code, with one recorded exception: the x87
# transcendental instructions in third_party/bochs-fpu, Bochs files under their
# own licences built as their own shared library (its README.md). Every target
# of reCK2's own code builds with warnings as errors; those files are compiled
# with warnings off. Pass --compile-no-warning-as-error to cmake to turn this
# off locally.
set(CMAKE_COMPILE_WARNING_AS_ERROR ON)

# Strict warnings, linked into every target of the project.
add_library(reck2_warnings INTERFACE)
if(MSVC)
    target_compile_options(reck2_warnings INTERFACE /W4 /permissive- /utf-8 /Zc:__cplusplus)
else()
    target_compile_options(reck2_warnings INTERFACE
        -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow)
endif()

add_library(reck2
    src/codec/binary.cpp
    src/codec/text.cpp
    src/interp/interpreter.cpp
    src/interp/kernel.cpp
    src/interp/manager.cpp
    src/lean/derive.cpp
    src/lean/lower.cpp
    src/lean/path.cpp
    src/lean/runner.cpp
    src/lean/signatures.cpp
    src/lean/text.cpp
    src/program/classes.cpp
    src/program/edit.cpp
    src/program/program.cpp
    src/sse/ops.cpp
    src/state/edits.cpp
    src/state/mirror.cpp
    src/state/store.cpp
    src/state/world.cpp
    src/value/types.cpp
    src/value/values.cpp
    src/vxmath/vxmath.cpp
    src/x87/ops.cpp
)
target_include_directories(reck2 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

# Which sort stands where CK sorts with its unstable quicksort (sort.hpp, the
# table SortOptions; keep this list equal to it). "original" is the order of
# the original game; "stable" keeps equal keys in their order before the sort.
set(RECK2_SORT_VALUES original stable)
set(RECK2_SORT original CACHE STRING "Sort used where CK uses its unstable quicksort: ${RECK2_SORT_VALUES}")
set_property(CACHE RECK2_SORT PROPERTY STRINGS ${RECK2_SORT_VALUES})
if(NOT RECK2_SORT IN_LIST RECK2_SORT_VALUES)
    message(FATAL_ERROR "RECK2_SORT is '${RECK2_SORT}'; allowed values: ${RECK2_SORT_VALUES}")
endif()
target_compile_definitions(reck2 PUBLIC RECK2_SORT="${RECK2_SORT}")
target_link_libraries(reck2 PRIVATE reck2_warnings)

# The CK handle layer (docs/impl/n1-handles.md H3): built only when asked for,
# because it needs outside inputs (src/ck/CMakeLists.txt). With the option off
# nothing is fetched and nothing outside the repository is used.
option(RECK2_CK "Build the CK handle layer and the building blocks it runs (needs outside inputs)" OFF)
if(RECK2_CK)
    add_subdirectory(src/ck)
endif()

add_subdirectory(third_party/bochs-fpu)

enable_testing()
add_subdirectory(tests)
add_subdirectory(tools)
