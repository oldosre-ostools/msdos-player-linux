; EXEC (INT 21h AX=4B00h) of WIN16.EXE, WIN32.EXE and OS2.EXE, printing
; each return code (INT 21h AH=4Dh):
; "rc: 2A 2A 07" with a launcher that exits 42; the OS/2 program's DOS
; part always runs and exits 7
cpu 286
org 100h
	mov sp, stack_top
	mov bx, (stack_top - $$ + 0x100 + 15) / 16	; shrink to make room for children
	mov ah, 4ah
	int 21h
	mov dx, msg
	mov ah, 9
	int 21h
	mov dx, n16
	mov si, tail16
	call run
	mov dx, n32
	mov si, tail32
	call run
	mov dx, nos2
	mov si, tailos2
	call run
	mov dx, crlf
	mov ah, 9
	int 21h
	mov ax, 4c00h
	int 21h
run:	; DX = program, SI = command tail
	mov [pb_tail], si
	mov [pb_tail+2], ds
	mov [pb_fcb1+2], ds
	mov [pb_fcb2+2], ds
	push ds
	pop es
	mov bx, pb
	mov ax, 4b00h
	int 21h
	jc .fail
	mov ah, 4dh
	int 21h
	jmp .show
.fail:	mov al, 0eeh
.show:	call hex8
	mov dl, ' '
	mov ah, 2
	int 21h
	ret
hex8:	push ax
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
msg	db 'rc: $'
crlf	db 13, 10, '$'
n16	db 'WIN16.EXE', 0
n32	db 'WIN32.EXE', 0
nos2	db 'OS2.EXE', 0
tail16	db 9, ' one "t w"', 13
tail32	db 2, ' x', 13
tailos2	db 0, 13
fcb	times 16 db 0
pb	dw 0
pb_tail	dw 0, 0
pb_fcb1	dw fcb, 0
pb_fcb2	dw fcb, 0
	times 256 db 0
stack_top:
