; MBR boot code: chainload the active partition's boot sector.
;
; The BIOS loads this sector at 0x7c00 with DL = boot drive. It moves itself
; to 0x0600, reads the first sector of the active partition (status 0x80) to
; 0x7c00 with INT 13h AH=42h, and jumps there with DL = drive and DS:SI = the
; partition entry, as a DOS-style MBR does. The image builder fills the
; partition table; bytes 446..509 stay zero here.
bits 16
org 0x0600

mbr_load equ 0x7c00
table equ 0x0600 + 446

start:
	cli
	xor ax, ax
	mov ds, ax
	mov es, ax
	mov ss, ax
	mov sp, mbr_load
	mov si, mbr_load
	mov di, 0x0600
	mov cx, 256
	cld
	rep movsw
	jmp 0x0000:relocated

relocated:
	sti
	mov [drive], dl
	mov si, table
	mov cx, 4
.scan:
	cmp byte [si], 0x80
	je .found
	add si, 16
	loop .scan
	mov si, no_active_msg
	jmp fail

.found:
	mov [entry], si
	mov eax, [si + 8]
	mov [packet_lba], eax
	mov si, packet
	mov ah, 0x42
	mov dl, [drive]
	int 0x13
	jc .read_error
	cmp word [mbr_load + 510], 0xaa55
	jne .read_error
	mov si, [entry]
	mov dl, [drive]
	jmp 0x0000:mbr_load
.read_error:
	mov si, read_error_msg

; Print the NUL-terminated message at SI and halt.
fail:
	lodsb
	test al, al
	jz .halt
	mov ah, 0x0e
	mov bx, 0x0007
	int 0x10
	jmp fail
.halt:
	hlt
	jmp .halt

drive:
	db 0
entry:
	dw 0
no_active_msg:
	db "No active partition", 13, 10, 0
read_error_msg:
	db "Partition boot read error", 13, 10, 0

align 4
packet:
	db 0x10
	db 0
	dw 1
	dw mbr_load
	dw 0x0000
packet_lba:
	dd 0
	dd 0

%if $ - $$ > 440
%error "MBR code overlaps the disk signature"
%endif
times 446 - ($ - $$) db 0
times 64 db 0
dw 0xaa55
