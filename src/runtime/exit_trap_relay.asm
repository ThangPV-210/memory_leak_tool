; The patched NtTerminateProcess jumps here; only tail jumps, so the stack stays the caller's.
extern mlt_terminate_body : qword
extern mlt_on_process_end : proc

.code
mlt_terminate_relay proc
    cmp rcx, -1
    je mlt_on_process_end
    jmp mlt_terminate_process
mlt_terminate_relay endp

mlt_terminate_process proc
    mov r10, rcx
    jmp mlt_terminate_body
mlt_terminate_process endp
end
