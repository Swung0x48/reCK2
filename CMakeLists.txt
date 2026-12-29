cmake_minimum_required(VERSION 3.25)

project(reCK2 VERSION 0.0.0 LANGUAGES C CXX)

if(NOT TARGET reCK2::HostAPI)
    add_subdirectory(sdk/host-api)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Every target of reCK2's own code builds with warnings as errors; libx87, the
# x87 arithmetic (MIT), a submodule in third_party, keeps its own flags. Pass
# --compile-no-warning-as-error to cmake to turn this off locally.
set(CMAKE_COMPILE_WARNING_AS_ERROR ON)

# Strict warnings, linked into every target of the project.
add_library(reck2_warnings INTERFACE)
if(MSVC)
    target_compile_options(reck2_warnings INTERFACE /W4 /permissive- /utf-8 /Zc:__cplusplus)
else()
    # GCC calls an enumerator of a scoped enum a shadow of a name in its namespace; only locals are asked of it.
    target_compile_options(reck2_warnings INTERFACE
        -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion $<IF:$<CXX_COMPILER_ID:GNU>,-Wshadow=local,-Wshadow>)
endif()

# SYSTEM: reCK2's warnings do not reach its headers.
set(RECK2_LIBX87_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/libx87 CACHE PATH
    "Checkout of libx87: the submodule; an engine gives the one its VxMath takes in")
if(NOT EXISTS ${RECK2_LIBX87_DIR}/CMakeLists.txt)
    message(FATAL_ERROR "No libx87 in ${RECK2_LIBX87_DIR}: git submodule update --init")
endif()
add_subdirectory(${RECK2_LIBX87_DIR} libx87 SYSTEM)

include(FetchContent)

# Sets `var` to the input's root: the given checkout, or a fetch of the commit
# that the table of the inputs names (sdk/inputs.txt).
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/sdk/inputs.txt)
function(reck2_input var input)
    if(${var})
        return()
    endif()
    file(STRINGS ${PROJECT_SOURCE_DIR}/sdk/inputs.txt row REGEX "^${input} ")
    separate_arguments(row UNIX_COMMAND "${row}")
    list(GET row 1 repository)
    list(GET row 2 commit)
    string(TOLOWER reck2_${input} name)
    FetchContent_Declare(${name}
        GIT_REPOSITORY https://github.com/${repository}.git
        GIT_TAG ${commit}
        GIT_SUBMODULES ""
        # A folder without a CMakeLists.txt: populate only, add nothing.
        SOURCE_SUBDIR reck2-populate-only)
    FetchContent_MakeAvailable(${name})
    set(${var} ${${name}_SOURCE_DIR} PARENT_SCOPE)
endfunction()

# VxMath, for the sort its XArray uses (src/program/sort.cpp): the one outside
# input of the core library, one header and those it includes. The CK layer
# compiles more of the same checkout (src/ck/CMakeLists.txt).
set(RECK2_VXMATH_DIR "" CACHE PATH "Checkout of VxMath; empty = fetch the pinned commit")
reck2_input(RECK2_VXMATH_DIR VxMath)

add_library(reck2
    src/codec/binary.cpp
    src/codec/text.cpp
    src/image/script_image.cpp
    src/interp/interpreter.cpp
    src/interp/kernel.cpp
    src/interp/manager.cpp
    src/lean/block_table.cpp
    src/lean/body.cpp
    src/lean/cache.cpp
    src/lean/compile.cpp
    src/lean/layout.cpp
    src/lean/library.cpp
    src/lean/print_cpp.cpp
    src/lean/operations.cpp
    src/lean/signatures.cpp
    src/lean/site_text.cpp
    src/lean/stencil_source.cpp
    src/lean/steps.cpp
    src/lean/text.cpp
    src/own/blocks.cpp
    src/own/nodes.cpp
    src/own/own_host.cpp
    src/own/snapshot.cpp
    src/own/value.cpp
    src/program/classes.cpp
    src/program/edit.cpp
    src/program/program.cpp
    src/program/sort.cpp
    src/sse/ops.cpp
    src/state/edits.cpp
    src/state/mirror.cpp
    src/state/store.cpp
    src/state/world.cpp
    src/value/types.cpp
    src/value/values.cpp
    src/vm/graph_driver.cpp
    src/vxmath/vxmath.cpp
    src/x87/ops.cpp
)
include(src/lean/printer_revision.cmake)
include(src/blocks/stencils/built_in.cmake)
target_include_directories(reck2 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_include_directories(reck2 SYSTEM PRIVATE ${RECK2_VXMATH_DIR}/include)
target_link_libraries(reck2 PUBLIC libx87::x87 PRIVATE ${CMAKE_DL_LIBS})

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
option(RECK2_INDEXED_INTERPRETER "Index the generic interpreter's stack targets and large graph entries" OFF)
if(RECK2_INDEXED_INTERPRETER)
    set_property(SOURCE src/own/own_host.cpp APPEND PROPERTY COMPILE_DEFINITIONS RECK2_INDEXED_INTERPRETER)
endif()
target_link_libraries(reck2 PRIVATE reck2_warnings)

# The reference interpreter, which walks the graphs: what lean code is compared
# with. Only tests and the replay's reference run link it.
add_library(reck2_reference STATIC src/reference/graph_interpreter.cpp)
target_link_libraries(reck2_reference PUBLIC reck2 PRIVATE reck2_warnings)

# The CK layer (docs/impl/n1-handles.md H3): built only when asked for,
# because it needs more outside inputs (src/ck/CMakeLists.txt). With the option
# off VxMath is the only one.
option(RECK2_CK "Build the CK layer and the building blocks it runs (needs outside inputs)" OFF)
if(RECK2_CK)
    add_subdirectory(src/ck)
    add_subdirectory(sdk)
endif()

enable_testing()
add_subdirectory(tests)
add_subdirectory(tools)
