; Prints the INT 16h AH=00h result (scan code and character, AX in hex)
; for the next 4 keys, e.g. "0635 5000 011B 1C0D".
org 100h
	mov cx, 4
.k:	push cx
	xor ah, ah
	int 16h
	call hex4
	mov dl, ' '
	mov ah, 2
	int 21h
	pop cx
	loop .k
	mov dx, crlf
	mov ah, 9
	int 21h
	mov ax, 4c00h
	int 21h
hex4:	mov cx, 4
.d:	rol ax, 4
	push ax
	and al, 0fh
	add al, '0'
	cmp al, '9'
	jbe .o
	add al, 7
.o:	mov dl, al
	mov ah, 2
	int 21h
	pop ax
	loop .d
	ret
crlf	db 13, 10, '$'
