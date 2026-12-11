; mode 12h: planar 640x480x16 through the graphics controller
;  - 16 vertical colour bars with write mode 2 and the bit mask
;  - a box outline with write mode 0 + set/reset (colour 15)
;  - BIOS pixels (INT 10h AH=0Ch) for a diagonal in colour 14
;  - read mode 1 colour compare counts colour-15 pixels in the box's top row
;  - text with the BIOS teletype, colour 12
cpu 286
org 100h
	mov ax, 0012h
	int 10h
	push 0a000h
	pop es
	mov dx, 3ceh
	mov ax, 0205h		; write mode 2
	out dx, ax
	; bars: 640/16 = 40 px = 5 bytes each, full height
	xor di, di
	mov bp, 480
.line:	xor bx, bx		; colour
.bar:	mov cx, 5
.byte:	mov al, 08h		; bit mask index
	out dx, al
	inc dx
	mov al, 0ffh
	out dx, al
	dec dx
	mov al, [es:di]		; load latches
	mov al, bl
	stosb
	loop .byte
	inc bx
	cmp bx, 16
	jb .bar
	dec bp
	jnz .line
	; write mode 0, set/reset = 15 on all planes
	mov ax, 0005h
	out dx, ax
	mov ax, 0f00h		; set/reset = 15
	out dx, ax
	mov ax, 0f01h		; enable set/reset on all planes
	out dx, ax
	mov ax, 0ff08h		; bit mask all
	out dx, ax
	; top and bottom edges of a box at y=100/300, bytes 10..69 (x 80..559)
	mov di, 100*80+10
	mov cx, 60
	rep stosb
	mov di, 300*80+10
	mov cx, 60
	rep stosb
	; left/right edges: bit mask selects one pixel
	mov ax, 8008h		; leftmost pixel of a byte
	out dx, ax
	mov di, 101*80+10
	mov cx, 199
.l:	mov al, [es:di]
	stosb
	add di, 79
	loop .l
	mov ax, 0108h		; rightmost pixel
	out dx, ax
	mov di, 101*80+69
	mov cx, 199
.r:	mov al, [es:di]
	stosb
	add di, 79
	loop .r
	mov ax, 0001h		; set/reset off
	out dx, ax
	mov ax, 0ff08h
	out dx, ax
	; read mode 1: compare colour 15, all planes care
	mov ax, 0f02h		; colour compare = 15
	out dx, ax
	mov ax, 0f07h		; colour don't care = all planes count
	out dx, ax
	mov ax, 0805h		; read mode 1
	out dx, ax
	mov si, 100*80+10
	xor bp, bp		; matching pixels
	mov cx, 60
.cmp:	mov al, [es:si]
	inc si
	mov ah, 8
.bit:	shl al, 1
	adc bp, 0
	dec ah
	jnz .bit
	loop .cmp
	mov ax, 0005h
	out dx, ax
	; BIOS pixels: diagonal
	mov cx, 0
.diag:	mov dx, cx
	mov ax, 0c0eh
	xor bh, bh
	int 10h
	inc cx
	cmp cx, 480
	jb .diag
	; report through the teletype in colour 12
	mov si, msg
.t:	lodsb
	or al, al
	jz .num
	mov ah, 0eh
	mov bx, 000ch
	int 10h
	jmp .t
.num:	mov ax, bp
	call dec16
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
dec16:
	mov bx, 10
	xor cx, cx
.d1:	xor dx, dx
	div bx
	push dx
	inc cx
	or ax, ax
	jnz .d1
.d2:	pop ax
	add al, '0'
	mov ah, 0eh
	push bx
	mov bx, 000ch
	int 10h
	pop bx
	loop .d2
	ret
msg db 'Mode 12h, colour-15 pixels on the top edge: ', 0
