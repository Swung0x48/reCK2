# The CK SDK: one folder with the headers a program built on reCK2 is compiled against. Those of the other CK2
# implementation, copied from its checkout, with the classes that are reCK2's own (sdk/ck) in place of its.
# A copy, because its headers include each other with quotes: the compiler looks beside the including file first, so no
# order of include folders could put ours in front. They also need reCK2's own include folder.
#
# In a project: include() this and call reck2_make_sdk. By itself:
#   cmake -DCK2_INCLUDE=<checkout of CK2>/include -DSDK=<folder> -P make_sdk.cmake

cmake_minimum_required(VERSION 3.25)

function(reck2_make_sdk ck2_include sdk)
    file(GLOB theirs RELATIVE ${ck2_include} ${ck2_include}/*.h)
    file(GLOB ours RELATIVE ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ck ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ck/*.h)
    file(MAKE_DIRECTORY ${sdk})
    foreach(header IN LISTS ours)
        if(NOT header IN_LIST theirs)
            message(FATAL_ERROR "${ck2_include} has no ${header}, which sdk/ck replaces")
        endif()
        file(COPY_FILE ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ck/${header} ${sdk}/${header} ONLY_IF_DIFFERENT)
    endforeach()
    list(REMOVE_ITEM theirs ${ours})
    foreach(header IN LISTS theirs)
        file(COPY_FILE ${ck2_include}/${header} ${sdk}/${header} ONLY_IF_DIFFERENT)
    endforeach()
endfunction()

if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
    reck2_make_sdk(${CK2_INCLUDE} ${SDK})
endif()
