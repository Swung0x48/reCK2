# The inline check (n1-handles.md H5, the field rule), run by CTest:
#   cmake -DLISTER=<symbol lister and its options> -DOBJECTS=<objects> -P inline_check.cmake
# both lists joined with "|". The objects are the blocks of this round compiled
# without inlining (src/ck/CMakeLists.txt, reck2_ck_inline_check), so every
# inline member a block uses is a symbol of its object. The check fails when
# one of them is an inline member of the Ballanced headers that writes
# m_ObjectFlags or reads a state bit out of it: a handle never holds the state
# bits (they are in the store), so such a member would read or write the
# wrong word.

# The members, as the symbol listers print them demangled (dumpbin /symbols,
# nm -C): the five inline writers of m_ObjectFlags, the inline readers of a
# state bit (the IO active bit, the link activated bit, the parameter
# disabled bit, or the whole word), and the inline readers of a bit a world
# handle does not keep (graph-bytecode.md 8.6: it keeps the display bits only,
# which IsVisible and IsHierarchicallyHide read; CK3dEntity, CKRenderObject
# and CKBeObject have no inline member reading a field).
set(forbidden
    "CKBehaviorIO::Activate("
    "CKBehaviorIO::SetType("
    "CKBehaviorLink::SetFlags("
    "CKObject::ModifyObjectFlags("
    "CKParameterIn::Enable("
    "CKBehaviorIO::IsActive("
    "CKBehaviorLink::GetFlags("
    "CKParameterIn::IsEnabled("
    "CKObject::GetObjectFlags("
    "CKObject::IsDynamic("
    "CKObject::IsToBeDeleted("
    "CKObject::IsUpToDate("
    "CKObject::IsPrivate("
    "CKObject::IsNotToBeSaved("
    "CKObject::IsInterfaceObj("
)
# An inline member some block of the round does use: if it is missing, the
# objects were inlined after all or the lister printed nothing useful.
set(witness "CKParameterIn::GetRealSource(")

string(REPLACE "|" ";" lister "${LISTER}")
string(REPLACE "|" ";" objects "${OBJECTS}")
set(listing "")
foreach(object IN LISTS objects)
    execute_process(COMMAND ${lister} ${object} OUTPUT_VARIABLE out RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "inline check: cannot list the symbols of ${object}")
    endif()
    string(APPEND listing "${out}")
endforeach()

string(FIND "${listing}" "${witness}" at)
if(at EQUAL -1)
    message(FATAL_ERROR "inline check: ${witness} not found; the objects tell nothing")
endif()
set(found "")
foreach(name IN LISTS forbidden)
    string(FIND "${listing}" "${name}" at)
    if(NOT at EQUAL -1)
        list(APPEND found "${name}")
    endif()
endforeach()
list(LENGTH objects count)
if(found)
    message(FATAL_ERROR "inline check: the blocks use ${found}")
endif()
message(STATUS "inline check: ${count} objects, none of the forbidden inline members")
