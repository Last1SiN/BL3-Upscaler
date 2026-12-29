; The pinned join precedes LEA RCX,[RBP-50h] / CALL. The caller has
; already aligned RSP and reserved the x64 home area. R14 is the View,
; RDI its matrices and RSI its persistent state. Preserve all nonvolatiles
; via the normal Win64 C ABI and replay both displaced instructions.
EXTERN Bl3ApplyProjection:PROC
EXTERN Bl3ProjectionOriginal:QWORD
.code
Bl3ProjectionJoin PROC
    mov rcx,r14
    mov rdx,rdi
    mov r8,rsi
    call Bl3ApplyProjection
    jmp QWORD PTR [Bl3ProjectionOriginal]
Bl3ProjectionJoin ENDP
END
