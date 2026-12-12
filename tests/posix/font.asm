; INT 10h AX=1130h font pointers: prints the sum of the bytes of the glyph
; for 'A' in the 8x8 (BH=3), 8x14 (BH=2) and 8x16 (BH=6) ROM fonts, of
; character 80h through INT 1Fh (BH=0) and of 'A' through INT 43h (BH=1)
; after setting mode 12h (8x16). Then, in mode 13h, installs an all-solid
; 8x8 font with AX=1121h and writes 'A' at the top left (for gfxcheck);
; "FONT G" stays in mode 13h for the frame, otherwise returns to text.
cpu 286
org 100h
	mov bh, 3
	mov cx, 8
	call glyph
	mov bh, 2
	mov cx, 14
	call glyph
	mov bh, 6
	mov cx, 16
	call glyph
	mov bh, 0		; INT 1Fh: 80h-FFh, so 80h is its first glyph
	mov cx, 8
	mov byte [chr], 0
	call glyph
	mov byte [chr], 'A'
	mov ax, 0012h
	int 10h
	mov bh, 1		; INT 43h in mode 12h: 8x16
	mov cx, 16
	call glyph
	mov ax, 0013h
	int 10h
	push cs
	pop es
	mov bp, solid		; ES:BP, CX bytes per character, BL=2: 25 rows
	mov cx, 8
	mov bl, 2
	mov ax, 1121h
	int 10h
	mov ax, 0e41h		; 'A' in colour 15
	mov bx, 000fh
	int 10h
	cmp byte [82h], 'G'
	je .hold
	mov ax, 0003h
	int 10h
	mov dx, buf
	mov ah, 9
	int 21h
	mov ax, 4c00h
	int 21h
.hold:	mov ah, 0		; wait for a key
	int 16h
	mov ax, 4c00h
	int 21h

; BH = font, CX = bytes per glyph: append the sum of glyph [chr] to buf
glyph:	push cx
	mov ax, 1130h
	int 10h
	pop cx
	xor ax, ax
	mov al, [chr]
	mul cx			; AX = chr * height
	add bp, ax
	xor dx, dx
.s:	mov al, [es:bp]
	xor ah, ah
	add dx, ax
	inc bp
	loop .s
	mov ax, dx
	mov di, [pos]
	mov bx, 10
	xor cx, cx
.d:	xor dx, dx
	div bx
	push dx
	inc cx
	or ax, ax
	jnz .d
.o:	pop ax
	add al, '0'
	mov [di], al
	inc di
	loop .o
	mov byte [di], ' '
	inc di
	mov word [di], 0a0dh
	mov byte [di + 2], '$'
	mov [pos], di
	ret

chr	db 'A'
pos	dw buf
buf	times 64 db '$'
solid	times 256 * 8 db 0ffh
