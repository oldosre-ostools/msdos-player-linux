; CPU workload, for timing the cores and for training profile-guided
; builds (tools/pgo-build.sh). A mix like that of a game's inner loops:
; ALU and memory operands in 16 and 32 bits, addressing modes, string
; instructions, multiply and divide, shifts, calls, conditional branches.
; BENCH [n] runs n rounds (default 20, about 400 million instructions).
cpu 386
org 100h
	mov cx, 20		; rounds from the command line, if given
	mov si, 81h
	xor ax, ax
.arg:	lodsb
	cmp al, ' '
	je .arg
	cmp al, '0'
	jb .go
	cmp al, '9'
	ja .go
	xor cx, cx
.dig:	sub al, '0'
	imul cx, cx, 10
	xor ah, ah
	add cx, ax
	lodsb
	cmp al, '0'
	jb .go
	cmp al, '9'
	jbe .dig
.go:	jcxz .done
.round:	push cx
	call alu32
	call alu16
	call memory
	call strings
	call muldiv
	call calls
	pop cx
	loop .round
.done:	mov ah, 9
	mov dx, m_done
	int 21h
	mov eax, [sum]		; exit code from the results, so nothing is idle work
	and al, 1
	mov ah, 4Ch
	int 21h

; 32-bit register arithmetic and flags
alu32:	mov ecx, 2000000
	mov eax, 12345678h
	mov ebx, 9ABCDEF0h
	xor edx, edx
.l:	add eax, ebx
	adc edx, 0
	rol ebx, 3
	xor eax, ecx
	sub ebx, eax
	shr eax, 1
	or edx, eax
	and edx, 7FFFFFFFh
	dec ecx
	jnz .l
	add [sum], edx
	ret

; 16-bit register arithmetic, byte registers, conditional branches
alu16:	mov cx, 30000
	mov dx, 50
.outer:	push cx
	mov cx, 40
	mov ax, 1234h
	mov bx, 5678h
.l:	add ax, bx
	xchg al, ah
	cmp ax, 8000h
	jb .lo
	sub ax, 3333h
	jmp .nx
.lo:	add bl, al
	inc bh
.nx:	test ax, 1
	jz .ev
	neg bx
.ev:	loop .l
	pop cx
	add [sum], ax
	loop .outer
	ret

; memory operands: tables, [base+index*scale+disp], read-modify-write
memory:	mov ecx, 1500000
	xor esi, esi
	mov edi, table
.l:	mov eax, [edi+esi*4]
	add eax, [edi+esi*4+64]
	mov [edi+esi*4+128], eax
	inc dword [edi+esi*4+192]
	movzx ebx, byte [edi+esi]
	add [counts+bx], bl
	inc esi
	and esi, 15
	dec ecx
	jnz .l
	mov eax, [table+128]
	add [sum], eax
	ret

; string instructions, as in screen and buffer copies
strings:
	push es
	push ds
	pop es
	mov dx, 2000
.l:	mov si, table
	mov di, buffer
	mov cx, 256
	cld
	rep movsd		; 1 KB copy
	mov di, buffer
	mov al, dl
	mov cx, 1024
	rep stosb		; 1 KB fill
	mov si, buffer
	mov cx, 256
	xor ebx, ebx
.s:	lodsd
	add ebx, eax
	loop .s
	add [sum], ebx
	dec dx
	jnz .l
	pop es
	ret

; multiply, divide, shifts by CL, sign and zero extension
muldiv:	mov ecx, 400000
	mov ebx, 7
.l:	mov eax, ecx
	imul eax, eax, 31
	xor edx, edx
	div ebx
	movsx esi, dx
	shl eax, cl
	sar eax, 2
	add esi, eax
	mov ax, si
	mul bx
	cwd
	add [sum], esi
	dec ecx
	jnz .l
	ret

; near calls and returns, push and pop, as in compiled code
calls:	mov ecx, 600000
.l:	push ecx
	mov eax, ecx
	call .f
	pop ecx
	add [sum], eax
	dec ecx
	jnz .l
	ret
.f:	push ebp
	mov ebp, esp
	push ebx
	lea ebx, [eax*2+eax]
	xor eax, ebx
	pop ebx
	pop ebp
	ret

m_done	db 'bench done', 13, 10, '$'
align 4
sum	dd 0
table	times 64 dd 0
counts	times 256 db 0
buffer	times 1024 db 0
