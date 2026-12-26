# reCK2's own CK classes (sdk/ck) and what can be checked of them without an engine: sources written for CK compile
# unchanged against the CK SDK (make_sdk.cmake), and every member of the API map is there with its exact type.
# The check over everything an engine is made of needs the engine's sources and is run by hand (check/check.py).

find_package(Python3 REQUIRED COMPONENTS Interpreter)

# The outside inputs, as the CK layer found or fetched them.
foreach(input IN ITEMS RECK2_CK2_DIR RECK2_VXMATH_DIR RECK2_CK_BLOCK_SOURCES RECK2_CK_OPERATION_SOURCES
        RECK2_CK_SDK)
    get_directory_property(${input} DIRECTORY ${PROJECT_SOURCE_DIR}/src/ck DEFINITION ${input})
endforeach()

file(GLOB own CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/ck/*.h)

# Which headers a unit sees: the SDK, or the other implementation's as they are.
function(reck2_ck_folder target folder)
    add_library(${target} INTERFACE)
    target_include_directories(${target} INTERFACE
        ${folder} ${RECK2_VXMATH_DIR}/include ${PROJECT_SOURCE_DIR}/include)
    target_compile_definitions(${target} INTERFACE CK_LIB VX_LIB $<$<PLATFORM_ID:Windows>:WIN32 _WINDOWS>)
    target_compile_options(${target} INTERFACE $<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w>)
endfunction()
reck2_ck_folder(reck2_ck_sdk ${RECK2_CK_SDK})
reck2_ck_folder(reck2_ck2_as_is ${RECK2_CK2_DIR}/include)

# The files of the other implementation that stay in a program with these classes, the blocks and the operations.
# Not here: two files that need the patches of sdk/patches, three that need a library of its deps folder, and the script
# half of its snapshots, which reads the private members of its own script classes (src/classes/snapshot_scripts.cpp).
file(GLOB world ${RECK2_CK2_DIR}/src/*.cpp)
foreach(header IN LISTS own)
    get_filename_component(class ${header} NAME_WE)
    list(REMOVE_ITEM world ${RECK2_CK2_DIR}/src/${class}.cpp)
endforeach()
foreach(file IN ITEMS CKCallbackFunctions CKParameterManager CKGlobals CKStateChunk CKJpegDecoder
        CKSnapshotScripts)
    list(REMOVE_ITEM world ${RECK2_CK2_DIR}/src/${file}.cpp)
endforeach()
add_library(reck2_sdk_check OBJECT ${world} ${RECK2_CK_BLOCK_SOURCES} ${RECK2_CK_OPERATION_SOURCES})
target_link_libraries(reck2_sdk_check PRIVATE reck2_ck_sdk)

# The member check: one written unit, against both folders.
set(map ${PROJECT_SOURCE_DIR}/docs/spec/ck-api-map.tsv)
set(unit ${CMAKE_CURRENT_BINARY_DIR}/member_check.cpp)
add_custom_command(OUTPUT ${unit}
    COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/check/members.py --headers ${RECK2_CK2_DIR}/include
        --own ${CMAKE_CURRENT_SOURCE_DIR}/ck --map ${map} --unit ${unit}
    DEPENDS check/members.py ${map} ${own} VERBATIM)
foreach(folder IN ITEMS reck2_ck_sdk reck2_ck2_as_is)
    add_library(${folder}_members OBJECT ${unit})
    target_link_libraries(${folder}_members PRIVATE ${folder})
endforeach()
# One of the two writes the unit; a generator that builds targets side by side must not do it twice.
add_dependencies(reck2_ck2_as_is_members reck2_ck_sdk_members)

# And linked with the bodies of ours. What has none yet is listed in src/ck/unwritten.cpp; a member missing there too is
# an error of the link.
add_executable(reck2_members_linked $<TARGET_OBJECTS:reck2_ck_sdk_members>)
set_target_properties(reck2_members_linked PROPERTIES LINKER_LANGUAGE CXX)
target_link_libraries(reck2_members_linked PRIVATE reck2_ck)
