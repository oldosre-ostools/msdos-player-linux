; AdLib/OPL: timer detection (as in the AdLib programming guide), then a
; 440 Hz sine on channel 0 for ~0.5 s. Prints "OPL detected" and the status
; bits, or "no OPL". "OPL 3": in OPL3 mode, panned to the left only.
cpu 286
org 100h
	mov ax, 0460h		; reset both timers
	call w
	mov ax, 0480h		; reset IRQ
	call w
	mov dx, 388h
	in al, dx
	mov [stat1], al
	mov ax, 02ffh		; timer 1 = FFh
	call w
	mov ax, 0421h		; start timer 1
	call w
	mov cx, 2000		; wait >80 us
.d:	in al, dx
	loop .d
	in al, dx
	mov [stat2], al
	mov ax, 0460h
	call w
	mov ax, 0480h
	call w
	mov al, [stat1]
	and al, 0e0h
	jnz .none
	mov al, [stat2]
	and al, 0e0h
	cmp al, 0c0h
	jne .none
	mov dx, yes
	mov ah, 9
	int 21h
	mov al, [stat2]
	call hex8
	mov dx, crlf
	mov ah, 9
	int 21h
	cmp byte [80h], 0
	je .opl2
	cmp byte [82h], '3'
	jne .opl2
	mov dx, 38ah		; OPL3 mode: bank 1 register 05h = 1
	mov al, 05h
	out dx, al
	in al, dx
	in al, dx
	inc dx
	mov al, 1
	out dx, al
	mov word [pan], 0c010h	; channel 0: left output only
.opl2:	; sine: modulator silent, carrier full, instant attack, sustained
	mov si, regs
.r:	lodsw
	or ax, ax
	jz .play
	call w
	jmp .r
.play:	call wait9
	mov ax, 0b012h		; key off (block 4, fnum hi 2)
	call w
	call wait9
	mov ax, 4c00h
	int 21h
.none:	mov dx, no
	mov ah, 9
	int 21h
	mov ax, 4c01h
	int 21h
w:	; AH = register, AL = value
	push ax
	push dx
	mov dx, 388h
	xchg al, ah
	out dx, al
	mov cx, 6
.a:	in al, dx
	loop .a
	inc dx
	mov al, ah
	out dx, al
	dec dx
	mov cx, 35
.b:	in al, dx
	loop .b
	pop dx
	pop ax
	ret
wait9:	push ds
	xor ax, ax
	mov ds, ax
	mov bx, [46ch]
	add bx, 9
.w:	cmp bx, [46ch]
	jne .w
	pop ds
	ret
hex8:	push ax
	shr al, 4
	call .d
	pop ax
.d:	and al, 0fh
	add al, '0'
	cmp al, '9'
	jbe .p
	add al, 7
.p:	mov dl, al
	mov ah, 2
	int 21h
	ret
regs	dw 2001h, 2301h, 403fh, 4300h, 60f0h, 63f0h, 8000h, 8300h, 0e000h, 0e300h
pan	dw 0c000h
	dw 0a044h, 0b032h, 0
stat1	db 0
stat2	db 0
yes	db 'OPL detected, status $'
no	db 'no OPL', 13, 10, '$'
crlf	db 13, 10, '$'
