cpu 286
org 100h
.l:	mov ah, 1
	int 16h
	jz .l
	xor ah, ah
	int 16h
	mov dl, al
	mov ah, 2
	int 21h
	cmp dl, 'q'
	jne .l
	mov ax, 4c00h
	int 21h
