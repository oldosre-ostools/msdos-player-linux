; mode 13h: 256-colour bars written to A000h, a grey ramp in DAC 240-255,
; text through DOS (drawn by the BIOS teletype), then wait ~1 s and exit
cpu 286
org 100h
	mov ax, 0013h
	int 10h
	push 0a000h
	pop es
	xor di, di
	mov dx, 0		; y
.row:	xor cx, cx		; x
.col:	mov ax, cx
	shr ax, 1
	add al, dl
	stosb
	inc cx
	cmp cx, 320
	jb .col
	inc dx
	cmp dx, 200
	jb .row
	; DAC 240..255: grey ramp through ports
	mov dx, 3c8h
	mov al, 240
	out dx, al
	inc dx
	xor bl, bl
.dac:	mov al, bl
	shl al, 2
	out dx, al
	out dx, al
	out dx, al
	inc bl
	cmp bl, 16
	jb .dac
	; text via DOS
	mov dx, msg
	mov ah, 9
	int 21h
	; wait 18 ticks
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
msg db 'Mode 13h: 320x200x256', 13, 10, '$'
