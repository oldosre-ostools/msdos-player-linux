cpu 286
org 100h
	mov dx, hello
	mov ah, 9
	int 21h
	xor bl, bl
.loop:
	in al, 60h
	cmp al, bl
	je .loop
	mov bl, al
	call hex8
	mov dl, ' '
	mov ah, 2
	int 21h
	cmp bl, 81h        ; Esc released
	jne .loop
	; drain BIOS buffer
.dr:	mov ah, 1
	int 16h
	jz .done
	xor ah, ah
	int 16h
	jmp .dr
.done:
	mov ax, 4c00h
	int 21h
hex8:
	push ax
	shr al, 4
	call .d
	pop ax
.d:	and al, 0fh
	add al, '0'
	cmp al, '9'
	jbe .p
	add al, 7
.p:	mov dl, al
	mov ah, 2
	int 21h
	ret
hello db 'scan codes: $'
