# The first word of a printed script's key (key_of, print_cpp.hpp): a hash of what decides which code comes out of the
# same input, and what it means. A module printed by another version of these files does not match and is not run.
# Included by every CMakeLists that compiles print_cpp.cpp.

function(reck2_revision source definition)
    set(contents)
    foreach(file IN LISTS ARGN)
        cmake_path(SET file NORMALIZE ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../${file})
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${file})
        file(READ ${file} text)
        string(REPLACE "\r" "" text "${text}")  # one hash for a checkout with either line end
        string(APPEND contents "${text}")
    endforeach()
    string(SHA256 hash "${contents}")
    string(SUBSTRING ${hash} 0 8 hash)
    set_source_files_properties(${CMAKE_CURRENT_FUNCTION_LIST_DIR}/${source} PROPERTIES
        COMPILE_DEFINITIONS ${definition}=0x${hash}u)
endfunction()

reck2_revision(print_cpp.cpp RECK2_PRINTER_REVISION
    src/lean/print_cpp.cpp src/lean/layout.cpp src/lean/site_text.cpp src/lean/steps.cpp src/lean/steps.hpp src/lean/body.cpp src/lean/compile.cpp src/lean/block_table.cpp
    include/reck2/lean/print_cpp.hpp include/reck2/lean/source.hpp include/reck2/lean/body.hpp include/reck2/lean/code.hpp
    include/reck2/lean/block_table.hpp include/reck2/lean/kernel_call.hpp
    include/reck2/lean/native.hpp include/reck2/lean/native_steps.hpp
    include/reck2/blocks/site_view.hpp include/reck2/blocks/site_view.inc)

# Indexed scripts carry the compact revision plus a revision of their own lowering.
reck2_revision(regions.cpp RECK2_REGION_REVISION
    src/lean/regions.cpp include/reck2/lean/region_steps.hpp)

reck2_revision(stencil_source.cpp RECK2_INDEXED_REVISION
    include/reck2/lean/indexed_stencils.hpp include/reck2/lean/region_steps.hpp)
