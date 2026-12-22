// follow.asm for GCC and Clang on x86-64: the same instructions, from follow.inc, and the same calling convention
// (declare the function __attribute__((ms_abi)): the compiler then passes rcx, rdx, r8w and leaves the 32 bytes).
.intel_syntax noprefix
.text
.p2align 4
.globl x87_follow
x87_follow:
#include "follow.inc"
#if defined(__ELF__)
.type x87_follow, @function
.size x87_follow, . - x87_follow
.section .note.GNU-stack, "", @progbits
#endif
