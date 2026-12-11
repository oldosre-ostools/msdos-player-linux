; PC speaker bit-banged through port 61h bit 1 from an 8 kHz timer: 500 Hz
; 500 Hz square wave (8 samples high, 8 low) for ~0.5 s
cpu 286
org 100h
	mov dx, 226h		; reset the DSP
	mov al, 1
	out dx, al
	mov cx, 100
.rd:	in al, dx
	loop .rd
	xor al, al
	out dx, al
	mov dx, 22eh
.rw:	in al, dx
	test al, 80h
	jz .rw
	mov dx, 22ah
	in al, dx
	mov al, 0d1h		; speaker on
	call dsp
	mov ax, 3508h
	int 21h
	mov [old8], bx
	mov [old8+2], es
	mov dx, isr
	mov ax, 2508h
	int 21h
	cli
	mov al, 36h
	out 43h, al
	mov ax, 149		; 8008 Hz
	out 40h, al
	mov al, ah
	out 40h, al
	sti
	push ds
	xor ax, ax
	mov ds, ax
	mov bx, [46ch]
	add bx, 9
.w:	cmp bx, [46ch]
	jne .w
	pop ds
	cli
	mov al, 36h
	out 43h, al
	xor al, al
	out 40h, al
	out 40h, al
	sti
	push ds
	lds dx, [old8]
	mov ax, 2508h
	int 21h
	pop ds
	mov ax, 4c00h
	int 21h
isr:	push ax
	inc byte [cs:phase]
	in al, 61h
	and al, 0fch		; gate off: OUT2 stays high, bit 1 drives the cone
	test byte [cs:phase], 8
	jz .lo
	or al, 2
.lo:	out 61h, al
	mov al, 20h
	out 20h, al
	pop ax
	iret
dsp:	push ax
	mov dx, 22ch
.w:	in al, dx
	test al, 80h
	jnz .w
	pop ax
	out dx, al
	ret
old8	dd 0
phase	db 0
