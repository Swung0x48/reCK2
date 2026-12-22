# reck2_bochs_fpu: the x87 transcendental instructions, a shared library built
# from Bochs files under their own licences (README.md, UPSTREAM). reCK2
# calls it only through glue/reck2_x87_trans.h.

# The Bochs files, byte for byte as upstream: no reCK2 warning flags, warnings
# off, never an error.
file(GLOB_RECURSE reck2_bochs_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/bochs/*.cc)
list(FILTER reck2_bochs_sources EXCLUDE REGEX "/extF80_scale\\.cc$")  # fscale is libx87's
add_library(reck2_bochs_upstream OBJECT ${reck2_bochs_sources})
target_include_directories(reck2_bochs_upstream SYSTEM PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/glue/bochs-config
    ${CMAKE_CURRENT_SOURCE_DIR}/bochs/cpu
    ${CMAKE_CURRENT_SOURCE_DIR}/bochs/cpu/fpu
    ${CMAKE_CURRENT_SOURCE_DIR}/bochs/cpu/softfloat3e/include)
set_target_properties(reck2_bochs_upstream PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    COMPILE_WARNING_AS_ERROR OFF)
target_compile_options(reck2_bochs_upstream PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w>)

# Bochs builds its SoftFloat 3e directory with these options (its Makefile.in).
set(reck2_softfloat3e_sources ${reck2_bochs_sources})
list(FILTER reck2_softfloat3e_sources INCLUDE REGEX "/softfloat3e/")
set_source_files_properties(${reck2_softfloat3e_sources} PROPERTIES COMPILE_DEFINITIONS
    "SOFTFLOAT_FAST_INT64;INLINE_LEVEL=5;SOFTFLOAT_FAST_DIV32TO16;SOFTFLOAT_FAST_DIV64TO32")

# The library: reCK2's glue (strict warnings, as the rest of reCK2) and the
# Bochs objects; only the functions of the C header are exported.
add_library(reck2_bochs_fpu SHARED glue/x87_trans.cc)
target_include_directories(reck2_bochs_fpu PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/glue)
target_link_libraries(reck2_bochs_fpu PRIVATE reck2_bochs_upstream reck2_warnings)
target_compile_definitions(reck2_bochs_fpu PRIVATE RECK2_BOCHS_FPU_BUILD)
set_target_properties(reck2_bochs_fpu PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(reck2_bochs_fpu PRIVATE -Wl,--no-undefined)
endif()
