; void x87_follow(const float in[20], float out[3], unsigned short control)    Win64: rcx, rdx, r8w
; The arithmetic of TT Set Dynamic Position on the x87 unit, its operations in their order.
; in: 0 dt, 1 0.001f, 2..4 force, 5..7 damping, 8..10 offset, 11..13 target, 14..16 object - target, 17..19 delta
; control: 037Fh = 64 bits, 027Fh = 53 bits, 007Fh = 24 bits; nearest, exceptions masked. The caller's word is put back.
; follow.inc holds the instructions, for this file (MASM) and follow.S (GCC, Clang); it has no comments because the
; two assemblers do not share a comment sign. It uses only the caller's 32 bytes above the return address.
_TEXT SEGMENT
x87_follow PROC
INCLUDE follow.inc
x87_follow ENDP
_TEXT ENDS
END
