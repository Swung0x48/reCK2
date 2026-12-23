# The x87 instructions a kernel may use, run by CTest:
#   cmake -DROOT=<the repository> -P x87_kernel_check.cmake
# It reads the assembly sources outside third_party and the lines the patches in hosts/ck2 add, and fails on an x87
# instruction that is not in this list. The list is what docs/measurements/x87-vendors.md found equal, bit for bit, on
# Intel, on AMD and in the software model, in every precision and rounding mode. The transcendentals are not: AMD
# answers differently, so they go through the model. Something new is measured there first, then added here.
cmake_minimum_required(VERSION 3.25)
set(allowed
    fld fild fst fstp fist fistp fxch
    fld1 fldz fldpi fldl2e fldl2t fldlg2 fldln2
    fadd faddp fiadd fsub fsubp fsubr fsubrp fisub fisubr fmul fmulp fimul fdiv fdivp fdivr fdivrp fidiv fidivr
    fsqrt fabs fchs frndint fscale fxtract fprem fprem1
    fcom fcomp fcompp ficom fucom fucomp fucompp fcomi fcomip fucomi fucomip ftst fxam
    fldcw fnstcw fnstsw)   # the last three move the control and status words: no arithmetic
# In C++ (inline assembly) only these are looked for; in an assembly source everything unknown fails.
set(refused "fsin|fcos|fsincos|fptan|fpatan|fyl2x|fyl2xp1|f2xm1|fbld|fbstp|fisttp|ficomp|fcmov[a-z]+|_?_emit")
# Raw data may be any instruction. In an assembly source: bytes and words anywhere, wider data unless it has a name
# (a MASM constant, "two DD 40000000h"); a constant for GCC is a .float or .double. In C++ a directive with a number.
set(raw "^[ \t]*([a-z0-9_.$@?]+:*[ \t]+)?(db|dw|s?byte|s?word)[ \t]")
set(raw_unnamed "^[ \t]*([a-z0-9_.$@?]+:+[ \t]*)?(d[dfqt]|[sf]?dword|s?qword|tbyte)[ \t]")
set(directive "[.](byte|[248]byte|short|hword|value|word|int|long|quad|octa|ascii|asciz|string|incbin|insn)")

set(found "")
set(seen 0)
# One statement in lower case: assembly (its first word is the instruction, after a label) or C++.
function(check line assembly where)
    set(bad "")
    string(REGEX REPLACE "[a-z0-9]+[ \t]+ptr[ \t]" "" line "${line}")   # the size of an operand
    if(" ${line} " MATCHES "[^a-z0-9_](${refused})[^a-z0-9_]")
        set(bad "${CMAKE_MATCH_1}")
    elseif(assembly AND line MATCHES "${raw}")
        set(bad "${CMAKE_MATCH_2} (raw data may be any instruction)")
    elseif(assembly AND line MATCHES "${raw_unnamed}")
        set(bad "${CMAKE_MATCH_2} (raw data may be any instruction)")
    elseif((assembly AND " ${line} " MATCHES "[ \t:]${directive}[ \t]") OR " ${line}" MATCHES "[^a-z0-9_]${directive}[ \t]+[0-9]")
        set(bad ".${CMAKE_MATCH_1} (raw data may be any instruction)")
    elseif(assembly AND line MATCHES "^[ \t]*([a-z0-9_.$@?]+:+[ \t]*)?(f[a-z0-9_]*)[ \t]*(.*)$")
        set(word "${CMAKE_MATCH_2}")
        if(word IN_LIST allowed)
            math(EXPR seen "${seen} + 1")
        elseif(NOT CMAKE_MATCH_3 MATCHES "^(:|=|(d[bdqtw]|equ|proc|endp|macro|real[0-9]+)([ \t]|$))" AND NOT word MATCHES "^forc?$")
            set(bad "${word}")
        endif()
    endif()
    if(bad)
        string(APPEND found "\n  ${where}: ${bad}")
    endif()
    set(found "${found}" PARENT_SCOPE)
    set(seen ${seen} PARENT_SCOPE)
endfunction()

# One line of a file. A semicolon starts a comment in MASM (.asm) and separates statements everywhere else.
function(check_line line file where)
    string(REGEX REPLACE "//.*" "" line "${line}")
    if(file MATCHES "[.]asm$")
        string(REGEX REPLACE "${semicolon}.*" "" line "${line}")
    endif()
    string(REGEX MATCH "[.](asm|inc|[sS])$" assembly "${file}")
    string(REPLACE "${semicolon}" ";" statements "${line}")
    foreach(statement IN LISTS statements)
        check("${statement}" "${assembly}" "${where}")
    endforeach()
    set(found "${found}" PARENT_SCOPE)
    set(seen ${seen} PARENT_SCOPE)
endfunction()

# The lines of a file as a list. Brackets, backslashes and semicolons would break a CMake list: the first two become
# spaces (with their letter for \n and \t in a string), a semicolon the character 31.
string(ASCII 31 semicolon)
function(read_lines path out)
    file(READ ${path} text)
    string(REPLACE ";" "${semicolon}" text "${text}")
    string(TOLOWER "${text}" text)
    string(REGEX REPLACE "[\\][nt]" " " text "${text}")
    string(REGEX REPLACE "[][\\\r]" " " text "${text}")
    string(REPLACE "\n" ";" text "${text}")
    set(${out} "${text}" PARENT_SCOPE)
endfunction()

# The check must see what it is for, also while no source holds an x87 instruction.
check_line("fsin" sample.asm sample)
check_line("fld1" sample.asm sample)
if(NOT found MATCHES "sample: fsin" OR NOT seen EQUAL 1)
    message(FATAL_ERROR "x87 kernel check: it does not recognise its own samples")
endif()
set(found "")
set(seen 0)

file(GLOB_RECURSE sources RELATIVE ${ROOT} ${ROOT}/hosts/*.asm ${ROOT}/src/*.asm ${ROOT}/tools/*.asm
     ${ROOT}/hosts/*.S ${ROOT}/src/*.S ${ROOT}/tools/*.S ${ROOT}/hosts/*.inc ${ROOT}/src/*.inc ${ROOT}/tools/*.inc)
foreach(source IN LISTS sources)
    read_lines(${ROOT}/${source} lines)
    foreach(line IN LISTS lines)
        check_line("${line}" ${source} ${source})
    endforeach()
endforeach()

file(GLOB patches RELATIVE ${ROOT} ${ROOT}/hosts/ck2/*.diff)
foreach(patch IN LISTS patches)
    read_lines(${ROOT}/${patch} lines)
    set(file "")
    foreach(line IN LISTS lines)
        if(line MATCHES "^[+][+][+] (b/)?([^ \t]*)")
            set(file "${CMAKE_MATCH_2}")
        elseif(line MATCHES "^[+](.*)$")
            check_line("${CMAKE_MATCH_1}" "${file}" "${patch}, ${file}")
        endif()
    endforeach()
endforeach()

if(found)
    message(FATAL_ERROR "x87 kernel check: not on the list of instructions measured equal on Intel and AMD:${found}")
endif()
message(STATUS "x87 kernel check: ${seen} x87 instructions, all on the list")
