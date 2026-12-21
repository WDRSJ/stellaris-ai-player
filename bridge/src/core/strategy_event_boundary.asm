; Win64, Stellaris 4.6.2. Enter via a jump in the existing chooser frame.
; RSP is 16-byte aligned with 30h bytes of outgoing arguments reserved even
; after both dynamic arrays. The original comparison replaces the flags.
; RCX is the only volatile input still live (controller, before +32Ch).
EXTERN P04InspectChoice:PROC
EXTERN P04OriginalChoice:QWORD
EXTERN P04CleanupChoice:QWORD
PUBLIC P04ChoiceBoundary
.code
P04ChoiceBoundary PROC
    mov [rsp+20h], rcx
    mov rcx, rsi
    mov rdx, r12
    mov r8, r13
    mov r9, rbp
    call P04InspectChoice
    mov rcx, [rsp+20h]
    test al, al
    jnz deferred
    jmp QWORD PTR [P04OriginalChoice]
deferred:
    jmp QWORD PTR [P04CleanupChoice]
P04ChoiceBoundary ENDP

; Event definition in RSI, handle in R15, owner at [RBP+10h]. The native
; fast chooser has not allocated either of its dynamic arrays yet. Its
; first instruction reloads RAX and TEST overwrites the incoming flags.
EXTERN SPKeepPrimary:PROC
EXTERN SPFastChoice:QWORD
EXTERN SPOpenPrimary:QWORD
PUBLIC SPChoiceBoundary
SPChoiceBoundary PROC
    test r13b, r13b
    jnz nativeFast
    test r12b, r12b
    jnz nativeFast
    test r14b, r14b
    jz nativeFast
    cmp byte ptr [rbp], 0
    jne nativeFast
    cmp byte ptr [rbp+1], 0
    jne nativeFast
    cmp byte ptr [rbp+2], 0
    jne nativeFast
    cmp byte ptr [rbp+1B8h], 0
    jne nativeFast
    mov rcx, [rbp+10h]
    mov rdx, rsi
    mov r8, rbx
    mov r9, r15
    call SPKeepPrimary
    test al, al
    jz nativeFast
    mov r14, [rbp+10h]
    movzx ecx, byte ptr [rbp+1B8h]
    jmp QWORD PTR [SPOpenPrimary]
nativeFast:
    jmp QWORD PTR [SPFastChoice]
SPChoiceBoundary ENDP
END
