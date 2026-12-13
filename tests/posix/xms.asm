; XMS driver call (INT 2Fh AX=4310h entry, function 00h: version): prints
; "XMS 3.00" or so, then whether INT 43h still points at the 8x8 font
; (F500:0000): the emulator's XMS entry once trapped through INT 43h.
org 100h
	mov ax, 4300h
	int 2fh
	cmp al, 80h
	jne nox
	mov ax, 4310h
	int 2fh
	mov [entry], bx
	mov [entry + 2], es
	xor ah, ah		; get XMS version
	call far [entry]
	push ax
	mov dx, mxms
	mov ah, 9
	int 21h
	pop ax
	push ax
	mov al, ah
	call hexd
	mov dl, '.'
	mov ah, 2
	int 21h
	pop ax
	call hex2
	xor ax, ax
	mov es, ax
	mov dx, mfont
	cmp word [es:43h * 4 + 2], 0f500h
	je .p
	mov dx, mnofont
.p:	mov ah, 9
	int 21h
	mov ax, 4c00h
	int 21h
nox:	mov dx, mnox
	mov ah, 9
	int 21h
	mov ax, 4c01h
	int 21h
hex2:	push ax			; AL as two hex digits
	shr al, 4
	call hexd
	pop ax
hexd:	and al, 0fh		; AL low nibble as a digit
	add al, '0'
	cmp al, '9'
	jbe .o
	add al, 7
.o:	mov dl, al
	mov ah, 2
	int 21h
	ret
entry	dd 0
mxms	db 'XMS $'
mfont	db ', INT 43h font', 13, 10, '$'
mnofont	db ', INT 43h moved', 13, 10, '$'
mnox	db 'no XMS', 13, 10, '$'
