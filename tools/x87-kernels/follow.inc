    fnstcw  word ptr [rsp+8]
    mov     word ptr [rsp+16], r8w
    fldcw   word ptr [rsp+16]
    fld     dword ptr [rcx]
    fmul    dword ptr [rcx+4]

    fld     st(0)
    fmul    dword ptr [rcx+8]
    fstp    dword ptr [rsp+24]
    fld     dword ptr [rcx+56]
    fsub    dword ptr [rcx+32]
    fmul    dword ptr [rsp+24]
    fld     dword ptr [rcx+68]
    fmul    dword ptr [rcx+20]
    faddp   st(1), st(0)
    fadd    dword ptr [rcx+44]
    fstp    dword ptr [rdx]

    fld     st(0)
    fmul    dword ptr [rcx+12]
    fstp    dword ptr [rsp+24]
    fld     dword ptr [rcx+60]
    fsub    dword ptr [rcx+36]
    fmul    dword ptr [rsp+24]
    fld     dword ptr [rcx+72]
    fmul    dword ptr [rcx+24]
    faddp   st(1), st(0)
    fadd    dword ptr [rcx+48]
    fstp    dword ptr [rdx+4]

    fld     st(0)
    fmul    dword ptr [rcx+16]
    fstp    dword ptr [rsp+24]
    fld     dword ptr [rcx+64]
    fsub    dword ptr [rcx+40]
    fmul    dword ptr [rsp+24]
    fld     dword ptr [rcx+76]
    fmul    dword ptr [rcx+28]
    faddp   st(1), st(0)
    fadd    dword ptr [rcx+52]
    fstp    dword ptr [rdx+8]

    fstp    st(0)
    fldcw   word ptr [rsp+8]
    ret
