; draw all 256 CP437 glyphs in a 16x16 grid (direct to B800) with varying attributes,
; then teletype a line via int 10h AH=0Eh and wait for a key
org 100h
	mov ax, 0003h
	int 10h
	mov ax, 0b800h
	mov es, ax
	xor bx, bx          ; char code
	mov di, 2*(80*1+2)
row:
	mov cx, 16
col:
	mov al, bl
	mov ah, bl          ; attribute = char code (all 256 attribute combos)
	and ah, 7Fh
	or ah, ah
	jnz .ok
	mov ah, 07h
.ok:
	stosw
	mov ax, 0720h
	stosw
	inc bl
	loop col
	add di, 2*(80-32)
	or bl, bl
	jnz row
	; a blinking line: attr 0x8E (blink, yellow on black) and 0xCF
	mov di, 2*(80*18+2)
	mov si, msg
	mov ah, 8Eh
.m:	lodsb
	or al, al
	jz .done
	stosw
	jmp .m
.done:
	mov di, 2*(80*19+2)
	mov si, msg2
	mov ah, 0CFh
.m2:	lodsb
	or al, al
	jz .d2
	stosw
	jmp .m2
.d2:
	; cursor to row 21
	mov ah, 2
	xor bh, bh
	mov dx, 1500h
	int 10h
	mov si, prompt
.t:	lodsb
	or al, al
	jz .wait
	mov ah, 0eh
	int 10h
	jmp .t
.wait:
	xor ah, ah
	int 16h            ; AX = key
	mov [key], ax
	; print scan/ascii as hex
	mov ah, 2
	mov dx, 1600h
	int 10h
	mov ax, [key]
	call hex16
	mov ax, 4c00h
	int 21h
hex16:
	mov cx, 4
.h:	rol ax, 4
	push ax
	and al, 0fh
	add al, '0'
	cmp al, '9'
	jbe .p
	add al, 7
.p:	mov ah, 0eh
	int 10h
	pop ax
	loop .h
	ret
msg db 'Blinking yellow (attr 8Eh)',0
msg2 db 'Blinking white on red (attr CFh)',0
prompt db 'Press a key: ',0
key dw 0
