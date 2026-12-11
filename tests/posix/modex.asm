; Mode X: 320x240 unchained, set up from mode 13h through the registers.
; Page 0 (offset 0) gets horizontal bands, page 1 (offset 19200) vertical
; stripes drawn one plane at a time; then the CRTC start address flips to
; page 1. Expected picture: vertical stripes, 240 lines.
cpu 286
org 100h
	mov ax, 0013h
	int 10h
	mov dx, 3c4h
	mov ax, 0604h		; chain-4 off
	out dx, ax
	mov dx, 3d4h
	mov ax, 0014h		; dword mode off
	out dx, ax
	mov ax, 0e317h		; byte mode
	out dx, ax
	mov ax, 2c11h		; unprotect CRTC 0-7
	out dx, ax
	mov dx, 3c2h
	mov al, 0e3h
	out dx, al
	mov dx, 3d4h
	mov si, crtc240
	mov cx, 8
.c:	lodsw
	out dx, ax
	loop .c
	; clear 256 KB
	mov dx, 3c4h
	mov ax, 0f02h
	out dx, ax
	push 0a000h
	pop es
	xor di, di
	xor ax, ax
	mov cx, 8000h
	rep stosw
	; page 0: bands, colour = y/8 + 32 (all planes at once)
	xor di, di
	xor bx, bx
.p0:	mov ax, bx
	shr ax, 3
	add al, 32
	mov cx, 80
	rep stosb
	inc bx
	cmp bx, 240
	jb .p0
	; page 1: each plane p holds pixels x = 4k + p; colour = x/10 + 64
	mov bp, 0		; plane
.pl:	mov dx, 3c4h
	mov ah, 1
	mov cx, bp
	shl ah, cl
	mov al, 2
	out dx, ax
	mov di, 19200
	mov bx, 0
.row:	xor si, si		; k
.k:	mov ax, si
	shl ax, 2
	add ax, bp		; x
	mov cl, 10
	div cl
	add al, 64
	stosb
	inc si
	cmp si, 80
	jb .k
	inc bx
	cmp bx, 240
	jb .row
	inc bp
	cmp bp, 4
	jb .pl
	; flip to page 1
	mov dx, 3d4h
	mov ax, 4b0ch		; start high = 19200 >> 8
	out dx, ax
	mov ax, 000dh
	out dx, ax
	push ds
	xor ax, ax
	mov ds, ax
	mov bx, [46ch]
	add bx, 18
.w:	cmp bx, [46ch]
	jne .w
	pop ds
	mov ax, 4c00h
	int 21h
crtc240	dw 0d06h, 3e07h, 4109h, 0ea10h, 0ac11h, 0df12h, 0e715h, 0616h
