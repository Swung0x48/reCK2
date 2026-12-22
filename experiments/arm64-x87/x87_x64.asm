; The two formulas in x87 instructions (MASM, Win64), the operations of model.hpp in the same order.
; Leaf routines: the last argument is the control word (nearest, exceptions masked); the caller's word is put back.
; Every float comes in by FLD, never as the operand of an operation: FLD makes a signalling NaN quiet before the
; operation chooses between two NaNs, as the model does.

OPTION CASEMAP:NONE

.const
milli   DD 3A83126Fh                    ; 0.001f
two     DD 40000000h                    ; 2.0f

.code

ENTER_X87 MACRO control
    fnstcw  word ptr [rsp+8]
    mov     word ptr [rsp+16], control
    fldcw   word ptr [rsp+16]
ENDM

LEAVE_X87 MACRO
    fldcw   word ptr [rsp+8]
    ret
ENDM

STORE_AND_LOAD MACRO                    ; rounds st(0) to a float
    fstp    dword ptr [rsp+24]
    fld     dword ptr [rsp+24]
ENDM

; in: time 0, force 4, damping 16, offset 28, target 40, position 52, delta 64
x87_follow_kernel PROC                  ; rcx in, rdx out, r8w control
    ENTER_X87 r8w
    fld     dword ptr [rcx]
    fld     milli
    fmulp   st(1), st(0)                ; time * 0.001f
i = 0
REPT 3
    fld     dword ptr [rcx+4+i]
    fmul    st(0), st(1)
    fstp    dword ptr [rsp+24]          ; the force times it, a float
    fld     dword ptr [rcx+52+i]
    fld     dword ptr [rcx+28+i]
    fsubp   st(1), st(0)
    fld     dword ptr [rsp+24]
    fmulp   st(1), st(0)
    fld     dword ptr [rcx+64+i]
    fld     dword ptr [rcx+16+i]
    fmulp   st(1), st(0)
    faddp   st(1), st(0)
    fld     dword ptr [rcx+40+i]
    faddp   st(1), st(0)
    fstp    dword ptr [rdx+i]
i = i + 4
ENDM
    fstp    st(0)
    LEAVE_X87
x87_follow_kernel ENDP

x87_orbit_kernel PROC                   ; rcx in: position 0, matrix 12; rdx out, r8w control
    ENTER_X87 r8w
    fld     dword ptr [rcx+8]
    fld     dword ptr [rcx+4]
    fld     dword ptr [rcx]             ; x y z
i = 0
REPT 3
    fld     dword ptr [rcx+12+i]
    fmul    st(0), st(1)
    STORE_AND_LOAD
    fld     dword ptr [rcx+12+16+i]
    fmul    st(0), st(3)
    STORE_AND_LOAD
    faddp   st(1), st(0)
    STORE_AND_LOAD
    fld     dword ptr [rcx+12+32+i]
    fmul    st(0), st(4)
    STORE_AND_LOAD
    faddp   st(1), st(0)
    fstp    dword ptr [rdx+i]
i = i + 4
ENDM
    fstp    st(0)
    fstp    st(0)
    fstp    st(0)
    fld     dword ptr [rdx+8]
    fld     dword ptr [rdx+4]
    fld     dword ptr [rdx]              ; nx ny nz, the turned position
    fld     st(2)
    fmul    st(0), st(0)
    fld     st(2)
    fmul    st(0), st(0)
    faddp   st(1), st(0)
    fld     st(1)
    fmul    st(0), st(0)
    faddp   st(1), st(0)
    fsqrt                               ; m nx ny nz
    fld     two
    fucomip st(0), st(1)
    jp      pull                        ; unordered: not equal
    je      done
pull:
    fld1
    fdivrp  st(1), st(0)                ; 1/m nx ny nz
    fmul    st(1), st(0)
    fmul    st(2), st(0)
    fmulp   st(3), st(0)                ; hx hy hz
    STORE_AND_LOAD
    fadd    st(0), st(0)
    fstp    dword ptr [rdx]
    STORE_AND_LOAD
    fadd    st(0), st(0)
    fstp    dword ptr [rdx+4]
    fadd    st(0), st(0)
    fstp    dword ptr [rdx+8]
    LEAVE_X87
done:
    fstp    st(0)
    fstp    st(0)
    fstp    st(0)
    fstp    st(0)
    LEAVE_X87
x87_orbit_kernel ENDP

END
