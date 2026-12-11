; =============================================================================
;  MistiOS - Bootloader (sector de arranque, 512 bytes)
; -----------------------------------------------------------------------------
;  Proceso de arranque:
;   1. La BIOS carga este sector (MBR) en 0x7C00 y salta aqui en MODO REAL (16 bits).
;   2. Leemos el kernel desde el disco (sectores 1..N) a la direccion 0x10000
;      usando la BIOS (INT 13h, lectura extendida por LBA).
;   3. Habilitamos la linea A20 para poder usar memoria por encima de 1 MB.
;   4. Cargamos una GDT minima y pasamos a MODO PROTEGIDO (32 bits).
;   5. Copiamos el kernel a 1 MB (0x100000) y saltamos a su punto de entrada.
; =============================================================================

[org 0x7C00]
[bits 16]

%ifndef KERNEL_SECTORS
%define KERNEL_SECTORS 128          ; lo define el Makefile segun el tamano real
%endif

KERNEL_LOAD_SEG  equ 0x1000         ; 0x1000:0000 = 0x10000 (buffer temporal)
KERNEL_TEMP_ADDR equ 0x10000
KERNEL_FINAL     equ 0x100000       ; el kernel se ejecuta en 1 MB
CHUNK            equ 32             ; sectores por lectura (16 KB)

start:
    jmp 0x0000:main                 ; normaliza CS = 0

main:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00                  ; pila justo debajo del bootloader
    sti
    mov [boot_drive], dl            ; la BIOS nos pasa la unidad de arranque en DL

    mov si, msg_boot
    call print

    ; --- Verificar que la BIOS soporta lectura extendida (LBA) ---
    mov ah, 0x41
    mov bx, 0x55AA
    mov dl, [boot_drive]
    int 0x13
    jc disk_error

    ; --- Cargar el kernel por bloques de CHUNK sectores ---
    mov word [remaining], KERNEL_SECTORS
    mov dword [lba], 1
    mov word [dap_seg], KERNEL_LOAD_SEG
.load_loop:
    mov ax, [remaining]
    test ax, ax
    jz .loaded
    cmp ax, CHUNK
    jbe .set_count
    mov ax, CHUNK
.set_count:
    mov [dap_count], ax
    mov eax, [lba]
    mov [dap_lba], eax
    mov word [dap_off], 0
    mov si, dap
    mov ah, 0x42
    mov dl, [boot_drive]
    int 0x13
    jc disk_error
    mov ax, [dap_count]
    sub [remaining], ax
    movzx eax, ax
    add [lba], eax
    shl ax, 5                       ; sectores * 512 / 16 = parrafos de segmento
    add [dap_seg], ax
    mov al, '.'
    call putc
    jmp .load_loop

.loaded:
    mov si, msg_ok
    call print

    ; --- Habilitar A20 (metodo "fast A20" por el puerto 0x92) ---
    in al, 0x92
    or al, 2
    and al, 0xFE
    out 0x92, al

    ; --- Entrar a modo protegido ---
    cli
    lgdt [gdt_desc]
    mov eax, cr0
    or eax, 1                       ; bit PE (Protection Enable)
    mov cr0, eax
    jmp 0x08:protected_mode         ; salto lejano: carga CS con el selector de codigo

disk_error:
    mov si, msg_err
    call print
.halt:
    cli
    hlt
    jmp .halt

; Imprime la cadena DS:SI terminada en 0 usando la BIOS (INT 10h)
print:
    lodsb
    test al, al
    jz .done
    call putc
    jmp print
.done:
    ret

putc:
    mov dx, 0x3F8                   ; copia el caracter al puerto serie COM1
    out dx, al
    mov ah, 0x0E
    mov bx, 0x0007
    int 0x10
    ret

[bits 32]
protected_mode:
    mov ax, 0x10                    ; selector de datos
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x90000

    ; Copiar el kernel de 0x10000 a 0x100000 (1 MB)
    cld
    mov esi, KERNEL_TEMP_ADDR
    mov edi, KERNEL_FINAL
    mov ecx, KERNEL_SECTORS * 128   ; 512 bytes = 128 dwords
    rep movsd

    mov eax, KERNEL_FINAL
    jmp eax                         ; -> _start del kernel

; ----------------------------------------------------------------------------
;  Datos
; ----------------------------------------------------------------------------
align 8
gdt:
    dq 0                            ; descriptor nulo
    dq 0x00CF9A000000FFFF           ; 0x08: codigo, base 0, limite 4 GB, 32 bits
    dq 0x00CF92000000FFFF           ; 0x10: datos,  base 0, limite 4 GB
gdt_desc:
    dw gdt_desc - gdt - 1
    dd gdt

align 4
dap:                                ; Disk Address Packet para INT 13h AH=42h
    db 0x10, 0
dap_count: dw 0
dap_off:   dw 0
dap_seg:   dw 0
dap_lba:   dq 0

boot_drive: db 0
remaining:  dw 0
lba:        dd 0

msg_boot: db "MistiOS Bootloader v1.0", 13, 10, "Cargando kernel", 0
msg_ok:   db " OK", 13, 10, "Entrando a modo protegido...", 13, 10, 0
msg_err:  db 13, 10, "Error al leer el disco!", 0

times 510 - ($ - $$) db 0
dw 0xAA55                           ; firma de sector de arranque
