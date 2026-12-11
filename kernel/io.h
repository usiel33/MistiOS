/* MistiOS - acceso a puertos de E/S y control de interrupciones */
#ifndef IO_H
#define IO_H
#include "types.h"

static inline void outb(u16 port, u8 v)  { __asm__ volatile("outb %0, %1" :: "a"(v), "Nd"(port)); }
static inline void outw(u16 port, u16 v) { __asm__ volatile("outw %0, %1" :: "a"(v), "Nd"(port)); }
static inline u8 inb(u16 port) {
    u8 r;
    __asm__ volatile("inb %1, %0" : "=a"(r) : "Nd"(port));
    return r;
}
static inline void io_wait(void) { outb(0x80, 0); }

/* Seccion critica en un solo CPU: deshabilitar interrupciones y restaurarlas */
static inline u32 irq_save(void) {
    u32 f;
    __asm__ volatile("pushf; pop %0; cli" : "=r"(f) :: "memory");
    return f;
}
static inline void irq_restore(u32 f) {
    if (f & 0x200) __asm__ volatile("sti" ::: "memory");
}
static inline void cpu_hlt(void) { __asm__ volatile("hlt"); }

#endif
