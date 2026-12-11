; Sound Blaster at 220h, IRQ 5, DMA 1/5:
;  1. DSP reset (expects AAh) and version
;  2. 8-bit auto-init DMA (1Ch) of a ~500 Hz square wave at 22050 Hz, block
;     2048 bytes, for 18 BIOS ticks: ~10.8 IRQs expected; then exit auto-init
;  3. SB16 16-bit single-cycle DMA (B0h) of 1000 samples: one 16-bit IRQ
cpu 286
org 100h
	; reset
	mov dx, 226h
	mov al, 1
	out dx, al
	mov cx, 100
.rd:	in al, dx
	loop .rd
	xor al, al
	out dx, al
	mov dx, 22eh
	mov cx, 1000
.rw:	in al, dx
	test al, 80h
	jnz .rok
	loop .rw
	jmp none
.rok:	mov dx, 22ah
	in al, dx
	cmp al, 0aah
	jne none
	mov al, 0e1h
	call dsp
	call dspin
	mov [ver], al
	call dspin
	mov [ver+1], al
	; buffer: 4096 bytes, square wave, period 44 samples
	mov di, buf
	xor bx, bx
.fill:	mov ax, bx
	mov cl, 44
	div cl
	cmp ah, 22
	mov al, 40h
	jb .lo
	mov al, 0c0h
.lo:	mov [di], al
	inc di
	inc bx
	cmp bx, 4096
	jb .fill
	; IRQ 5 handler
	mov ax, 350dh
	int 21h
	mov [oldirq], bx
	mov [oldirq+2], es
	mov dx, isr
	mov ax, 250dh
	int 21h
	in al, 21h
	and al, 0dfh
	out 21h, al
	; DMA channel 1: auto-init, read (memory -> device), 4096 bytes
	call phys		; DX:AX = physical address of buf
	mov bx, ax
	mov al, 5
	out 0ah, al		; mask ch 1
	xor al, al
	out 0ch, al
	mov al, 59h		; single, auto-init, read, ch 1
	out 0bh, al
	mov al, bl
	out 02h, al
	mov al, bh
	out 02h, al
	mov al, dl
	out 83h, al		; page ch 1
	mov ax, 4095
	out 03h, al
	mov al, ah
	out 03h, al
	mov al, 1
	out 0ah, al		; unmask ch 1
	; 22050 Hz: time constant 256 - 1000000/22050 = 211
	mov al, 0d1h
	call dsp
	mov al, 40h
	call dsp
	mov al, 211
	call dsp
	mov al, 48h		; block size 2048
	call dsp
	mov al, 0ffh
	call dsp
	mov al, 07h
	call dsp
	mov word [irqs], 0
	mov al, 1ch
	call dsp
	mov cx, 18
	call ticks
	mov ax, [irqs]
	mov [irq8], ax
	mov al, 0dah		; exit auto-init after this block
	call dsp
	mov cx, 5
	call ticks
	; 16-bit: DMA 5, 1000 words at the same buffer, single cycle
	call phys
	; word address = physical / 2 within the 128 KB page
	shr dx, 1
	rcr ax, 1
	mov bx, ax
	mov al, 5
	out 0d4h, al		; mask ch 5 (ch 1 of controller 2)
	out 0d8h, al
	mov al, 49h		; single, read, ch 1
	out 0d6h, al
	mov al, bl
	out 0c4h, al
	mov al, bh
	out 0c4h, al
	shl dl, 1
	mov al, dl
	out 8bh, al		; page ch 5
	mov ax, 999
	out 0c6h, al
	mov al, ah
	out 0c6h, al
	mov al, 1
	out 0d4h, al
	mov al, 41h		; 22050 Hz
	call dsp
	mov al, 56h
	call dsp
	mov al, 22h
	call dsp
	mov word [irq16], 0
	mov al, 0b0h		; 16-bit single cycle
	call dsp
	mov al, 10h		; mono, signed
	call dsp
	mov al, 0e7h		; 1000 - 1 = 3E7h
	call dsp
	mov al, 03h
	call dsp
	mov cx, 5
	call ticks
	; restore
	in al, 21h
	or al, 20h
	out 21h, al
	push ds
	lds dx, [oldirq]
	mov ax, 250dh
	int 21h
	pop ds
	mov dx, msg1
	mov ah, 9
	int 21h
	mov al, [ver]
	call hex8
	mov al, [ver+1]
	call hex8
	mov dx, msg2
	mov ah, 9
	int 21h
	mov ax, [irq8]
	call dec16
	mov dx, msg3
	mov ah, 9
	int 21h
	mov ax, [irq16]
	call dec16
	mov dx, crlf
	mov ah, 9
	int 21h
	mov ax, 4c00h
	int 21h
none:	mov dx, nosb
	mov ah, 9
	int 21h
	mov ax, 4c01h
	int 21h

isr:	push ax
	push dx
	mov dx, 225h		; which interrupt?
	mov al, 82h
	dec dx
	out dx, al
	inc dx
	in al, dx
	test al, 2
	jz .i8
	inc word [cs:irq16]
	mov dx, 22fh		; acknowledge 16-bit
	in al, dx
	jmp .eoi
.i8:	inc word [cs:irqs]
	mov dx, 22eh		; acknowledge 8-bit
	in al, dx
.eoi:	mov al, 20h
	out 20h, al
	pop dx
	pop ax
	iret

dsp:	push dx
	push ax
	mov dx, 22ch
.w:	in al, dx
	test al, 80h
	jnz .w
	pop ax
	out dx, al
	pop dx
	ret
dspin:	push dx
	mov dx, 22eh
.w:	in al, dx
	test al, 80h
	jz .w
	mov dx, 22ah
	in al, dx
	pop dx
	ret
phys:	mov ax, ds
	mov dx, ax
	shl ax, 4
	shr dx, 12
	add ax, buf
	adc dx, 0
	ret
ticks:	push ds
	xor ax, ax
	mov ds, ax
	mov bx, [46ch]
	add bx, cx
.t:	cmp bx, [46ch]
	jne .t
	pop ds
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
dec16:	mov bx, 10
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
msg1	db 'SB DSP $'
msg2	db ', 8-bit IRQs: $'
msg3	db ', 16-bit IRQs: $'
nosb	db 'no Sound Blaster', 13, 10, '$'
crlf	db 13, 10, '$'
ver	db 0, 0
oldirq	dd 0
irqs	dw 0
irq8	dw 0
irq16	dw 0
align 16
buf:
