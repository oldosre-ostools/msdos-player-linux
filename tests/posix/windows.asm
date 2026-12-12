; Prints W or D: whether INT 2Fh AX=160Ah reports Windows, before and after
; a DPMI installation check (a DOS-extended program sees plain DOS).
org 100h
	call show		; Windows before
	mov ax, 1687h		; DPMI installation check
	int 2fh
	call show		; after
	mov ax, 4c00h
	int 21h
show:	mov ax, 160ah
	int 2fh
	mov dl, 'W'
	or ax, ax
	jz .w
	mov dl, 'D'
.w:	mov ah, 2
	int 21h
	ret
