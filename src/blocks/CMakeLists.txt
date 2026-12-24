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

# The engine's library of a building-block module, from the name of the module's directory.
function(reck2_module_library var module)
    if(module STREQUAL "Materials-Textures")
        set(module Materials)
    endif()
    set(${var} ${module}Static PARENT_SCOPE)
endfunction()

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
        reck2_module_library(library ${module})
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

# The text of the operation functions the operation table names (OperationRow, lean/block_table.hpp), one file each:
# <out>/<function>.inc, the function as it stands in the engine's one file of all operations, after the helpers and the
# file-scope variables of that file which it uses. Both are the site's own copies.
function(reck2_operation_sources source out)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${source})
    file(READ ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../lean/block_table.cpp table)
    string(REGEX MATCHALL "\"CK[A-Za-z0-9]+\"" names "${table}")
    # A list element ends at a semicolon and holds brackets together: none of them while the text is taken apart.
    file(READ ${source} text)
    string(ASCII 1 semicolon)
    string(ASCII 2 open)
    string(ASCII 3 close)
    string(REPLACE "\r" "" text "${text}")
    string(REPLACE ";" "${semicolon}" text "${text}")
    string(REPLACE "[" "${open}" text "${text}")
    string(REPLACE "]" "${close}" text "${text}")
    string(FIND "${text}" "\nvoid CK" at)
    string(SUBSTRING "${text}" 0 ${at} head)
    string(REGEX MATCHALL "\n[A-Za-z0-9_]+ [*]?[a-z0-9_]+${semicolon}" variables "${head}")
    set(helpers)  # the last one first: a helper uses only those before it
    string(FIND "${head}" "\nstatic " at)
    while(at GREATER -1)
        string(SUBSTRING "${head}" ${at} -1 head)
        string(FIND "${head}" "\n}\n" end)
        math(EXPR end "${end} + 2")
        string(SUBSTRING "${head}" 0 ${end} helper)
        list(PREPEND helpers "${helper}")
        string(SUBSTRING "${head}" ${end} -1 head)
        string(FIND "${head}" "\nstatic " at)
    endwhile()
    foreach(quoted IN LISTS names)
        string(REPLACE "\"" "" name ${quoted})
        string(FIND "${text}" "\nvoid ${name}(" at)
        if(at EQUAL -1)
            message(FATAL_ERROR "the block table names the operation ${name}, which ${source} does not have")
        endif()
        string(SUBSTRING "${text}" ${at} -1 function)
        string(FIND "${function}" "\n}\n" end)
        math(EXPR end "${end} + 2")
        string(SUBSTRING "${function}" 1 ${end} function)
        set(code "\nstatic ${function}")
        foreach(helper IN LISTS helpers)
            string(REGEX MATCH "([A-Za-z0-9_]+)[(]" called "${helper}")
            string(FIND "${code}" "${CMAKE_MATCH_1}(" at)
            if(at GREATER -1)
                string(PREPEND code "${helper}")
            endif()
        endforeach()
        set(used)
        foreach(variable IN LISTS variables)
            string(REGEX MATCH "([a-z0-9_]+)${semicolon}" last "${variable}")
            if(code MATCHES "[^A-Za-z0-9_]${CMAKE_MATCH_1}[^A-Za-z0-9_]")
                string(STRIP "${variable}" variable)
                string(APPEND used "static ${variable}\n")
            endif()
        endforeach()
        set(code "// Generated: ${name} of the engine's operations.\n${used}#define static static RECK2_INLINE\n${code}\n#undef static\n")
        string(REPLACE "${semicolon}" ";" code "${code}")
        string(REPLACE "${open}" "[" code "${code}")
        string(REPLACE "${close}" "]" code "${code}")
        file(CONFIGURE OUTPUT ${out}/${name}.inc CONTENT "${code}" @ONLY)
    endforeach()
endfunction()

# reck2_add_native_code(TARGET LOOKUP PROLOGUE ROOT [FILE...]): compiles what the printer wrote (docs/spec/native-code.md),
# <script>.cpp each, into the object library TARGET with the function
#   const reck2::lean::native::Module* reck2::lean::native::LOOKUP(std::span<const std::uint32_t> key);
# PROLOGUE: text that goes before a file's own; empty as a rule. ROOT: the building blocks'.
function(reck2_add_native_code target lookup prologue root)
    set(folder ${CMAKE_CURRENT_BINARY_DIR}/${target})
    reck2_operation_sources(${root}/../Managers/ParameterOperations/ParameterOperationFunctions.cpp ${folder}/operations)
    set(libraries ParameterOperationsStatic)
    set(units)
    set(declared)
    set(listed)
    foreach(file IN LISTS ARGN)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${file})
        get_filename_component(name ${file} NAME_WE)
        # The headers of the blocks' sources first: inside a site their names would mean the site's classes.
        file(STRINGS ${file} sources REGEX "^#include \".*[.]cpp\"")
        list(REMOVE_DUPLICATES sources)
        set(includes)
        set(folders)
        foreach(source IN LISTS sources)
            string(REGEX REPLACE "^#include \"(.*)\"" "\\1" source ${source})
            string(REGEX REPLACE "/.*" "" module ${source})
            reck2_module_library(library ${module})
            list(APPEND libraries ${library})
            list(APPEND folders ${root}/${module})
            get_filename_component(beside ${root}/${source} DIRECTORY)
            file(STRINGS ${root}/${source} lines REGEX "^[ \t]*#[ \t]*include")
            foreach(line IN LISTS lines)
                string(REGEX MATCH "\"(.*)\"" quoted "${line}")
                if(quoted AND EXISTS ${beside}/${CMAKE_MATCH_1})
                    set(line "#include \"${beside}/${CMAKE_MATCH_1}\"")
                endif()
                list(APPEND includes ${line})
            endforeach()
        endforeach()
        list(REMOVE_DUPLICATES includes)
        list(JOIN includes "\n" includes)
        file(CONFIGURE OUTPUT ${folder}/${name}.cpp @ONLY CONTENT
"// Generated (src/blocks/CMakeLists.txt): one printed script.
#include \"CKAll.h\"
@includes@
@prologue@
#include \"reck2/blocks/site_view.hpp\"
namespace @target@ {
#include \"@file@\"
}
namespace reck2::lean::native {
extern const Module @target@_@name@;
const Module @target@_@name@ = ::@target@::script_@name@::module;
}
")
        list(REMOVE_DUPLICATES folders)
        set_source_files_properties(${folder}/${name}.cpp PROPERTIES INCLUDE_DIRECTORIES "${folders}")
        list(APPEND units ${folder}/${name}.cpp)
        string(APPEND declared "extern const Module ${target}_${name};\n")
        string(APPEND listed "&${target}_${name}, ")
    endforeach()
    list(REMOVE_DUPLICATES libraries)
    file(CONFIGURE OUTPUT ${folder}/lookup.cpp @ONLY CONTENT
"// Generated (src/blocks/CMakeLists.txt): the printed scripts of this build.
#ifdef RECK2_MODULES_DIFFER
#error \"the engine compiles these modules with different options, so one unit cannot hold sites of them all: @libraries@\"
#endif
#include <algorithm>
#include \"reck2/lean/native.hpp\"
namespace reck2::lean::native {
@declared@const Module* @lookup@(std::span<const std::uint32_t> key) {
    for (const Module* const module : {@listed@static_cast<const Module*>(nullptr)})
        if (module && std::ranges::equal(module->key, key)) {
            module->prepare();
            return module;
        }
    return nullptr;
}
}
")
    add_library(${target} OBJECT ${folder}/lookup.cpp ${units})
    target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../include ${folder} ${root})
    # A script is one unit and holds sites of several modules, so the sites are compiled as their blocks are only if the
    # modules are all compiled alike; else lookup.cpp stops the build. Two differences do not count: the x87 definitions,
    # which only sources that use them read, and the encoding of the sources (the operations are plain ASCII).
    set(first)
    foreach(library IN LISTS libraries)
        set(definitions $<TARGET_PROPERTY:${library},COMPILE_DEFINITIONS>)
        set(options $<FILTER:$<TARGET_PROPERTY:${library},COMPILE_OPTIONS>,EXCLUDE,^/utf-8$>)
        set(compared "$<FILTER:${definitions},EXCLUDE,X87> ${options}")
        if(NOT first)
            set(first "${compared}")
        endif()
        target_include_directories(${target} PRIVATE $<TARGET_PROPERTY:${library},INCLUDE_DIRECTORIES>)
        target_compile_definitions(${target} PRIVATE ${definitions} "$<$<NOT:$<STREQUAL:${first},${compared}>>:RECK2_MODULES_DIFFER>")
        target_compile_options(${target} PRIVATE ${options})
    endforeach()
    target_compile_options(${target} PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/bigobj>)
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_link_libraries(${target} PRIVATE reck2_block_link)
endfunction()
