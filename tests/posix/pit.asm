; PIT test: IRQ 0 rate at 1000 Hz, and counter reads with fine steps
; prints "irq0: N" (N IRQs over 18 BIOS ticks, ~989 expected) and
; "steps: M" (how many of 1000 back-to-back counter reads differed from the one before)
cpu 286
org 100h
	mov ax, 3508h
	int 21h
	mov [old8], bx
	mov [old8+2], es
	mov dx, isr
	mov ax, 2508h
	int 21h

	cli
	mov al, 36h		; counter 0, lo/hi, mode 3
	out 43h, al
	mov ax, 1193		; 1000 Hz
	out 40h, al
	mov al, ah
	out 40h, al
	sti

	push ds
	xor ax, ax
	mov es, ax
	; wait for a BIOS tick edge
	mov bx, [es:46ch]
.w0:	cmp bx, [es:46ch]
	je .w0
	mov word [count], 0
	mov bx, [es:46ch]
	add bx, 18
.w1:	cmp bx, [es:46ch]
	jne .w1
	mov ax, [count]
	mov [result], ax
	pop ds

	; counter read resolution
	xor si, si		; differing reads
	mov cx, 1000
	call readpit
	mov di, ax
.r:	call readpit
	cmp ax, di
	je .same
	inc si
.same:	mov di, ax
	loop .r
	mov [steps], si

	cli
	mov al, 36h		; back to 18.2 Hz
	out 43h, al
	xor al, al
	out 40h, al
	out 40h, al
	sti
	push ds
	lds dx, [old8]
	mov ax, 2508h
	int 21h
	pop ds

	mov dx, msg1
	mov ah, 9
	int 21h
	mov ax, [result]
	call dec16
	mov dx, msg2
	mov ah, 9
	int 21h
	mov ax, [steps]
	call dec16
	mov dx, crlf
	mov ah, 9
	int 21h
	mov ax, 4c00h
	int 21h

readpit:
	mov al, 0		; latch counter 0
	out 43h, al
	in al, 40h
	mov ah, al
	in al, 40h
	xchg al, ah
	ret

isr:
	inc word [cs:count]
	push ax
	mov al, 20h
	out 20h, al
	pop ax
	iret

dec16:
	mov bx, 10
	xor cx, cx
.d1:	xor dx, dx
	div bx
	push dx
	inc cx
	or ax, ax
	jnz .d1
.d2:	pop dx
	add dl, '0'
	mov ah, 2
	int 21h
	loop .d2
	ret

msg1 db 'irq0: $'
msg2 db 13, 10, 'steps: $'
crlf db 13, 10, '$'
old8 dd 0
count dw 0
result dw 0
steps dw 0
