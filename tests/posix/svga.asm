; SVGA tests (MSDOS_SVGA). "SVGA x", x one of:
;   E  ET4000 mode 38h (1024x768x256), banks through 3CDh: the first byte
;      of each 64 KB bank gets bank + 1, read back through the read bank;
;      pixel (100,100) = 15
;   P  ET4000 mode 37h (1024x768x16): white 8 pixels at (512,700), which is
;      past the first 64 KB of the planes (bank 1)
;   V  S3 VBE: controller and mode 105h information, then mode 105h with
;      pixel (1000,700) = 14 through AX=4F05h and (0,320) = 12 through the
;      window function, and AX=4F06h (2048, then back to 1024 bytes)
;   H  S3 VBE mode 111h (640x480, 16 bpp): red at (320,240), green at (10,10)
;   D  S3 VBE 8-bit DAC: AX=4F08h, colour 1 = 12h 34h 56h with AX=4F09h,
;      in mode 101h at (0,0)
;   R  ET4000 mode 38h: 3DAh bit 3 (vertical retrace) comes and goes, as
;      games wait on it; 768 visible lines are more than a VGA frame has
; Each waits for a key with the picture up (for the window dump), then goes
; back to text mode and prints what it found.
cpu 386
org 100h
	mov al, [82h]
	mov [tstl], al
	cmp al, 'E'
	je t_e
	cmp al, 'P'
	je t_p
	cmp al, 'V'
	je t_v
	cmp al, 'H'
	je t_h
	cmp al, 'D'
	je t_d
	cmp al, 'R'
	je t_r
	mov si, m_usage
	jmp done

; --- ET4000 256 colours
t_e:	mov ax, 0038h
	int 10h
	mov ax, 40h
	mov es, ax
	mov si, m_nomode
	cmp byte [es:49h], 38h
	jne done
	mov ax, 0a000h
	mov es, ax
	xor cx, cx			; banks 0-11
.w:	mov al, cl
	mov ah, cl
	shl ah, 4
	or al, ah
	mov dx, 3cdh
	out dx, al
	mov al, cl
	inc al
	mov [es:0], al
	inc cx
	cmp cx, 12
	jb .w
	xor cx, cx			; read back through the read bank only
	mov si, m_ok
.r:	mov al, cl
	shl al, 4			; write bank 0, read bank cl
	mov dx, 3cdh
	out dx, al
	mov al, cl
	inc al
	cmp [es:0], al
	je .n
	mov si, m_bad
.n:	inc cx
	cmp cx, 12
	jb .r
	; pixel (100,100): 100*1024+100 = 102500 = bank 1, offset 36964
	mov al, 11h
	mov dx, 3cdh
	out dx, al
	mov byte [es:36964], 15
	call hold
	jmp done

; --- ET4000 16 colours, planar
t_p:	mov ax, 0037h
	int 10h
	mov ax, 0a000h
	mov es, ax
	mov dx, 3c4h			; all planes
	mov ax, 0f02h
	out dx, ax
	; (512,700): 700*128 + 64 = 89664 = bank 1, offset 24128
	mov al, 11h
	mov dx, 3cdh
	out dx, al
	mov byte [es:24128], 0ffh
	mov si, m_ok
	call hold
	jmp done

; --- S3 VBE 256 colours, banked
t_v:	push ds
	pop es
	mov di, info
	mov dword [di], 'VBE2'
	mov ax, 4f00h
	int 10h
	mov si, m_novbe
	cmp ax, 004fh
	jne done
	cmp dword [info], 'VESA'
	jne done
	mov ax, [info + 4]		; version
	mov [ver], ax
	mov ax, [info + 12h]		; memory, 64 KB units
	mov [memsz], ax
	les bx, [info + 6]		; OEM string: its first two letters
	mov ax, [es:bx]
	mov [oem], ax
	push ds
	pop es
	mov di, minfo
	mov ax, 4f01h
	mov cx, 105h
	int 10h
	mov si, m_nomode
	cmp ax, 004fh
	jne done
	mov ax, 4f02h
	mov bx, 105h
	int 10h
	cmp ax, 004fh
	jne done
	; (1000,700) = 717800 = bank 10, offset 62440
	mov ax, 4f05h
	xor bx, bx
	mov dx, 10
	int 10h
	mov ax, 0a000h
	mov es, ax
	mov byte [es:62440], 14
	; (0,320) = 327680 = bank 5, offset 0: through the window function
	xor bx, bx
	mov dx, 5
	call far [minfo + 0ch]
	mov byte [es:0], 12
	; scan line length: 2048 bytes, read back, then 1024 again
	mov ax, 4f06h
	mov bl, 2
	mov cx, 2048
	int 10h
	mov [sl1], bx
	mov ax, 4f06h
	mov bl, 1
	int 10h
	mov [sl2], bx
	mov ax, 4f06h
	mov bl, 0
	mov cx, 1024
	int 10h
	mov [sl3], bx
	mov si, m_vinfo
	call hold
	jmp done

; --- S3 VBE 16 bpp
t_h:	mov ax, 4f02h
	mov bx, 111h
	int 10h
	mov si, m_nomode
	cmp ax, 004fh
	jne done
	; (320,240): 240*1280 + 640 = 307840 = bank 4, offset 45696
	mov ax, 4f05h
	xor bx, bx
	mov dx, 4
	int 10h
	mov ax, 0a000h
	mov es, ax
	mov word [es:45696], 0f800h	; red
	mov ax, 4f05h
	xor bx, bx
	xor dx, dx
	int 10h
	mov word [es:10 * 1280 + 20], 07e0h	; green at (10,10)
	mov si, m_ok
	call hold
	jmp done

; --- S3 VBE 8-bit DAC
t_d:	mov ax, 4f02h
	mov bx, 101h
	int 10h
	mov si, m_nomode
	cmp ax, 004fh
	jne done
	mov ax, 4f08h
	mov bx, 0800h			; BL 0 set, BH 8 bits
	int 10h
	mov [dacw], bh
	push ds
	pop es
	mov di, entry
	mov ax, 4f09h
	xor bl, bl
	mov cx, 1
	mov dx, 1
	int 10h
	mov ax, 0a000h
	mov es, ax
	mov byte [es:0], 1
	mov si, m_dac
	call hold
	jmp done

; --- vertical retrace in a 1024x768 mode
t_r:	mov ax, 0038h
	int 10h
	mov si, m_noret
	mov dx, 3dah
	mov ebx, 4000000h		; bounded: no retrace must not hang the test
.r1:	in al, dx			; out of retrace
	test al, 8
	jz .r2
	dec ebx
	jnz .r1
	jmp done
.r2:	in al, dx			; into retrace
	test al, 8
	jnz .r3
	dec ebx
	jnz .r2
	jmp done
.r3:	in al, dx			; and out again
	test al, 8
	jz .r4
	dec ebx
	jnz .r3
	jmp done
.r4:	mov si, m_ok
	call hold
	jmp done

hold:	mov ah, 0			; wait for a key
	int 16h
	ret

done:	push si
	mov ax, 0003h
	int 10h
	pop si
	cmp si, m_vinfo
	je .vinfo
	cmp si, m_dac
	je .dac
	mov dx, si
	mov ah, 9
	int 21h
	mov ax, 4c00h
	int 21h
.vinfo:	; "VESA 0200 64 S3 mode 105h 1024x768x8 attr 9F lfb E0000000 lines 2048 2048 1024"
	mov dx, m_vesa
	mov ah, 9
	int 21h
	mov ax, [ver]
	call hex4
	call space
	mov ax, [memsz]
	call dec16
	call space
	mov dl, [oem]
	call chr
	mov dl, [oem + 1]
	call chr
	mov dx, m_mode
	mov ah, 9
	int 21h
	mov ax, [minfo + 12h]
	call dec16
	mov dl, 'x'
	call chr
	mov ax, [minfo + 14h]
	call dec16
	mov dl, 'x'
	call chr
	xor ah, ah
	mov al, [minfo + 19h]
	call dec16
	mov dx, m_attr
	mov ah, 9
	int 21h
	mov ax, [minfo]
	call hex2
	mov dx, m_lfb
	mov ah, 9
	int 21h
	mov ax, [minfo + 2ah]
	call hex4
	mov ax, [minfo + 28h]
	call hex4
	mov dx, m_lines
	mov ah, 9
	int 21h
	mov ax, [sl1]
	call dec16
	call space
	mov ax, [sl2]
	call dec16
	call space
	mov ax, [sl3]
	call dec16
	jmp .end
.dac:	mov dx, m_dacw
	mov ah, 9
	int 21h
	xor ah, ah
	mov al, [dacw]
	call dec16
.end:	mov dx, crlf
	mov ah, 9
	int 21h
	mov ax, 4c00h
	int 21h

space:	mov dl, ' '
chr:	mov ah, 2
	int 21h
	ret
hex4:	push ax
	mov al, ah
	call hex2
	pop ax
hex2:	push ax
	shr al, 4
	call hexd
	pop ax
hexd:	and al, 0fh
	add al, '0'
	cmp al, '9'
	jbe .o
	add al, 7
.o:	mov dl, al
	jmp chr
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
	call chr
	loop .b
	ret

m_usage	db 'usage: SVGA E|P|V|H|D|R', 13, 10, '$'
m_ok	db 'ok', 13, 10, '$'
m_bad	db 'bank read back wrong', 13, 10, '$'
m_nomode db 'mode not set', 13, 10, '$'
m_noret	db 'no vertical retrace', 13, 10, '$'
m_novbe	db 'no VESA BIOS', 13, 10, '$'
m_vinfo	db '$'
m_dac	db '$'
m_vesa	db 'VESA $'
m_mode	db ' mode 105h $'
m_attr	db ' attr $'
m_lfb	db ' lfb $'
m_lines	db ' lines $'
m_dacw	db 'DAC $'
crlf	db 13, 10, '$'
entry	db 56h, 34h, 12h, 0		; blue, green, red
tstl	db 0
dacw	db 0
ver	dw 0
memsz	dw 0
oem	dw 0
sl1	dw 0
sl2	dw 0
sl3	dw 0
info	times 512 db 0
minfo	times 256 db 0
