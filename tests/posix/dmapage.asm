; DMA page registers (80h-8Fh) must not touch anything else: writing
; them once fell through to port 92h and switched the A20 gate off, so
; protected-mode programs running above 1 MB (FastDoom's Sound Blaster
; set-up) crashed. Enables A20, writes every page register with 0, then
; prints "A20 on" or "A20 off", and the page values read back.
cpu 386
org 100h
	in al, 92h
	or al, 2
	out 92h, al
	mov si, ports
.w:	lodsb
	or al, al
	jz .chk
	movzx dx, al
	xor al, al
	out dx, al
	jmp .w
.chk:	in al, 92h
	mov dx, on
	test al, 2
	jnz .p
	mov dx, off
.p:	mov ah, 9
	int 21h
	mov al, 5ah		; a page value reads back from its own register
	out 83h, al
	in al, 83h
	mov dx, rb_bad
	cmp al, 5ah
	jne .q
	in al, 87h		; and does not land in another channel's
	mov dx, rb_bad
	cmp al, 0
	jne .q
	mov dx, rb_ok
.q:	mov ah, 9
	int 21h
	mov ax, 4c00h
	int 21h
ports	db 81h, 82h, 83h, 87h, 89h, 8ah, 8bh, 8fh, 0
on	db 'A20 on$'
off	db 'A20 off$'
rb_ok	db ', pages ok', 13, 10, '$'
rb_bad	db ', pages wrong', 13, 10, '$'
