# The block kernels (docs/spec/block-table.md section 2): the building blocks'
# own sources, compiled a second time against the views (view.hpp).
#
# Included by a build that has the engine's targets: CK2Static and one
# <module>Static per building-block module (tools/block-check, and the player
# with patches ck2/0114 and tas-studio/0011).

add_library(reck2_block_link STATIC ${CMAKE_CURRENT_LIST_DIR}/link.cpp ${CMAKE_CURRENT_LIST_DIR}/kernel.cpp
    ${CMAKE_CURRENT_LIST_DIR}/call.cpp ${CMAKE_CURRENT_LIST_DIR}/links.cpp ${CMAKE_CURRENT_LIST_DIR}/../lean/block_table.cpp)
target_include_directories(reck2_block_link PUBLIC ${CMAKE_CURRENT_LIST_DIR}/../../include)
target_link_libraries(reck2_block_link PUBLIC CK2Static VxMathStatic)

# reck2_add_block_kernels(ROOT SOURCES_FILE [IN_TABLE]): the sources, one
# "<module directory>/<path>" a line, below the building blocks' root ("A + B": see below); IN_TABLE: only those the
# block table names as a kernel. Makes the target reck2_block_kernels, whose one function is
#   void reck2_all_kernels(std::vector<reck2::blocks::Kernel>&);
function(reck2_add_block_kernels root sources_file)
    file(READ ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../lean/block_table.cpp table)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${sources_file})
    file(STRINGS ${sources_file} sources REGEX "^[^#]")
    set(modules)
    foreach(SOURCE IN LISTS sources)
        # "A - H": H defines A's own objects and stays in A's namespace.
        set(own_header)
        if(SOURCE MATCHES "^(.+) - (.+)$")
            set(SOURCE ${CMAKE_MATCH_1})
            set(own_header ${CMAKE_MATCH_2})
        endif()
        string(REGEX REPLACE "/.*" "" module ${SOURCE})
        string(MAKE_C_IDENTIFIER ${SOURCE} UNIT)
        # "A + B": the function of B's block is in A; both make one unit.
        string(REPLACE " + " ";" files ${SOURCE})
        if(ARGN STREQUAL "IN_TABLE")
            set(named FALSE)
            foreach(file IN LISTS files)
                string(FIND "${table}" "\"${file}\"" at)
                if(at GREATER -1)
                    set(named TRUE)
                endif()
            endforeach()
            if(NOT named)
                continue()
            endif()
        endif()
        set(INCLUDES)
        set(BODY)
        set(OWN)
        set(VIEWS)
        if(module STREQUAL "physics_RT")
            set(VIEWS "#include \"reck2/blocks/view_physics.hpp\"")
        endif()
        set(TAKE)
        foreach(file IN LISTS files)
            # The headers first, by their own names: the views replace names
            # only in the source itself.
            file(STRINGS ${root}/${file} includes REGEX "^[ \t]*#[ \t]*include")
            list(APPEND INCLUDES ${includes})
            file(READ ${root}/${file} text)
            if(NOT BODY)
                set(BODY "#include \"${root}/${file}\"\n")
            else()
                # B's headers are in already, and some of them have no guard.
                string(REGEX REPLACE "\n([ \t]*#[ \t]*include)" "\n// \\1" text "${text}")
                set(copy ${CMAKE_CURRENT_BINARY_DIR}/block_kernels/${UNIT}.inc)
                file(CONFIGURE OUTPUT ${copy} CONTENT "${text}" @ONLY)
                string(APPEND BODY "#include \"${copy}\"\n")
            endif()
            string(REGEX MATCHALL "CKObjectDeclaration[ \t\r\n]*[*][ \t\r\n]*[A-Za-z0-9_]+[(][)][ \t\r\n]*{" makers "${text}")
            # The functions the source installs, the engine's own beside them.
            string(REGEX MATCHALL "SetFunction[(][^()]+[)]" installed "${text}")
            # SetFunction(Name), or a choice of two: the names in it.
            string(REGEX REPLACE "SetFunction[(]([^()?]*[?])?([^()]*)[)]" "\\2" installed "${installed}")
            string(REGEX REPLACE "[ \t]*:[ \t]*" ";" installed "${installed}")
            string(REPLACE " " "" installed "${installed}")
            list(REMOVE_DUPLICATES installed)
            set(PAIRS)
            foreach(name IN LISTS installed)
                if(NOT text MATCHES "static int ${name}[(]")
                    string(APPEND OWN "int ${name}(const CKBehaviorContext&);\n")
                    string(APPEND PAIRS "{\"${name}\", &::${name}, &reck2::blocks::view::unit_${UNIT}::${name}}, ")
                endif()
            endforeach()
            foreach(maker IN LISTS makers)
                string(REGEX REPLACE ".*[* \t\r\n]([A-Za-z0-9_]+)[(][)].*" "\\1" maker "${maker}")
                string(APPEND TAKE "    reck2::blocks::take_kernels(out, reck2::blocks::view::unit_${UNIT}::${maker}(), \"${file}\", {${PAIRS}});\n")
            endforeach()
        endforeach()
        list(REMOVE_DUPLICATES INCLUDES)
        if(own_header)
            list(FILTER INCLUDES EXCLUDE REGEX "\"${own_header}\"")
        endif()
        list(JOIN INCLUDES "\n" INCLUDES)
        list(GET files 0 first)
        if(NOT TAKE)
            message(FATAL_ERROR "no block declaration found in ${SOURCE}")
        endif()
        set(unit ${CMAKE_CURRENT_BINARY_DIR}/block_kernels/${UNIT}.cpp)
        configure_file(${CMAKE_CURRENT_FUNCTION_LIST_DIR}/kernel_unit.cpp.in ${unit} @ONLY)
        get_filename_component(own_dir ${root}/${first} DIRECTORY)
        set_source_files_properties(${unit} PROPERTIES INCLUDE_DIRECTORIES ${own_dir})
        list(APPEND modules ${module})
        list(APPEND units_${module} ${unit})
        string(APPEND DECLARE "void reck2_kernels_${UNIT}(std::vector<reck2::blocks::Kernel>&);\n")
        string(APPEND CALL "    reck2_kernels_${UNIT}(out);\n")
    endforeach()
    file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/block_kernels/all.cpp @ONLY CONTENT
"#include \"reck2/blocks/view.hpp\"\n@DECLARE@void reck2_all_kernels(std::vector<reck2::blocks::Kernel>& out) {\n@CALL@}\n")
    add_library(reck2_block_kernels STATIC ${CMAKE_CURRENT_BINARY_DIR}/block_kernels/all.cpp)
    target_link_libraries(reck2_block_kernels PUBLIC reck2_block_link)

    # Each module's units with its own library's options, so that a kernel
    # computes as the block does.
    list(REMOVE_DUPLICATES modules)
    foreach(module IN LISTS modules)
        set(library ${module}Static)
        if(module STREQUAL "Materials-Textures")
            set(library MaterialsStatic)
        endif()
        string(MAKE_C_IDENTIFIER ${module} id)
        add_library(reck2_kernels_${id} OBJECT ${units_${module}})
        target_include_directories(reck2_kernels_${id} PRIVATE
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR} ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../include
            $<TARGET_PROPERTY:${library},INCLUDE_DIRECTORIES>)
        target_compile_definitions(reck2_kernels_${id} PRIVATE $<TARGET_PROPERTY:${library},COMPILE_DEFINITIONS>)
        target_compile_options(reck2_kernels_${id} PRIVATE $<TARGET_PROPERTY:${library},COMPILE_OPTIONS>)
        target_link_libraries(reck2_kernels_${id} PRIVATE $<TARGET_PROPERTY:${library},LINK_LIBRARIES>)
        target_sources(reck2_block_kernels PRIVATE $<TARGET_OBJECTS:reck2_kernels_${id}>)
    endforeach()
endfunction()
