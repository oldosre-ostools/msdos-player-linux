; Text colours follow the VGA palette: attribute -> palette register -> DAC.
; Each letter is written after one change, so on a 24-bit terminal it
; shows the palette of that moment, and earlier letters keep their colour:
;   A  attribute 1 as set by mode 3: DAC 1 = 00 00 2A (0000AA)
;   B  DAC 1 = 3F 20 00 (INT 10h AX=1010h)             -> FF8200
;   C  attribute 2 -> DAC 3Fh (AX=1000h, BL=2, BH=3Fh)  -> FFFFFF
;   D  DAC 3 through the ports (3C8h/3C9h) = 10 20 30, attribute 3 -> 4182C3
;   E  attribute 1 after setting mode 3 again: the palette is reset -> 0000AA
;   F  attribute 1 with default palette loading off (AX=1201h BL=31h) and
;      DAC 1 = 00 3F 00 before the mode set: kept -> 00FF00
; then waits for a key, so the window can be looked at.
cpu 8086
org 100h
	mov ax, 0003h
	int 10h
	mov al, 'A'
	mov bl, 01h
	call put

	mov ax, 1010h		; DAC 1 = 3F 20 00
	mov bx, 1
	mov dh, 3Fh
	mov ch, 20h
	mov cl, 00h
	int 10h
	mov al, 'B'
	mov bl, 01h
	call put

	mov ax, 1000h		; palette register 2 = 3Fh
	mov bx, 3F02h
	int 10h
	mov al, 'C'
	mov bl, 02h
	call put

	mov dx, 3C8h		; DAC 3 = 10 20 30 through the ports
	mov al, 3
	out dx, al
	inc dx
	mov al, 10h
	out dx, al
	mov al, 20h
	out dx, al
	mov al, 30h
	out dx, al
	mov al, 'D'
	mov bl, 03h
	call put

	call keep_cursor	; mode 3 again (83h: keep the screen): palette reset
	mov ax, 0083h
	int 10h
	call restore_cursor
	mov al, 'E'
	mov bl, 01h
	call put

	mov ax, 1201h		; default palette loading off
	mov bl, 31h
	int 10h
	mov ax, 1010h		; DAC 1 = 00 3F 00
	mov bx, 1
	mov dh, 00h
	mov ch, 3Fh
	mov cl, 00h
	int 10h
	call keep_cursor
	mov ax, 0083h
	int 10h
	call restore_cursor
	mov al, 'F'
	mov bl, 01h
	call put
	mov ax, 1200h		; and on again
	mov bl, 31h
	int 10h

	mov ah, 0		; wait for a key
	int 16h
	mov ax, 4C00h
	int 21h

; AL = character, BL = attribute: write it at the cursor and move on
put:	mov ah, 09h
	mov bh, 0
	mov cx, 1
	int 10h
	mov ah, 03h
	mov bh, 0
	int 10h
	inc dl
	mov ah, 02h
	int 10h
	ret

keep_cursor:
	mov ah, 03h
	mov bh, 0
	int 10h
	mov [cur], dx
	ret

restore_cursor:
	mov ah, 02h
	mov bh, 0
	mov dx, [cur]
	int 10h
	ret

cur	dw 0
