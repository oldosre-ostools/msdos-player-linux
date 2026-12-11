; PC speaker: counter 2 at 1000 Hz for ~0.5 s (9 BIOS ticks), then off
cpu 286
org 100h
	mov al, 0b6h
	out 43h, al
	mov ax, 1193		; 1000 Hz
	out 42h, al
	mov al, ah
	out 42h, al
	in al, 61h
	or al, 3
	out 61h, al
	call wait9
	in al, 61h
	and al, 0fch
	out 61h, al
	call wait9
	mov ax, 4c00h
	int 21h
wait9:	push ds
	xor ax, ax
	mov ds, ax
	mov bx, [46ch]
	add bx, 9
.w:	cmp bx, [46ch]
	jne .w
	pop ds
	ret
