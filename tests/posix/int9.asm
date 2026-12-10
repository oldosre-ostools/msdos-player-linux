cpu 286
org 100h
	; hook INT 9
	mov ax, 3509h
	int 21h
	mov [old9], bx
	mov [old9+2], es
	mov dx, isr
	mov ax, 2509h
	int 21h
	mov dx, hello
	mov ah, 9
	int 21h
.main:
	mov si, [tail]
	cmp si, [head]
	je .main
	mov al, [ring+si]
	inc si
	and si, 63
	mov [tail], si
	push ax
	call hex8
	mov dl, ' '
	mov ah, 2
	int 21h
	pop ax
	cmp al, 81h          ; Esc released
	jne .main
	lds dx, [old9]
	mov ax, 2509h
	int 21h
	mov ax, 4c00h
	int 21h
isr:
	push ax
	push si
	in al, 60h
	mov si, [cs:head]
	mov [cs:ring+si], al
	inc si
	and si, 63
	mov [cs:head], si
	in al, 61h           ; ack keyboard (XT style), harmless on AT
	mov al, 20h
	out 20h, al
	pop si
	pop ax
	iret
hex8:
	push ax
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
hello db 'scan codes: $'
old9 dd 0
head dw 0
tail dw 0
ring times 64 db 0
