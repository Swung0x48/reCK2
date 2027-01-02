# Joins reCK2 to the headless engine's own build: engine.py gives it to the configure step as
# CMAKE_PROJECT_BallanceMMO_INCLUDE. It puts reCK2's script classes in the place of the engine's own (RECK2_OWN_CLASSES),
# with who runs scripts and the block kernels for the player, and adds the tools that run in an engine. The engine's
# sources are not touched for it.

include(${CMAKE_CURRENT_LIST_DIR}/make_sdk.cmake)
set(RECK2_ROOT ${CMAKE_CURRENT_LIST_DIR}/..)
option(CK_ENABLE_SCRIPT_ADAPTER "Use the optional behavior runtime adapter" OFF)
option(RECK2_REFERENCE_PLAYER "Build Studio's comparison player with CK2 scripts" OFF)
if(CK_ENABLE_SCRIPT_ADAPTER AND NOT TARGET reCK2::HostAPI)
    add_subdirectory(${RECK2_ROOT}/sdk/host-api ${CMAKE_BINARY_DIR}/host-api EXCLUDE_FROM_ALL)
endif()
option(RECK2_BEHAVIOR_DEBUG "Enable behavior diagnostics in the player" OFF)
option(RECK2_OWN_CLASSES "The script classes of the CK API are reCK2's own" ON)
# For tools/stencils/make.py: the engine is configured and never built, so that it needs no library from outside, and of
# the compiler no more than that it compiles. The kit is what any build of this engine for that system has, since the
# engine's own CMake files say with what its libraries are compiled.
option(RECK2_KIT_ONLY "Only the module kit" OFF)
if(RECK2_KIT_ONLY)
    foreach(sdl IN ITEMS SDL3 SDL3-static)  # what asks for SDL finds it is there already
        add_library(${sdl} INTERFACE)
        add_library(SDL3::${sdl} ALIAS ${sdl})
    endforeach()
endif()
if(RECK2_OWN_CLASSES)
    # One libx87 in the engine: the one its VxMath takes in, not the submodule.
    set(RECK2_LIBX87_DIR ${CMAKE_SOURCE_DIR}/submodule/Ballanced/Source/VxMath/deps/libx87)
    add_subdirectory(${RECK2_ROOT} ${CMAKE_BINARY_DIR}/reck2 EXCLUDE_FROM_ALL)
endif()

# CK2Static stays the name the render engine and the blocks link, so all of them follow: its include folder is the CK
# SDK, and the sources of the classes in sdk/ck are not in it any more.
function(reck2_own_script_classes)
    get_target_property(ck2 CK2Static SOURCE_DIR)
    cmake_path(SET ck2 NORMALIZE ${ck2}/../include)
    set(sdk ${CMAKE_BINARY_DIR}/reck2-sdk)
    reck2_make_sdk(${ck2} ${sdk})
    foreach(property IN ITEMS INCLUDE_DIRECTORIES INTERFACE_INCLUDE_DIRECTORIES SOURCES)
        get_target_property(value CK2Static ${property})
        string(REPLACE "${ck2}" "${sdk}" value "${value}")
        set_target_properties(CK2Static PROPERTIES ${property} "${value}")
    endforeach()

    file(GLOB classes ${RECK2_ROOT}/sdk/ck/*.h)
    list(TRANSFORM classes REPLACE ".*/(.*)\\.h$" "\\1")
    list(JOIN classes "|" classes)
    get_target_property(sources CK2Static SOURCES)
    list(FILTER sources EXCLUDE REGEX "(^|/)(${classes})\\.cpp$")
    set_target_properties(CK2Static PROPERTIES SOURCES "${sources}")

    # Their members see what CK2's own sources see, in reCK2's C++.
    file(GLOB sources ${RECK2_ROOT}/src/classes/*.cpp)
    add_library(reck2_script_classes OBJECT ${sources})
    target_include_directories(reck2_script_classes PRIVATE $<TARGET_PROPERTY:CK2Static,INCLUDE_DIRECTORIES>)
    target_compile_definitions(reck2_script_classes
        PRIVATE $<TARGET_PROPERTY:CK2Static,COMPILE_DEFINITIONS> $<$<BOOL:${WIN32}>:NOMINMAX>)
    target_link_libraries(reck2_script_classes PRIVATE reck2)
    target_link_libraries(CK2Static PRIVATE reck2_script_classes PUBLIC reck2)
endfunction()

# What printed scripts and stencils are compiled with, in RECK2_MODULE_KIT; target.txt there: what for, a word and its value a line.
macro(reck2_engine_kit)
    set(ballanced ${CMAKE_SOURCE_DIR}/submodule/Ballanced/Source)
    reck2_module_kit(${ballanced}/BuildingBlocks ${ballanced}/Managers/ParameterOperations/ParameterOperationFunctions.cpp
        ${CMAKE_BINARY_DIR}/reck2-sdk ${ballanced}/VxMath/include ${ballanced}/BuildingBlocks/X87Kernels
        ${ballanced}/BuildingBlocks/physics_RT/ivp/ivp_utility
        ${VXMATH_SIMDE_INCLUDE_DIR})  # empty where VxMath needs none
    reck2_built_in_stencils(reck2_engine_table)
    reck2_stencils_name(name)
    set(target "STENCILS ${name}\n")
    foreach(what IN ITEMS CMAKE_CXX_COMPILER CMAKE_CXX_COMPILER_ID CMAKE_CXX_COMPILER_TARGET CMAKE_SYSROOT CMAKE_OSX_SYSROOT)
        if(${what})
            string(APPEND target "${what} ${${what}}\n")
        endif()
    endforeach()
    file(CONFIGURE OUTPUT ${RECK2_MODULE_KIT}/target.txt CONTENT "${target}" @ONLY)
endmacro()

set(RECK2_ON_FIRST_CALL dbghelp.dll ole32.dll powrprof.dll shell32.dll winmm.dll)

function(reck2_join_engine)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    if(RECK2_OWN_CLASSES)
        reck2_own_script_classes()
        include(${RECK2_ROOT}/src/blocks/CMakeLists.txt)
        get_directory_property(runtime_version DIRECTORY ${RECK2_ROOT} DEFINITION PROJECT_VERSION)
        target_compile_definitions(reck2_script_classes PRIVATE RECK2_ENGINE_RUNTIME)
        set(runtime_sources ${RECK2_ROOT}/src/blocks/runtime.cpp ${RECK2_ROOT}/src/blocks/runtime_passes.cpp)
        target_sources(reck2_block_link PRIVATE ${runtime_sources})
        target_compile_definitions(reck2_block_link PRIVATE RECK2_RUNTIME_VERSION="${runtime_version}")

        set(snapshot ${RECK2_ROOT}/src/snapshot)
        add_library(reck2_snapshots STATIC
            ${snapshot}/manager.cpp ${snapshot}/support.cpp ${snapshot}/image.cpp
            ${snapshot}/objects.cpp ${snapshot}/parameters.cpp ${snapshot}/arrays.cpp
            ${snapshot}/messages.cpp ${snapshot}/scene.cpp ${snapshot}/entities.cpp
            ${snapshot}/motion.cpp ${snapshot}/callbacks.cpp ${snapshot}/picture.cpp ${snapshot}/mesh.cpp
            ${snapshot}/memory.cpp ${snapshot}/whole.cpp)
        target_link_libraries(reck2_snapshots PRIVATE CK2Static reck2 VxMathStatic)
        target_include_directories(reck2_snapshots PRIVATE
            ${CMAKE_SOURCE_DIR}/submodule/Ballanced/Source/RenderEngine/include
            ${CMAKE_BINARY_DIR}/Ballanced/RenderEngine/include)
        target_link_libraries(CK2Static PRIVATE reck2_block_link reck2_snapshots)
        if(RECK2_KIT_ONLY)
            reck2_engine_kit()
            return()
        endif()
        # A standalone simulation has no Studio player, script profile or
        # generated kernel table. CK2Static already owns its interpreter.
        if(NOT EXISTS "${CMAKE_SOURCE_DIR}/BallanceMMOServer/sim/studio_host.cpp")
            target_compile_definitions(reck2_script_classes PRIVATE RECK2_NO_SCRIPT_PROFILE)
            include(${RECK2_ROOT}/tools/ck-runtime/CMakeLists.txt)
            return()
        endif()
        if(RECK2_BEHAVIOR_DEBUG)
            target_compile_definitions(reck2_block_link PUBLIC RECK2_BEHAVIOR_DEBUG)
        endif()
        reck2_add_block_kernels(${CMAKE_SOURCE_DIR}/submodule/Ballanced/Source/BuildingBlocks
            ${RECK2_ROOT}/src/blocks/sources.txt IN_TABLE)
        # The table without what it is compiled with: those are the building blocks' folders and definitions.
        target_link_libraries(BallanceMMOSimTool PRIVATE reck2_block_kernels $<LINK_ONLY:reck2_engine_table>)
        # The player and the printer link the game provider directly. Other
        # tools use the ordinary provider in the static archive, without kernels.
        add_library(reck2_player_runtime OBJECT ${runtime_sources} ${RECK2_ROOT}/src/blocks/runtime_reports.cpp)
        target_link_libraries(reck2_player_runtime PRIVATE reck2_block_link)
        target_compile_definitions(reck2_player_runtime PRIVATE RECK2_PLAYER_RUNTIME RECK2_RUNTIME_VERSION="${runtime_version}")
        include(${RECK2_ROOT}/tools/ck-graphs/own.cmake)
        reck2_engine_kit()
        include(${RECK2_ROOT}/tools/aot/CMakeLists.txt)
        foreach(player IN ITEMS BallanceMMOSimTool reck2_aot)
            target_sources(${player} PRIVATE $<TARGET_OBJECTS:reck2_player_runtime>)
        endforeach()
        include(${RECK2_ROOT}/sdk/allocator.cmake)
        target_compile_definitions(BallanceMMOSim PRIVATE BTS_ALLOCATOR_NAME="${RECK2_ALLOCATOR}")
        foreach(program IN ITEMS BallanceMMOSimTool reck2_aot ck_graphs)
            target_link_libraries(${program} PRIVATE reck2_allocator)
        endforeach()
        if(MSVC)  # of the system's libraries for the shell, sound and crash reports a headless run calls none
            list(TRANSFORM RECK2_ON_FIRST_CALL PREPEND /DELAYLOAD: OUTPUT_VARIABLE on_first_call)
            target_link_options(BallanceMMOSimTool PRIVATE ${on_first_call})
            target_link_libraries(BallanceMMOSimTool PRIVATE delayimp)
        endif()
    endif()
    if(RECK2_OWN_CLASSES OR RECK2_REFERENCE_PLAYER)
        target_compile_definitions(BallanceMMOSim PRIVATE BTS_BATCH_TOOLS)
        target_sources(BallanceMMOSim PRIVATE ${RECK2_ROOT}/hosts/own/kept_pack.cpp ${RECK2_ROOT}/hosts/own/kept_stores.cpp
            ${RECK2_ROOT}/tools/ck-load/dump.cpp)
        target_include_directories(BallanceMMOSim PRIVATE ${CMAKE_SOURCE_DIR}/BallanceMMOServer/sim)
    endif()
    if(RECK2_REFERENCE_PLAYER)
        target_compile_definitions(BallanceMMOSim PRIVATE BTS_CK2_REFERENCE)
        target_include_directories(BallanceMMOSim PRIVATE ${RECK2_ROOT}/hosts/reference_needs ${RECK2_ROOT}/hosts/states)
        target_sources(BallanceMMOSim PRIVATE ${RECK2_ROOT}/hosts/reference_needs/reference_needs.cpp
            ${RECK2_ROOT}/hosts/states/state_export.cpp ${RECK2_ROOT}/tools/ck-load/links_ck2.cpp)
    endif()
    include(${RECK2_ROOT}/tools/ck-load/CMakeLists.txt)
    include(${RECK2_ROOT}/tools/ck-runtime/CMakeLists.txt)
    if(ANDROID)  # what SDL's own link takes in, which a static one does not say
        target_link_libraries(SDL3-static INTERFACE android log)
    endif()
endfunction()

# When all targets of the engine exist. A subdirectory cannot be added then any more, hence the include.
cmake_language(DEFER DIRECTORY ${CMAKE_SOURCE_DIR} CALL reck2_join_engine)
