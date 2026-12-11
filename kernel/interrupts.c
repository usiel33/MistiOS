/* =============================================================================
 *  MistiOS - Segmentacion (GDT), tabla de interrupciones (IDT), PIC 8259
 *  y el despachador central de interrupciones/excepciones/llamadas al sistema.
 * ===========================================================================*/
#include "interrupts.h"
#include "io.h"
#include "lib.h"
#include "console.h"
#include "process.h"
#include "memory.h"

/* ------------------------------- GDT ------------------------------------- */
struct gdt_entry { u16 limit_lo, base_lo; u8 base_mid, access, gran, base_hi; } __attribute__((packed));
struct dt_ptr { u16 limit; u32 base; } __attribute__((packed));

static struct gdt_entry gdt[3];
static struct dt_ptr gdtp;
extern void gdt_flush(u32);

static void gdt_set(int i, u32 base, u32 limit, u8 access, u8 gran) {
    gdt[i].base_lo  = base & 0xFFFF;
    gdt[i].base_mid = (base >> 16) & 0xFF;
    gdt[i].base_hi  = base >> 24;
    gdt[i].limit_lo = limit & 0xFFFF;
    gdt[i].gran     = ((limit >> 16) & 0x0F) | (gran & 0xF0);
    gdt[i].access   = access;
}

void gdt_init(void) {
    gdt_set(0, 0, 0, 0, 0);                 /* descriptor nulo */
    gdt_set(1, 0, 0xFFFFFFFF, 0x9A, 0xCF);  /* 0x08 codigo del kernel */
    gdt_set(2, 0, 0xFFFFFFFF, 0x92, 0xCF);  /* 0x10 datos del kernel  */
    gdtp.limit = sizeof(gdt) - 1;
    gdtp.base = (u32)&gdt;
    gdt_flush((u32)&gdtp);
}

/* ------------------------------- IDT ------------------------------------- */
struct idt_entry { u16 base_lo, sel; u8 zero, flags; u16 base_hi; } __attribute__((packed));
static struct idt_entry idt[256];
static struct dt_ptr idtp;
extern u32 isr_table[256];
extern void idt_load(u32);

void idt_init(void) {
    for (int i = 0; i < 256; i++) {
        u32 h = isr_table[i];
        idt[i].base_lo = h & 0xFFFF;
        idt[i].base_hi = h >> 16;
        idt[i].sel = 0x08;
        idt[i].zero = 0;
        idt[i].flags = 0x8E;                /* compuerta de interrupcion, presente */
    }
    idtp.limit = sizeof(idt) - 1;
    idtp.base = (u32)&idt;
    idt_load((u32)&idtp);
}

/* ------------------------------- PIC ------------------------------------- */
/* Las IRQ 0-15 se remapean a los vectores 32-47 (0-31 son excepciones). */
void pic_init(void) {
    outb(0x20, 0x11); io_wait(); outb(0xA0, 0x11); io_wait();
    outb(0x21, 0x20); io_wait(); outb(0xA1, 0x28); io_wait();
    outb(0x21, 0x04); io_wait(); outb(0xA1, 0x02); io_wait();
    outb(0x21, 0x01); io_wait(); outb(0xA1, 0x01); io_wait();
    outb(0x21, 0xFF); outb(0xA1, 0xFF);     /* todas enmascaradas al inicio */
}

static irq_handler_t irq_handlers[16];
u32 irq_counts[16];
u32 exception_count, syscall_count;

void irq_install(int irq, irq_handler_t h) {
    irq_handlers[irq] = h;
    if (irq < 8) {
        outb(0x21, inb(0x21) & ~(1 << irq));
    } else {
        outb(0xA1, inb(0xA1) & ~(1 << (irq - 8)));
        outb(0x21, inb(0x21) & ~(1 << 2));  /* cascada del PIC esclavo */
    }
}

static const char* exc_names[32] = {
    "Division por cero", "Depuracion", "NMI", "Breakpoint", "Overflow",
    "Fuera de rango", "Opcode invalido", "Dispositivo no disponible",
    "Doble falta", "Coprocesador", "TSS invalido", "Segmento no presente",
    "Falta de pila", "Proteccion general", "Fallo de pagina", "Reservada",
    "Error de coma flotante", "Alineacion", "Machine check", "SIMD",
    "Virtualizacion", "Control de proteccion", "Reservada", "Reservada",
    "Reservada", "Reservada", "Reservada", "Reservada", "Reservada",
    "Reservada", "Seguridad", "Reservada"
};

void panic(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    __asm__ volatile("cli");
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    kprintc(C_LRED, "\n\n*** KERNEL PANIC ***\n%s\nSistema detenido.\n", buf);
    for (;;) cpu_hlt();
}

/* Punto de entrada en C de TODAS las interrupciones. Devuelve la pila (esp)
 * del hilo que debe continuar: la del mismo hilo o la de otro (cambio de contexto). */
u32 isr_handler(struct regs* r) {
    u32 n = r->int_no;

    if (n == 14) return page_fault_handler(r);

    if (n < 32) {
        exception_count++;
        process_t* p = current ? current->proc : NULL;
        if (p && p->user) {
            kprintc(C_LRED, "\n[pid %d %s] Excepcion #%d (%s) en EIP=0x%x -> proceso terminado\n",
                    p->pid, p->name, n, exc_names[n], r->eip);
            process_terminate_all(p);
            return schedule(r);
        }
        panic("Excepcion #%d (%s)\nEIP=0x%x  ERR=0x%x  EAX=0x%x  EBX=0x%x",
              n, exc_names[n], r->eip, r->err_code, r->eax, r->ebx);
    }

    if (n >= 32 && n < 48) {
        int irq = n - 32;
        irq_counts[irq]++;
        if (irq_handlers[irq]) irq_handlers[irq](r);
        if (irq >= 8) outb(0xA0, 0x20);     /* EOI al PIC esclavo */
        outb(0x20, 0x20);                   /* EOI al PIC maestro */
        if (irq == 0) return sched_tick(r); /* el reloj puede provocar un cambio de hilo */
        return (u32)r;
    }

    if (n == 0x80) {                        /* llamada al sistema */
        syscall_count++;
        return syscall_dispatch(r);
    }
    return (u32)r;
}
