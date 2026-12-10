org 100h
	mov dx, msg
	mov ah, 9
	int 21h
	mov ax, 4c00h
	int 21h
msg db 'Hello from DOS!', 13, 10, '$'
