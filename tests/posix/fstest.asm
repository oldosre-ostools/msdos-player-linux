org 100h
%macro PRINT 1
	mov dx, %1
	mov ah, 9
	int 21h
%endmacro
start:
	; --- create TEST1.TXT and write
	mov ah, 3ch
	xor cx, cx
	mov dx, f1
	int 21h
	jc fail
	mov bx, ax
	mov ah, 40h
	mov cx, 5
	mov dx, data
	int 21h
	mov ah, 3eh
	int 21h
	PRINT s_created
	; --- current directory (AH=47h)
	PRINT s_cwd
	mov ah, 19h
	int 21h
	add al, 'A'
	mov dl, al
	mov ah, 2
	int 21h
	mov dl, ':'
	int 21h
	mov dl, '\'
	int 21h
	mov ah, 47h
	xor dl, dl
	mov si, buf
	int 21h
	mov si, buf
	call puts
	PRINT crlf
	; --- set DTA and list *.*
	mov ah, 1ah
	mov dx, dta
	int 21h
	PRINT s_list
	mov ah, 4eh
	mov cx, 10h
	mov dx, star
	int 21h
	jc .nomore
.next:
	mov si, dta+1eh
	call puts
	mov dl, ' '
	mov ah, 2
	int 21h
	mov al, [dta+15h]
	call hex8
	PRINT crlf
	mov ah, 4fh
	int 21h
	jnc .next
.nomore:
	; --- rename TEST1.TXT -> RENAMED.TXT
	mov ah, 56h
	mov dx, f1
	mov di, f2
	int 21h
	jc fail
	PRINT s_renamed
	; --- mkdir / chdir / getcwd / chdir ..
	mov ah, 39h
	mov dx, d1
	int 21h
	jc fail
	mov ah, 3bh
	mov dx, d1
	int 21h
	jc fail
	mov ah, 47h
	xor dl, dl
	mov si, buf
	int 21h
	PRINT s_cwd
	mov si, buf
	call puts
	PRINT crlf
	mov ah, 3bh
	mov dx, dotdot
	int 21h
	; --- open the long-named file through its alias found by findfirst "LONG*.TXT"
	mov ah, 4eh
	xor cx, cx
	mov dx, longpat
	int 21h
	jc fail
	PRINT s_alias
	mov si, dta+1eh
	call puts
	PRINT crlf
	mov ax, 3d00h
	mov dx, dta+1eh
	int 21h
	jc fail
	mov bx, ax
	mov ah, 3fh
	mov cx, 64
	mov dx, buf
	int 21h
	mov si, buf
	add si, ax
	mov byte [si], '$'
	mov ah, 3eh
	int 21h
	PRINT s_read
	PRINT buf
	; --- truename (AH=60h) of the alias
	mov ah, 60h
	mov si, dta+1eh
	mov di, buf
	int 21h
	PRINT s_true
	mov si, buf
	call puts
	PRINT crlf
	mov ax, 4c00h
	int 21h
fail:
	push ax
	PRINT s_fail
	pop ax
	call hex8
	mov ax, 4c01h
	int 21h
puts:
	lodsb
	or al, al
	jz .r
	mov dl, al
	mov ah, 2
	int 21h
	jmp puts
.r:	ret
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
f1 db 'TEST1.TXT',0
f2 db 'RENAMED.TXT',0
d1 db 'SUBDIR',0
dotdot db '..',0
star db '*.*',0
longpat db 'LONG*.TXT',0
data db 'hello'
crlf db 13,10,'$'
s_created db 'created TEST1.TXT',13,10,'$'
s_cwd db 'cwd: $'
s_list db 'dir *.*:',13,10,'$'
s_renamed db 'renamed',13,10,'$'
s_alias db 'alias: $'
s_read db 'read: $'
s_true db 'truename: $'
s_fail db 'FAILED error=$'
dta times 128 db 0
buf times 128 db 0
