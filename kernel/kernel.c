/* =============================================================================
 *  MistiOS - kmain: inicializacion del kernel
 *  Orden de arranque: consola -> GDT -> IDT -> PIC -> reloj -> teclado ->
 *  puerto serie -> memoria -> paginacion -> heap -> VFS -> planificador ->
 *  demonios -> shell. Al final, el flujo de arranque se convierte en el hilo
 *  ocioso (idle) y el planificador toma el control.
 * ===========================================================================*/
#include "types.h"
#include "lib.h"
#include "console.h"
#include "serial.h"
#include "interrupts.h"
#include "timer.h"
#include "keyboard.h"
#include "memory.h"
#include "process.h"
#include "vfs.h"
#include "deadlock.h"
#include "shell.h"

extern char __kernel_start[], __kernel_end[];

static void ok(const char* fmt, ...) {
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    kprintc(C_LGREEN, "[ OK ] ");
    kprintf("%s\n", buf);
}

static void logo(void) {
    kprintc(C_BROWN,  "            /\\\n");
    kprintc(C_BROWN,  "           /  \\        ");
    kprintc(C_LCYAN,  "MistiOS 1.0");
    kprintf(" - Mini Sistema Operativo educativo\n");
    kprintc(C_BROWN,  "      /\\  /    \\       ");
    kprintf("Sistemas Operativos - UNSA - 2026-B\n");
    kprintc(C_BROWN,  "     /  \\/      \\      ");
    kprintf("x86 32 bits | C + ensamblador | QEMU\n");
    kprintc(C_BROWN,  "  __/____________\\__\n\n");
}

void kmain(void) {
    serial_init();
    console_init();
    logo();

    gdt_init();
    ok("GDT: segmentos de código y datos (modelo plano de 4 GB)");
    idt_init();
    ok("IDT: 256 vectores (excepciones, IRQ y llamadas al sistema int 0x80)");
    pic_init();
    ok("PIC 8259: IRQ 0-15 remapeadas a los vectores 32-47");
    timer_init(TIMER_HZ);
    ok("PIT: temporizador a %d Hz (tick = %d ms)", TIMER_HZ, 1000 / TIMER_HZ);
    keyboard_init();
    ok("Teclado PS/2 (IRQ 1), distribución %s", keyboard_layout());
    serial_enable_irq();
    ok("Puerto serie COM1 (IRQ 4) a 38400 baudios");

    memory_init();
    ok("Memoria: %d MB detectados, %d marcos de 4 KB disponibles",
       mem_total_bytes / (1024 * 1024), frames_total);
    paging_init();
    ok("Paginación activada (directorio de páginas del kernel en 0x%x)", (u32)kernel_pd_get());
    heap_init();
    if ((u32)__kernel_end > KHEAP_START) panic("El kernel es demasiado grande");
    ok("Heap del kernel: 0x%x - 0x%x (kernel ocupa %d KB)", KHEAP_START, KHEAP_END,
       ((u32)__kernel_end - (u32)__kernel_start) / 1024);

    vfs_init();
    shell_register_procfs();
    ok("VFS montado: ramfs en / y procfs en /proc");

    sched_init();
    ok("Planificador: Round Robin apropiativo, quantum %d ticks", sched_quantum);
    thread_create(&procs[0], "deadlockd", deadlockd, NULL, 9);
    ok("Demonio deadlockd (detección de interbloqueos)");
    banker_reset();
    process_create("shell", shell_main, NULL, PRIO_MAX, 0);
    ok("Shell iniciada como proceso 1");

    sched_start();          /* habilita interrupciones; este flujo pasa a ser 'idle' */
}
