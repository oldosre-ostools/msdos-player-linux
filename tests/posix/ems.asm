; EMS (-x): one logical page mapped into two physical pages is the same
; memory. Prints "cpu ok" if a write through one shows through the other,
; and "dos ok" if a DOS read into one survives the other being unmapped
; later (Master of Magic reads its graphics that way).
org 100h
	mov ah, 41h			; page frame
	int 67h
	or ah, ah
	jnz noems
	mov [frame], bx
	mov ah, 43h			; 4 pages
	mov bx, 4
	int 67h
	or ah, ah
	jnz noems
	mov [handle], dx
	; --- CPU: page 0 in physical 0 and 3
	mov ax, 4400h
	xor bx, bx
	mov dx, [handle]
	int 67h
	mov ax, 4403h
	xor bx, bx
	int 67h
	mov es, [frame]
	mov byte [es:10h], 5ah		; through physical 0
	mov dx, mcpu_bad
	cmp byte [es:0c010h], 5ah	; ... seen through physical 3
	jne .c
	mov dx, mcpu_ok
.c:	mov ah, 9
	int 21h
	; --- DOS: page 1 in physical 1 (stale), then in 0, file read into 0
	mov ax, 4401h
	mov bx, 1
	mov dx, [handle]
	int 67h
	mov ax, 4400h
	mov bx, 1
	int 67h
	mov ah, 3ch			; a file of 'Q's
	xor cx, cx
	mov dx, fname
	int 21h
	mov bx, ax
	mov ah, 40h
	mov cx, 32
	mov dx, qs
	int 21h
	mov ah, 3eh
	int 21h
	mov ax, 3d00h
	mov dx, fname
	int 21h
	mov bx, ax
	push ds
	mov ds, [frame]
	mov ah, 3fh			; read into physical 0 (page 1)
	mov cx, 32
	xor dx, dx
	int 21h
	pop ds
	mov ah, 3eh
	int 21h
	mov ah, 41h
	mov dx, fname
	int 21h
	; unmap physical 0, then 1 (the stale copy), then look at page 1 again
	mov ax, 4400h
	mov bx, 2
	mov dx, [handle]
	int 67h
	mov ax, 4401h
	mov bx, 3
	int 67h
	mov ax, 4402h
	mov bx, 1
	int 67h
	mov es, [frame]
	mov dx, mdos_bad
	cmp byte [es:8000h + 31], 'Q'
	jne .d
	mov dx, mdos_ok
.d:	mov ah, 9
	int 21h
	mov ah, 45h			; free
	mov dx, [handle]
	int 67h
	mov ax, 4c00h
	int 21h
noems:	mov dx, mnoems
	mov ah, 9
	int 21h
	mov ax, 4c01h
	int 21h
frame	dw 0
handle	dw 0
fname	db 'EMSTEST.TMP', 0
qs	times 32 db 'Q'
mcpu_ok	db 'cpu ok, $'
mcpu_bad db 'cpu stale, $'
mdos_ok	db 'dos ok', 13, 10, '$'
mdos_bad db 'dos lost', 13, 10, '$'
mnoems	db 'no EMS', 13, 10, '$'
