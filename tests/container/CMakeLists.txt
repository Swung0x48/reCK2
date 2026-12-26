# CKRuntimeSnapshot itself, on reCK2's script classes: CK2 with these in the place of its own, as an engine has it
# (sdk/own_classes.cmake), and nothing else of an engine. Its own project, because reCK2's build has a stand-in for CK2.
#   cmake -S tests/container -B <build> -DSDL3_DIR=... -DRECK2_CK2_DIR=... -DRECK2_VXMATH_DIR=...
#         -DRECK2_BUILDINGBLOCKS_DIR=...
#   cmake --build <build> --target container_test, then ctest -R container_test
# with the checkouts CK2 and VxMath and their submodules, at the commits of sdk/inputs.txt.
cmake_minimum_required(VERSION 3.25)
project(reck2_container LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
find_package(Git REQUIRED)

add_subdirectory(../.. reck2 EXCLUDE_FROM_ALL)
include(../../sdk/own_classes.cmake)

set(VXMATH_BUILD_SHARED OFF)
set(VXMATH_BUILD_STATIC ON)
set(CK2_BUILD_SHARED OFF)
set(CK2_BUILD_STATIC ON)
set(CK2_ENABLE_RUNTIME_SNAPSHOT ON)
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)  # their options are the variables above
add_subdirectory(${RECK2_VXMATH_DIR} vxmath EXCLUDE_FROM_ALL)
add_subdirectory(${RECK2_CK2_DIR} ck2 EXCLUDE_FROM_ALL)
reck2_own_script_classes()
target_compile_definitions(reck2_script_classes PRIVATE RECK2_NO_SCRIPT_PROFILE)

# The two files of CK2 that do not compile on reCK2's classes as they are, with the patch an engine gets.
set(patched ${CMAKE_BINARY_DIR}/patched)
set(patch ${RECK2_ROOT}/sdk/patches/0119-public-calls.diff)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${patch})
get_target_property(sources CK2Static SOURCES)
foreach(file IN ITEMS CKCallbackFunctions CKParameterManager)
    list(FILTER sources EXCLUDE REGEX "(^|/)${file}\\.cpp$")
    list(APPEND sources ${patched}/submodule/Ballanced/Source/CK2/src/${file}.cpp)
    configure_file(${RECK2_CK2_DIR}/src/${file}.cpp ${patched}/submodule/Ballanced/Source/CK2/src/${file}.cpp
        COPYONLY)
endforeach()
set_target_properties(CK2Static PROPERTIES SOURCES "${sources}")
target_include_directories(CK2Static PRIVATE ${RECK2_CK2_DIR}/src)
execute_process(COMMAND ${CMAKE_COMMAND} -E env GIT_CEILING_DIRECTORIES=${CMAKE_BINARY_DIR}
    ${GIT_EXECUTABLE} apply --ignore-whitespace ${patch}
    WORKING_DIRECTORY ${patched} COMMAND_ERROR_IS_FATAL ANY)

# A block with its kernel.
set(RECK2_BUILDINGBLOCKS_DIR "" CACHE PATH "Checkout of CKBuildingBlocks")
add_library(LogicsStatic STATIC ${RECK2_BUILDINGBLOCKS_DIR}/Logics/Behaviors/Counter.cpp)
target_link_libraries(LogicsStatic PUBLIC CK2Static VxMathStatic)
include(${RECK2_ROOT}/src/blocks/CMakeLists.txt)
file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/kernel_sources.txt CONTENT "Logics/Behaviors/Counter.cpp\n")
reck2_add_block_kernels(${RECK2_BUILDINGBLOCKS_DIR} ${CMAKE_BINARY_DIR}/kernel_sources.txt)
if(NOT MSVC)
    set(quiet -w)
else()
    set(quiet /w /Zc:strictStrings-)
endif()
target_compile_options(LogicsStatic PUBLIC ${quiet})

enable_testing()
add_executable(container_test container_test.cpp)
target_link_libraries(container_test PRIVATE reck2_block_kernels LogicsStatic)
add_test(NAME container_test COMMAND container_test)
