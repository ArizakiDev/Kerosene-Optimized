; Source of kStub in src\pads.cpp. The immediate is replaced with StubData.
.code
capture_stub PROC
    push rsi
    push rbx
    sub rsp, 28h
    mov rsi, rdx
    mov r10, 1122334455667788h
    call QWORD PTR [r10]
    mov ebx, eax
    test bl, bl
    jz done
    test rsi, rsi
    jz done
    mov r10, 1122334455667788h
    mov r11, QWORD PTR [r10+58h]
    test r11, r11
    jz timer
    mov r11d, DWORD PTR [r11]
    test r11b, 1
    jz timer
    xor r11d, r11d
    mov QWORD PTR [rsi], r11
    mov QWORD PTR [rsi+8], r11
    mov QWORD PTR [rsi+10h], r11
    mov DWORD PTR [rsi+18h], r11d
    jmp done
timer:
    mov r10, 1122334455667788h
    call QWORD PTR [r10+10h]
    mov r10, 1122334455667788h
    cmp rax, QWORD PTR [r10+8]
    jae guard
    mov r11d, DWORD PTR [r10+18h]
    and DWORD PTR [rsi], r11d
guard:
    cmp rax, QWORD PTR [r10+50h]
    jae inject
    mov r11d, DWORD PTR [r10+40h]
    and DWORD PTR [rsi], r11d
    cmp rax, QWORD PTR [r10+48h]
    jae inject
    mov r11, QWORD PTR [r10+58h]
    test r11, r11
    jz apply_guard
    mov r11d, DWORD PTR [r11]
    cmp r11d, DWORD PTR [r10+60h]
    jne inject
apply_guard:
    mov r11d, DWORD PTR [r10+44h]
    or DWORD PTR [rsi], r11d
inject:
    cmp rax, QWORD PTR [r10+20h]
    jae zero
    mov r11, QWORD PTR [r10+58h]
    test r11, r11
    jz apply_inject
    mov r11d, DWORD PTR [r11]
    cmp r11d, DWORD PTR [r10+64h]
    jne zero
apply_inject:
    movss xmm0, DWORD PTR [rsi+4]
    maxss xmm0, DWORD PTR [r10+28h]
    movss DWORD PTR [rsi+4], xmm0
    movss xmm0, DWORD PTR [rsi+8]
    maxss xmm0, DWORD PTR [r10+2ch]
    movss DWORD PTR [rsi+8], xmm0
zero:
    cmp rax, QWORD PTR [r10+30h]
    jae zero_r
    xor r11d, r11d
    mov QWORD PTR [rsi+4], r11
    mov QWORD PTR [rsi+0ch], r11
zero_r:
    cmp rax, QWORD PTR [r10+38h]
    jae done
    xor r11d, r11d
    mov QWORD PTR [rsi+14h], r11
done:
    mov eax, ebx
    add rsp, 28h
    pop rbx
    pop rsi
    ret
capture_stub ENDP
END
