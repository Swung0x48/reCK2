# new and delete of our programs that hold an engine: mimalloc's or the system's. That is the program's to choose and not
# the engine's (hosts/README.md). They are objects of the program itself: out of an archive they might be left out.
#
# new and delete and not malloc: MSVC's malloc can only be replaced with a DLL and a second one beside every program, and
# this way the three compilers build the same.

set(RECK2_ALLOCATOR_VALUES mimalloc system)
set(RECK2_ALLOCATOR mimalloc CACHE STRING "new and delete of the programs with an engine: ${RECK2_ALLOCATOR_VALUES}")
set_property(CACHE RECK2_ALLOCATOR PROPERTY STRINGS ${RECK2_ALLOCATOR_VALUES})
if(NOT RECK2_ALLOCATOR IN_LIST RECK2_ALLOCATOR_VALUES)
    message(FATAL_ERROR "RECK2_ALLOCATOR is '${RECK2_ALLOCATOR}'; allowed values: ${RECK2_ALLOCATOR_VALUES}")
endif()

add_library(reck2_allocator OBJECT ${CMAKE_CURRENT_LIST_DIR}/../hosts/own/allocator.cpp)
if(RECK2_ALLOCATOR STREQUAL mimalloc)
    set(RECK2_MIMALLOC_DIR "" CACHE PATH "Checkout of mimalloc; empty = fetch the pinned commit")
    reck2_input(RECK2_MIMALLOC_DIR mimalloc)
    # The whole of it in one unit. Its own CMake compiles it as C++ with MSVC, for the atomics.
    target_sources(reck2_allocator PRIVATE ${RECK2_MIMALLOC_DIR}/src/static.c)
    if(MSVC)
        set_source_files_properties(${RECK2_MIMALLOC_DIR}/src/static.c PROPERTIES LANGUAGE CXX)
        target_compile_options(reck2_allocator PRIVATE /Zc:__cplusplus)  # else its header leaves out the aligned new
    endif()
    target_include_directories(reck2_allocator SYSTEM PRIVATE ${RECK2_MIMALLOC_DIR}/include)
    target_compile_definitions(reck2_allocator PRIVATE RECK2_MIMALLOC MI_STATIC_LIB MI_DEBUG=0 MI_STATS=0 MI_PROFILE=0)
    # A program that ends gives all its memory back at once, so by default mimalloc does not look for free pages to return
    # before: a few milliseconds of every run. ON: it does, as it would by itself: for a tool that counts what is left at
    # the end. The engine's own teardown is the same either way.
    option(RECK2_ALLOCATOR_COLLECT_ON_EXIT "mimalloc returns its free pages to the system before the process ends" OFF)
    if(NOT RECK2_ALLOCATOR_COLLECT_ON_EXIT)
        target_compile_definitions(reck2_allocator PRIVATE MI_SKIP_COLLECT_ON_EXIT)
    endif()
    set_target_properties(reck2_allocator PROPERTIES COMPILE_WARNING_AS_ERROR OFF)
    find_package(Threads REQUIRED)
    target_link_libraries(reck2_allocator PUBLIC Threads::Threads)
endif()
