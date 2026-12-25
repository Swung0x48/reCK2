# The CK layer (docs/impl/n1-handles.md H3) and the outside code it runs.
#
# Five outside inputs, each the root of a checkout. A variable left empty means:
# fetch that input at the commit below. CK2's is the one the engines are built
# from too (sdk/engine.py reads it here, hosts/tas-studio names it again), and
# VxMath's and the blocks' are those of BMMO_COMMIT in sdk/engine.py, which
# checks that; the others are those the oracle traces were built from. Nothing
# of theirs is copied into this repository, and their own CMake files are never
# run (CK2's would fetch another VxMath, VxMath's and the input manager's need
# SDL3).
#
# The engines compute with the x87's rounding (VX_X87_GAME), the traces were
# recorded without it, and so is this build: VxMath's x87 routines, all that
# needs libx87 there, are left out.

include(FetchContent)

set(RECK2_CK2_DIR "" CACHE PATH "Checkout of Swung0x48/CK2 (headers); empty = fetch the pinned commit")
set(RECK2_VXMATH_DIR "" CACHE PATH "Checkout of Swung0x48/VxMath; empty = fetch the pinned commit")
set(RECK2_BUILDINGBLOCKS_DIR "" CACHE PATH "Checkout of Swung0x48/CKBuildingBlocks; empty = fetch the pinned commit")
set(RECK2_PARAMOPS_DIR "" CACHE PATH "Checkout of doyaGu/CKParameterOperations; empty = fetch the pinned commit")
set(RECK2_INPUTMANAGER_DIR "" CACHE PATH "Checkout of doyaGu/SdlInputManager; empty = fetch the pinned commit")

# Sets `var` to the input's root: the given checkout, or a fetch of `commit`.
function(reck2_ck_input var name repository commit)
    if(${var})
        return()
    endif()
    FetchContent_Declare(${name}
        GIT_REPOSITORY ${repository}
        GIT_TAG ${commit}
        GIT_SUBMODULES ""
        # A folder without a CMakeLists.txt: populate only, add nothing.
        SOURCE_SUBDIR reck2-populate-only)
    FetchContent_MakeAvailable(${name})
    set(${var} ${${name}_SOURCE_DIR} PARENT_SCOPE)
endfunction()

reck2_ck_input(RECK2_CK2_DIR reck2_ck2
    https://github.com/Swung0x48/CK2.git 3a58ad490cd05fd563e7940590264aaf3b9313f7)
reck2_ck_input(RECK2_VXMATH_DIR reck2_vxmath
    https://github.com/Swung0x48/VxMath.git 5cfd380c36359c1f088bcb892348984523b8066c)
reck2_ck_input(RECK2_BUILDINGBLOCKS_DIR reck2_buildingblocks
    https://github.com/Swung0x48/CKBuildingBlocks.git 925765e3fb79fb5cdaa813282c181c63de8153e0)
reck2_ck_input(RECK2_PARAMOPS_DIR reck2_paramops
    https://github.com/doyaGu/CKParameterOperations.git 85767adbdf70c327fcb9da9d179285a390bd6756)
# Ballanced's input manager (n2-world.md, decision 8), at the commit the trace
# build's tree pins; the trace build itself is headless and leaves it out.
# Nothing of it is compiled: reCK2's input manager is its own (managers.cpp).
# Parameters.cpp registers the Keyboard Key parameter type Key Event reads,
# whose row in types.cpp comes with that block.
reck2_ck_input(RECK2_INPUTMANAGER_DIR reck2_inputmanager
    https://github.com/doyaGu/SdlInputManager.git 62c386ccc060da97687abcb839bf6344b4842446)

foreach(file IN ITEMS ${RECK2_CK2_DIR}/include/CKAll.h ${RECK2_VXMATH_DIR}/src/XString.cpp
        ${RECK2_BUILDINGBLOCKS_DIR}/Logics/Behaviors/BinarySwitch.cpp
        ${RECK2_PARAMOPS_DIR}/ParameterOperationFunctions.cpp
        ${RECK2_INPUTMANAGER_DIR}/Parameters.cpp)
    if(NOT EXISTS ${file})
        message(FATAL_ERROR "RECK2_CK: ${file} not found; check the RECK2_*_DIR variables")
    endif()
endforeach()

# The CK SDK (sdk/make_sdk.cmake): the headers of the other implementation
# with reCK2's own script classes in place of its. Every unit of this build
# that includes a CK header sees these and no others.
include(${PROJECT_SOURCE_DIR}/sdk/make_sdk.cmake)
set(RECK2_CK_SDK ${PROJECT_BINARY_DIR}/ck-sdk)
reck2_make_sdk(${RECK2_CK2_DIR}/include ${RECK2_CK_SDK})
file(GLOB reck2_own_headers CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/sdk/ck/*.h)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${reck2_own_headers})

# What every unit that includes the CK headers needs. They are SYSTEM, so
# reCK2's warnings do not reach them. CKDefines.h tests WIN32, not _WIN32. On
# MSVC every such unit also gets the __cplusplus check (same_cplusplus.h) as a
# forced include, the outside sources included, so that a unit compiled with
# /Zc:__cplusplus fails.
add_library(reck2_ck_headers INTERFACE)
target_include_directories(reck2_ck_headers SYSTEM INTERFACE ${RECK2_CK_SDK} ${RECK2_VXMATH_DIR}/include)
target_include_directories(reck2_ck_headers INTERFACE ${PROJECT_SOURCE_DIR}/include)
target_compile_definitions(reck2_ck_headers INTERFACE CK_LIB VX_LIB $<$<PLATFORM_ID:Windows>:WIN32 _WINDOWS>)
target_compile_options(reck2_ck_headers INTERFACE
    $<$<CXX_COMPILER_ID:MSVC>:/FI${CMAKE_CURRENT_SOURCE_DIR}/same_cplusplus.h>)

# The building blocks of this round (RealBlocks, blocks.cpp), each compiled
# unchanged.
set(RECK2_CK_BLOCK_SOURCES
    ${RECK2_BUILDINGBLOCKS_DIR}/Logics/Behaviors/BinarySwitch.cpp
    ${RECK2_BUILDINGBLOCKS_DIR}/Logics/Behaviors/Calculator.cpp
    ${RECK2_BUILDINGBLOCKS_DIR}/Logics/Behaviors/Counter.cpp
    ${RECK2_BUILDINGBLOCKS_DIR}/Logics/Behaviors/DoOp.cpp
    ${RECK2_BUILDINGBLOCKS_DIR}/Logics/Behaviors/hsv_rgb.cpp
    ${RECK2_BUILDINGBLOCKS_DIR}/Logics/Behaviors/Identity.cpp
    ${RECK2_BUILDINGBLOCKS_DIR}/Logics/Behaviors/Interpolator.cpp
    ${RECK2_BUILDINGBLOCKS_DIR}/Logics/Behaviors/LinearProgression.cpp
    "${RECK2_BUILDINGBLOCKS_DIR}/Logics/Behaviors/Mini Calculator.cpp"
    ${RECK2_BUILDINGBLOCKS_DIR}/Logics/Behaviors/Nop.cpp
    ${RECK2_BUILDINGBLOCKS_DIR}/Logics/Behaviors/ParameterSelector.cpp
    ${RECK2_BUILDINGBLOCKS_DIR}/Logics/Behaviors/PerSecond.cpp
    ${RECK2_BUILDINGBLOCKS_DIR}/Logics/Behaviors/sequencer.cpp
    ${RECK2_BUILDINGBLOCKS_DIR}/Logics/Behaviors/StreamingEvent.cpp
    ${RECK2_BUILDINGBLOCKS_DIR}/Logics/Behaviors/SwitchOnMessage.cpp
    ${RECK2_BUILDINGBLOCKS_DIR}/Logics/Behaviors/SwitchOnParameter.cpp
    ${RECK2_BUILDINGBLOCKS_DIR}/Logics/Behaviors/Test.cpp
    ${RECK2_BUILDINGBLOCKS_DIR}/Logics/Behaviors/Threshold.cpp
    ${RECK2_BUILDINGBLOCKS_DIR}/Logics/Behaviors/TimerMini.cpp
    ${RECK2_BUILDINGBLOCKS_DIR}/Logics/Behaviors/TimeTimer.cpp
)

# The standard operation library (n1-handles.md H8), compiled unchanged; its
# entry points under CK_LIB are CKParamOpInitializeOperationTypes and
# CKParamOpInitializeOperationFunctions (context.cpp calls them).
set(RECK2_CK_OPERATION_SOURCES
    ${RECK2_PARAMOPS_DIR}/ParameterOperations.cpp
    ${RECK2_PARAMOPS_DIR}/ParameterOperationFunctions.cpp
)

# The TT Toolbox time manager (graph-bytecode.md 8.6, n2-world.md W6),
# compiled unchanged; the context makes one (managers.hpp). Its header only for
# the units that name it (managers.hpp, world_test), not the folder's others.
set(RECK2_TT_TOOLBOX_DIR ${RECK2_BUILDINGBLOCKS_DIR}/TT_Toolbox_RT)
add_library(reck2_tt_time_header INTERFACE)
target_include_directories(reck2_tt_time_header SYSTEM INTERFACE ${RECK2_TT_TOOLBOX_DIR})

# The outside sources, compiled unchanged with the trace build's options: on
# MSVC those are CMake's defaults for RelWithDebInfo (/DWIN32 /D_WINDOWS
# /EHsc /Zi /O2 /Ob1 /DNDEBUG /MD, C++20; /GR is the compiler's default), the
# configuration the real-data checks use. On GCC and Clang no fused
# multiply-add, as in VxMath's own build (-ffp-contract=off). No reCK2
# warnings, no /Zc:__cplusplus. VxMath: only the files the link needs; the
# box intersection (VxIntersect_BoxBox.cpp, world_math.cpp calls it) names the
# other four VxIntersect files' dispatch rebuilds, and those VxVector.cpp.
# Its dispatch tables start as the scalar ones, and only InitVxMath,
# VxSetSIMDOverride and VxSIMDDispatchRebuildAll replace them. Nothing here
# calls them, and nothing does in the trace build: the last two have no
# caller, InitVxMath only VxMath's own DllMain (src/VxMath.cpp, line 964: only
# without VX_LIB), and the trace build links VxMath statically (BallanceMMO's
# cmake/BallancedHeadless.cmake sets VXMATH_BUILD_STATIC ON and
# VXMATH_BUILD_SHARED OFF; VX_LIB from VxMath's src/CMakeLists.txt, line 360).
# So both use the scalar table.
add_library(reck2_ck_outside OBJECT
    ${RECK2_VXMATH_DIR}/src/XString.cpp
    ${RECK2_VXMATH_DIR}/src/VxQuaternion.cpp
    ${RECK2_VXMATH_DIR}/src/VxVector.cpp
    ${RECK2_VXMATH_DIR}/src/VxIntersect_BoxBox.cpp
    ${RECK2_VXMATH_DIR}/src/VxIntersect_FaceFace.cpp
    ${RECK2_VXMATH_DIR}/src/VxIntersect_Frustum.cpp
    ${RECK2_VXMATH_DIR}/src/VxIntersect_Plane.cpp
    ${RECK2_VXMATH_DIR}/src/VxIntersect_Sphere.cpp
    ${RECK2_TT_TOOLBOX_DIR}/TimeManager.cpp
    ${RECK2_CK_BLOCK_SOURCES}
    ${RECK2_CK_OPERATION_SOURCES}
)
target_link_libraries(reck2_ck_outside PRIVATE reck2_ck_headers)
if(MSVC)
    target_compile_options(reck2_ck_outside PRIVATE /w)
else()
    target_compile_options(reck2_ck_outside PRIVATE -w -ffp-contract=off)
endif()
set_target_properties(reck2_ck_outside PROPERTIES COMPILE_WARNING_AS_ERROR OFF)

# reCK2's strict warnings for its own units that include the Ballanced headers:
# those of reck2_warnings without /Zc:__cplusplus (it changes what the headers
# define, same_cplusplus.h) and /utf-8 (the outside sources do not have it
# either), so that an inline function of the headers is compiled alike in
# every unit. /permissive- comes with /std:c++20 anyway.
add_library(reck2_ck_warnings INTERFACE)
if(MSVC)
    target_compile_options(reck2_ck_warnings INTERFACE /W4 /wd4324)  # 4324: padding that alignas asked for
else()
    target_link_libraries(reck2_ck_warnings INTERFACE reck2_warnings)
endif()

# The script classes (sdk/ck). They use the rest of CK2 only through its API,
# so any program that has it, the other implementation or the stand-in below,
# can take them. Objects, because the two need each other.
add_library(reck2_classes OBJECT
    ../classes/behavior.cpp
    ../classes/behavior_edit.cpp
    ../classes/debug_steps.cpp
    ../classes/engine.cpp
    ../classes/engine_snapshot.cpp
    ../classes/frame.cpp
    ../classes/frame_record.cpp
    ../classes/manager.cpp
    ../classes/operation.cpp
    ../classes/parameter.cpp
    ../classes/parameter_in.cpp
    ../classes/port.cpp
    ../classes/prototype.cpp
)
target_link_libraries(reck2_classes PUBLIC reck2 reck2_ck_headers PRIVATE reck2_ck_warnings)
target_compile_definitions(reck2_classes PRIVATE NOMINMAX RECK2_NO_SCRIPT_PROFILE)

# The stand-in for the rest of CK2.
add_library(reck2_ck STATIC
    array.cpp
    blocks.cpp
    collision.cpp
    context.cpp
    declaration.cpp
    entity.cpp
    fatal_stubs.cpp
    group.cpp
    managers.cpp
    objects.cpp
    types.cpp
    unwritten.cpp
    $<TARGET_OBJECTS:reck2_classes>
    vx_time.cpp
    world_math.cpp
    $<TARGET_OBJECTS:reck2_ck_outside>
)
target_link_libraries(reck2_ck PUBLIC reck2 reck2_ck_headers PRIVATE reck2_ck_warnings reck2_tt_time_header)
# Its own floating point unfused too: the string functions in types.cpp and
# the world arithmetic seam, world_math.cpp, whose VxMatrix.inl inlines then
# compute as in the trace build (there the render engine's units, MSVC x64
# RelWithDebInfo as above, VxMath at SIMD level SSE2 without VX_SIMD_NONE, so
# the SSE branch).
if(NOT MSVC)
    target_compile_options(reck2_ck PRIVATE -ffp-contract=off)
endif()

# The kernels of these blocks (src/blocks): the engine's targets it asks for are the stand-in's here.
add_library(CK2Static ALIAS reck2_ck)
add_library(VxMathStatic ALIAS reck2_ck_headers)
add_library(LogicsStatic ALIAS reck2_ck_outside)
include(${PROJECT_SOURCE_DIR}/src/blocks/CMakeLists.txt)
file(STRINGS ${PROJECT_SOURCE_DIR}/src/blocks/sources.txt reck2_kernel_sources REGEX "^[^#]")
set(reck2_here)
foreach(line IN LISTS reck2_kernel_sources)
    string(REGEX REPLACE " [-+] .*" "" source ${line})
    if("${RECK2_BUILDINGBLOCKS_DIR}/${source}" IN_LIST RECK2_CK_BLOCK_SOURCES)
        string(APPEND reck2_here "${line}\n")
    endif()
endforeach()
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/kernel_sources.txt CONTENT "@reck2_here@" @ONLY)
reck2_add_block_kernels(${RECK2_BUILDINGBLOCKS_DIR} ${CMAKE_CURRENT_BINARY_DIR}/kernel_sources.txt IN_TABLE)

# ... and what a printed script needs to be a module of its own.
reck2_module_kit(${RECK2_BUILDINGBLOCKS_DIR} ${RECK2_PARAMOPS_DIR}/ParameterOperationFunctions.cpp ${RECK2_CK_SDK} ${RECK2_VXMATH_DIR}/include)
