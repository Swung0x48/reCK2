# reCK2's script classes in the place of CK2's own, in a build that has CK2's sources as the target CK2Static.
# RECK2_ROOT: this repository.

include(${CMAKE_CURRENT_LIST_DIR}/make_sdk.cmake)
set(RECK2_ROOT ${CMAKE_CURRENT_LIST_DIR}/..)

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
    list(FILTER sources EXCLUDE REGEX "(^|/)(${classes}|CKSnapshotScripts)\\.cpp$")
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
