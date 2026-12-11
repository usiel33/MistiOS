; =============================================================================
;  MistiOS - Punto de entrada del kernel y rutinas de interrupcion
; =============================================================================
[bits 32]

section .text.entry
global _start
extern kmain
extern __bss_start
extern __bss_end

; El bootloader salta aqui (0x100000) ya en modo protegido.
_start:
    cld
    ; Limpiar la seccion .bss (variables globales sin inicializar)
    mov edi, __bss_start
    mov ecx, __bss_end
    sub ecx, edi
    xor eax, eax
    rep stosb
    mov esp, kernel_stack_top       ; pila propia del kernel
    call kmain
.hang:
    cli
    hlt
    jmp .hang

section .text

; void gdt_flush(u32 gdt_ptr)
global gdt_flush
gdt_flush:
    mov eax, [esp + 4]
    lgdt [eax]
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    jmp 0x08:.flush
.flush:
    ret

; void idt_load(u32 idt_ptr)
global idt_load
idt_load:
    mov eax, [esp + 4]
    lidt [eax]
    ret

; -----------------------------------------------------------------------------
;  256 "stubs" de interrupcion. Cada uno apila un codigo de error (si la CPU
;  no lo hizo) y el numero de interrupcion, y salta a isr_common.
;  Excepciones con codigo de error propio: 8, 10-14, 17, 21, 29, 30.
; -----------------------------------------------------------------------------
%assign i 0
%rep 256
isr_stub_%[i]:
%if (i == 8) || (i >= 10 && i <= 14) || (i == 17) || (i == 21) || (i == 29) || (i == 30)
%else
    push dword 0
%endif
    push dword i
    jmp isr_common
%assign i i+1
%endrep

; -----------------------------------------------------------------------------
;  Rutina comun: guarda TODO el contexto de la CPU en la pila del hilo actual,
;  llama a isr_handler(regs*) en C, y restaura el contexto que este devuelva.
;  Si el planificador decide cambiar de hilo, devuelve la pila de OTRO hilo:
;  asi se implementa el CAMBIO DE CONTEXTO.
; -----------------------------------------------------------------------------
extern isr_handler
isr_common:
    pusha                           ; eax, ecx, edx, ebx, esp, ebp, esi, edi
    push ds
    push es
    push fs
    push gs
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    push esp                        ; argumento: puntero a struct regs
    call isr_handler
    mov esp, eax                    ; <-- pila del hilo que continuara
    pop gs
    pop fs
    pop es
    pop ds
    popa
    add esp, 8                      ; descarta int_no y err_code
    iret

section .data
global isr_table
isr_table:
%assign i 0
%rep 256
    dd isr_stub_%[i]
%assign i i+1
%endrep

section .bss
align 16
kernel_stack:
    resb 16384
kernel_stack_top:
