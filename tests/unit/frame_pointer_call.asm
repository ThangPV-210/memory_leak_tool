; int call_with_frame_pointer(size_t size, int (*callback)(void*), void* context)
; Lowers the stack by size (a multiple of 16) behind a frame pointer, then calls back.
.code
call_with_frame_pointer PROC FRAME
    push rbp
    .pushreg rbp
    mov rbp, rsp
    .setframe rbp, 0
    .endprolog
    sub rsp, rcx
    sub rsp, 32
    mov rcx, r8
    call rdx
    lea rsp, [rbp]
    pop rbp
    ret
call_with_frame_pointer ENDP
END
