; The patched NtTerminateProcess jumps here; only tail jumps, so the stack stays the caller's.
extern mlt_terminate_body : qword
extern mlt_on_orphaned_lock : proc

.code
mlt_terminate_relay proc
    cmp edx, 0C000004Bh
    jne mlt_terminate_process
    cmp rcx, -1
    je mlt_on_orphaned_lock
    jmp mlt_terminate_process
mlt_terminate_relay endp

mlt_terminate_process proc
    mov r10, rcx
    jmp mlt_terminate_body
mlt_terminate_process endp
end
