# Which table of stencils a program has. A file <system>-<cpu>.inc in this folder is the table of that system
# (tools/stencils/make.py), and nothing else names it: a system without one interprets its scripts.

# <system>-<cpu> of what is built for, made as the engine's own name is (reck2_module_kit, ../CMakeLists.txt), but with the
# usual words for the CPUs and for macOS. make.py is told it too (sdk/engine.cmake).
function(reck2_stencils_name var)
    string(TOLOWER ${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR} system)
    string(REGEX REPLACE "^darwin-" "macos-" system ${system})
    string(REGEX REPLACE "-aarch64$" "-arm64" system ${system})
    if(CMAKE_SIZEOF_VOID_P EQUAL 4)  # CMake names the machine it runs on
        string(REGEX REPLACE "-(amd64|x86_64)$" "-x86" system ${system})
    else()
        string(REGEX REPLACE "-(amd64|x86_64)$" "-x64" system ${system})
    endif()
    set(${var} ${system} PARENT_SCOPE)
endfunction()

# The table of that system; empty: there is none.
function(reck2_stencils_here var)
    reck2_stencils_name(system)
    file(GLOB table CONFIGURE_DEPENDS ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/${system}.inc)
    set(${var} "${table}" PARENT_SCOPE)
endfunction()

# Compiles it into the target, whose sources have stencil_set.cpp.
function(reck2_built_in_stencils target)
    reck2_stencils_here(table)
    if(table)
        cmake_path(GET table FILENAME name)
        target_compile_definitions(${target} PRIVATE RECK2_STENCILS="stencils/${name}")
    else()
        target_compile_definitions(${target} PRIVATE RECK2_NO_STENCILS)
    endif()
endfunction()
