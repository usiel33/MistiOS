/* MistiOS - GDT, IDT, PIC y despacho de interrupciones */
#ifndef INTERRUPTS_H
#define INTERRUPTS_H
#include "types.h"

/* Contexto guardado por isr_common (entry.asm). Es el "estado de la CPU" de
 * un hilo: al cambiar de contexto se guarda/restaura exactamente esto. */
struct regs {
    u32 gs, fs, es, ds;
    u32 edi, esi, ebp, esp, ebx, edx, ecx, eax;
    u32 int_no, err_code;
    u32 eip, cs, eflags;
};

typedef void (*irq_handler_t)(struct regs*);

void gdt_init(void);
void idt_init(void);
void pic_init(void);
void irq_install(int irq, irq_handler_t h);

extern u32 irq_counts[16];
extern u32 exception_count, syscall_count;

void panic(const char* fmt, ...) __attribute__((noreturn));

#endif
