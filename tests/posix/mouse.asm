; INT 33h: reset, show the cursor, wait for a left click (AX=03h polling),
; then report the position at the click and the press/release counters and
; positions (AX=05h/06h). "MOUSE G" does it in mode 13h (the window), then
; returns to text mode to print; "MOUSE C" in CGA mode 4 with the range set
; to 0-319, in pixels, as some games do.
;   prints: "click X,Y presses N at X,Y releases N at X,Y" or "timeout"
cpu 286
org 100h
	xor ax, ax
	int 33h
	cmp ax, 0ffffh
	jne nodrv
	mov al, [80h]
	or al, al
	jz .text
	cmp byte [82h], 'C'
	je .cga
	cmp byte [82h], 'G'
	jne .text
	mov byte [gfx], 1
	mov ax, 0013h
	int 10h
	jmp .text
.cga:	mov byte [gfx], 1
	mov ax, 0004h
	int 10h
	xor ax, ax		; reset after the mode set, then a range in pixels
	int 33h
	mov ax, 7
	xor cx, cx
	mov dx, 319
	int 33h
.text:	mov ax, 1		; show
	int 33h
	; wait for the button down (~5 s)
	call deadline
.down:	mov ax, 3
	int 33h
	test bx, 1
	jnz .got
	call expired
	jc timeout
	jmp .down
.got:	mov [cx_], cx
	mov [dx_], dx
	call deadline
.up:	mov ax, 3
	int 33h
	test bx, 1
	jz .rel
	call expired
	jc timeout
	jmp .up
.rel:	mov ax, 2		; hide
	int 33h
	mov ax, 5
	xor bx, bx
	int 33h
	mov [pn], bx
	mov [px], cx
	mov [py], dx
	mov ax, 6
	xor bx, bx
	int 33h
	mov [rn], bx
	mov [rx], cx
	mov [ry], dx
	call textmode
	mov dx, m1
	call str
	mov ax, [cx_]
	call dec16
	mov dl, ','
	call chr
	mov ax, [dx_]
	call dec16
	mov dx, m2
	call str
	mov ax, [pn]
	call dec16
	mov dx, m3
	call str
	mov ax, [px]
	call dec16
	mov dl, ','
	call chr
	mov ax, [py]
	call dec16
	mov dx, m4
	call str
	mov ax, [rn]
	call dec16
	mov dx, m3
	call str
	mov ax, [rx]
	call dec16
	mov dl, ','
	call chr
	mov ax, [ry]
	call dec16
	mov dx, crlf
	call str
	mov ax, 4c00h
	int 21h
timeout:
	call textmode
	mov dx, mto
	call str
	mov ax, 4c01h
	int 21h
nodrv:	mov dx, mnd
	call str
	mov ax, 4c02h
	int 21h

textmode:
	cmp byte [gfx], 0
	je .r
	mov ax, 0003h
	int 10h
.r:	ret
deadline:
	push ds
	xor ax, ax
	mov ds, ax
	mov ax, [46ch]
	pop ds
	add ax, 91		; ~5 s
	mov [limit], ax
	ret
expired:			; CF set when the deadline passed
	push ds
	xor ax, ax
	mov ds, ax
	mov ax, [46ch]
	pop ds
	cmp ax, [limit]
	je .y
	clc
	ret
.y:	stc
	ret
str:	mov ah, 9
	int 21h
	ret
chr:	mov ah, 2
	int 21h
	ret
dec16:	mov bx, 10
	xor cx, cx
.a:	xor dx, dx
	div bx
	push dx
	inc cx
	or ax, ax
	jnz .a
.b:	pop dx
	add dl, '0'
	mov ah, 2
	int 21h
	loop .b
	ret
m1	db 'click $'
m2	db ' presses $'
m3	db ' at $'
m4	db ' releases $'
mto	db 'timeout', 13, 10, '$'
mnd	db 'no mouse driver', 13, 10, '$'
crlf	db 13, 10, '$'
gfx	db 0
limit	dw 0
cx_	dw 0
dx_	dw 0
pn	dw 0
px	dw 0
py	dw 0
rn	dw 0
rx	dw 0
ry	dw 0
