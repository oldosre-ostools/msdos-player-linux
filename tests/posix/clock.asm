; INT 21h AH=2Ch is not answered at host speed. Programs (Duke Nukem 3D's
; SETUP) count these calls over one second and multiply the count by a
; delay in milliseconds in 32 bits; millions of calls a second overflow
; that into a delay of many minutes. Prints "clock ok" when one second
; holds between 1,000 and 300,000 calls, else "clock fast" or "clock slow".
cpu 8086
org 100h
	mov ah, 2Ch		; wait for the next second to begin
	int 21h
	mov bl, dh
.w1:	mov ah, 2Ch
	int 21h
	cmp dh, bl
	je .w1
	mov bl, dh		; count the calls until the one after
	xor si, si
	xor di, di
.w2:	mov ah, 2Ch
	int 21h
	add si, 1
	adc di, 0
	cmp dh, bl
	je .w2
	mov dx, m_fast		; di:si > 300,000 (493E0h)?
	cmp di, 4
	ja .out
	jb .low
	cmp si, 93E0h
	ja .out
.low:	mov dx, m_slow		; di:si < 1,000?
	or di, di
	jnz .ok
	cmp si, 1000
	jb .out
.ok:	mov dx, m_ok
.out:	mov ah, 9
	int 21h
	mov ax, 4C00h
	int 21h

m_ok	db 'clock ok', 13, 10, '$'
m_fast	db 'clock fast', 13, 10, '$'
m_slow	db 'clock slow', 13, 10, '$'
