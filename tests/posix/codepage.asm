; Code is fetched through a pointer to its page (the CPU cores' fetch
; cache). Whatever changes what a linear address holds must be seen:
;   1  real mode: code that rewrites the instruction it runs next
;   2  protected mode with paging: one linear page mapped in turn to two
;      physical pages, after CR3 reloads (and INVLPG on a 486 and later),
;      code changed through another mapping of the same page, and code
;      that remaps the page it runs from and goes on in the new page
; Prints "smc ok, paging ok" (or what came out instead). Needs a 386.
cpu 486
org 100h
	; --- 1: self-modifying code in real mode
	mov byte [patch + 1], 42	; the immediate of the MOV below
	jmp short patch			; (real CPUs need a jump to refetch)
patch:	mov al, 0
	cmp al, 42
	je .smc
	mov dx, m_smc_bad
	jmp out
.smc:	mov dx, m_smc_ok
	mov ah, 9
	int 21h

	; --- 2: protected mode with paging
	xor eax, eax
	mov ax, cs
	shl eax, 4
	mov [base], eax
	; GDT base and the descriptors that depend on where we are
	lea edx, [eax + gdt]
	mov [gdtr + 2], edx
	mov [gdt + 0x18 + 2], ax	; 16-bit code: base = cs * 16
	shr eax, 16
	mov [gdt + 0x18 + 4], al
	mov eax, [base]
	; far pointer into 32-bit code (flat), and back
	lea edx, [eax + pm32]
	mov [to32], edx
	; page directory, one page table, two code pages: 4 KB aligned
	lea edx, [eax + area + 0xfff]
	and edx, ~0xfff
	mov [pdir], edx
	mov ax, cs
	mov [rm_cs], ax
	mov [rm_sp], sp
	; a 486 can toggle EFLAGS.AC (bit 18), a 386 cannot (and has no INVLPG)
	pushfd
	pop eax
	mov ecx, eax
	xor eax, 0x40000
	push eax
	popfd
	pushfd
	pop eax
	push ecx
	popfd
	cmp eax, ecx
	jne .is486
	mov byte [is486], 0
.is486:
	mov ebp, [base]			; for the 32-bit code: our linear base

	cli
	lgdt [gdtr]
	mov eax, cr0
	or al, 1
	mov cr0, eax
	jmp dword far [to32]		; 32-bit flat code

bits 32
pm32:	mov ax, 0x10
	mov ds, ax
	mov es, ax
	mov ss, ax
	movzx esp, sp			; the same stack, flat
	add esp, ebp
	mov esi, [ebp + pdir]		; page directory, cleared
	mov edi, esi
	mov ecx, 1024
	xor eax, eax
	cld
	rep stosd
	lea edi, [esi + 0x1000]		; page table: identity 0-4 MB
	push edi
	mov ecx, 1024
	mov eax, 0x007			; present, writable, user
.pt:	mov [edi], eax
	add eax, 0x1000
	add edi, 4
	loop .pt
	pop edi
	mov eax, edi
	or eax, 7
	mov [esi], eax			; directory entry 0
	; code pages P1 and P2: "mov eax, n / ret"
	lea ebx, [esi + 0x2000]		; P1
	mov byte [ebx], 0xb8
	mov dword [ebx + 1], 1
	mov byte [ebx + 5], 0xc3
	mov byte [ebx + 0x1000], 0xb8	; P2
	mov dword [ebx + 0x1001], 2
	mov byte [ebx + 0x1005], 0xc3
	; linear page 0x300000 -> P1
	mov eax, ebx
	or eax, 7
	mov [edi + 0x300 * 4], eax
	mov eax, esi
	mov cr3, eax
	mov eax, cr0
	or eax, 0x80000000		; paging on
	mov cr0, eax
	jmp short .pg
.pg:	xor edx, edx			; edx: one digit per check, in order
	mov eax, 0x300000
	call eax			; P1: 1
	call digit
	; -> P2, CR3 reload
	lea eax, [ebx + 0x1000]
	or eax, 7
	mov [edi + 0x300 * 4], eax
	mov eax, cr3
	mov cr3, eax
	mov eax, 0x300000
	call eax			; P2: 2
	call digit
	; -> P1 again, INVLPG (CR3 on a 386, which has no INVLPG)
	mov eax, ebx
	or eax, 7
	mov [edi + 0x300 * 4], eax
	cmp byte [ebp + is486], 0
	je .reload
	invlpg [0x300000]
	jmp short .flushed
.reload:
	mov eax, cr3
	mov cr3, eax
.flushed:
	mov eax, 0x300000
	call eax			; P1: 1
	call digit
	; change P1's code through its identity mapping, run it again
	mov dword [ebx + 1], 3
	mov eax, 0x300000
	call eax			; 3
	call digit
	; the remapping routine, in both pages at 0x100, goes on in the page
	; it remapped itself to: P1's copy returns 1, P2's 2
	push edi
	lea esi, [ebp + remap]
	lea edi, [ebx + 0x100]
	mov ecx, remap_end - remap
	rep movsb
	lea esi, [ebp + remap]
	lea edi, [ebx + 0x1100]
	mov ecx, remap_end - remap
	rep movsb
	pop edi
	mov dword [ebx + 0x100 + remap_n - remap], 1
	mov dword [ebx + 0x1100 + remap_n - remap], 2
	lea ecx, [ebx + 0x1000]		; run P1's copy, which maps P2
	or ecx, 7
	mov eax, 0x300100
	call eax			; 2
	call digit
	mov ecx, ebx			; and P2's copy, which maps P1 back
	or ecx, 7
	mov eax, 0x300100
	call eax			; 1
	call digit

	; paging off, back to real mode
	mov eax, cr0
	and eax, 0x7fffffff
	mov cr0, eax
	xor eax, eax
	mov cr3, eax
	mov [ebp + result], edx
	jmp 0x18:back16 - 0		; 16-bit code, base = our segment

digit:	shl edx, 4
	or edx, eax
	ret

; copied into both code pages: map linear 0x300000 to ECX (a page table
; entry), flush, and go on: the next instruction comes from the new page
remap:	mov [edi + 0x300 * 4], ecx
	cmp byte [ebp + is486], 0
	je .cr3
	invlpg [0x300000]
	jmp short .go
.cr3:	mov eax, cr3
	mov cr3, eax
	jmp short .go
.go:	db 0xb8				; mov eax, imm32
remap_n: dd 0
	ret
remap_end:

bits 16
back16:	mov ax, 0x20
	mov ds, ax
	mov es, ax
	mov ss, ax
	mov eax, cr0
	and al, 0xfe
	mov cr0, eax
	jmp far [cs:rm_ptr]
rm:	mov ax, cs
	mov ds, ax
	mov es, ax
	mov ss, ax
	mov sp, [rm_sp]
	sti
	mov dx, m_pg_ok
	cmp dword [result], 0x121321
	je out
	mov dx, m_pg_bad
out:	mov ah, 9
	int 21h
	mov ax, 4C00h
	int 21h

m_smc_ok	db 'smc ok, $'
m_smc_bad	db 'smc stale', 13, 10, '$'
m_pg_ok		db 'paging ok', 13, 10, '$'
m_pg_bad	db 'paging stale', 13, 10, '$'

align 8
gdt:	dq 0
	dq 0x00cf9a000000ffff		; 0x08 code32 flat
	dq 0x00cf92000000ffff		; 0x10 data32 flat
	dq 0x00009a000000ffff		; 0x18 code16, base patched
	dq 0x000092000000ffff		; 0x20 data16, base 0, 64 KB (real-mode limits)
gdtr:	dw 5 * 8 - 1
	dd 0
to32:	dd 0
	dw 0x08
rm_ptr:	dw rm
rm_cs:	dw 0
rm_sp:	dw 0
base:	dd 0
pdir:	dd 0
result:	dd 0
is486:	db 1
	align 4
area:
