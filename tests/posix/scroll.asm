cpu 286
org 100h
	mov cx, 1
.l:	push cx
	mov ax, cx
	call dec16
	mov dx, txt
	mov ah, 9
	int 21h
	pop cx
	inc cx
	cmp cx, 41
	jne .l
	; buffered input
	mov dx, prompt
	mov ah, 9
	int 21h
	mov dx, ibuf
	mov ah, 0ah
	int 21h
	mov dx, got
	mov ah, 9
	int 21h
	xor bx, bx
	mov bl, [ibuf+1]
	mov byte [ibuf+2+bx], '$'
	mov dx, ibuf+2
	mov ah, 9
	int 21h
	mov dx, crlf
	mov ah, 9
	int 21h
	; wait for a key with AH=08 (Ctrl-C checked)
	mov dx, p2
	mov ah, 9
	int 21h
	mov ah, 8
	int 21h
	mov dx, notbroken
	mov ah, 9
	int 21h
	mov ax, 4c00h
	int 21h
dec16:
	mov bx, 10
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
txt db ': the quick brown fox jumps over the lazy dog',13,10,'$'
prompt db 'Type something: $'
got db 13,10,'You typed: $'
crlf db 13,10,'$'
p2 db 'Press Ctrl-C: $'
notbroken db 'NOT broken',13,10,'$'
ibuf db 40, 0
	times 42 db 0
