/* =============================================================================
 *  MistiOS - Shell (interprete de comandos)
 *  Se ejecuta como el proceso 1. Lee lineas desde la terminal (teclado o
 *  puerto serie), las separa en argumentos y ejecuta el comando interno.
 * ===========================================================================*/
#include "shell.h"
#include "console.h"
#include "lib.h"
#include "io.h"
#include "tty.h"
#include "keyboard.h"
#include "timer.h"
#include "memory.h"
#include "process.h"
#include "sync.h"
#include "deadlock.h"
#include "vfs.h"
#include "schedsim.h"
#include "programs.h"

#define LINE_MAX 160
#define MAX_ARGS 16
#define HIST_MAX 16

extern char __kernel_start[], __kernel_end[];

static char history[HIST_MAX][LINE_MAX];
static int hist_count;
static int cwd;                     /* directorio actual (nodo del VFS) */
static char big[4096];              /* buffer para cat / ps / procfs */

/* ------------------------------ Utilidades ------------------------------- */
static void print_err(const char* cmd, const char* msg) {
    kprintc(C_LRED, "%s: %s\n", cmd, msg);
}

static int get_int(const char* s, int* out) {
    u32 v;
    if (!s) return 0;
    if (s[0] == '-' && parse_uint(s + 1, &v)) { *out = -(int)v; return 1; }
    if (!parse_uint(s, &v)) return 0;
    *out = (int)v;
    return 1;
}

static void cpuid(u32 leaf, u32* a, u32* b, u32* c, u32* d) {
    __asm__ volatile("cpuid" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d) : "a"(leaf));
}

/* ------------------------- Generadores de /proc -------------------------- */
#define CLAMP(n, max) ((n) >= (max) ? (max) - 1 : (n))

static int gen_ps(char* b, int max) {
    int n = snprintf(b, max, "  PID PPID NOMBRE       ESTADO      PRIO HILOS CPU(ms) PAGS  TIPO\n");
    for (int i = 0; i < MAX_PROCS && n < max; i++) {
        process_t* p = &procs[i];
        if (p->state == P_UNUSED) continue;
        n += snprintf(b + n, max - n, "  %3d %4d %-12s %-11s %4d %5d %7d %4d  %s\n",
                      p->pid, p->ppid, p->name, process_state_name(p), p->priority, p->nthreads,
                      p->cpu_ticks * 10, p->pages_used, p->user ? "usuario" : "kernel");
    }
    return CLAMP(n, max);
}

static int gen_meminfo(char* b, int max) {
    int n = snprintf(b, max,
        "MemTotal:      %d KB\nKernel:        %d KB\nHeapUsado:     %d KB\nHeapLibre:     %d KB\n"
        "MarcosTotal:   %d\nMarcosUsados:  %d\nMarcosLibres:  %d\nFallosPagina:  %d\n",
        mem_total_bytes / 1024, ((u32)__kernel_end - (u32)__kernel_start) / 1024,
        heap_used / 1024, heap_free_bytes() / 1024,
        frames_total, frames_used, frames_total - frames_used, page_faults_total);
    return CLAMP(n, max);
}

static int gen_uptime(char* b, int max) {
    int n = snprintf(b, max, "%d.%02d segundos (%d ticks)\n", ticks / TIMER_HZ, ticks % TIMER_HZ, ticks);
    return CLAMP(n, max);
}

static int gen_cpuinfo(char* b, int max) {
    u32 a, bx, c, d;
    char vendor[13];
    cpuid(0, &a, &bx, &c, &d);
    memcpy(vendor, &bx, 4); memcpy(vendor + 4, &d, 4); memcpy(vendor + 8, &c, 4);
    vendor[12] = 0;
    u32 maxleaf = a;
    cpuid(1, &a, &bx, &c, &d);
    int n = snprintf(b, max, "Fabricante:  %s\nFamilia: %d  Modelo: %d  Stepping: %d\n"
                             "Funciones:   %s%s%s%s\nCPUID max:   %d\n",
                     vendor, (a >> 8) & 0xF, (a >> 4) & 0xF, a & 0xF,
                     (d & 1) ? "fpu " : "", (d & (1 << 3)) ? "pse " : "",
                     (d & (1 << 6)) ? "pae " : "", (d & (1 << 9)) ? "apic " : "", maxleaf);
    return CLAMP(n, max);
}

static int gen_interrupts(char* b, int max) {
    int n = snprintf(b, max,
        " IRQ  Dispositivo            Interrupciones\n"
        "   0  Temporizador (PIT)     %d\n"
        "   1  Teclado PS/2           %d\n"
        "   4  Puerto serie COM1      %d\n"
        " Excepciones de CPU:         %d\n"
        " Fallos de página (#14):     %d\n"
        " Llamadas al sistema (0x80): %d\n"
        " Cambios de contexto:        %d\n",
        irq_counts[0], irq_counts[1], irq_counts[4], exception_count,
        page_faults_total, syscall_count, context_switches);
    return CLAMP(n, max);
}

static int gen_version(char* b, int max) {
    int n = snprintf(b, max, "MistiOS 1.0 i386 - Mini Sistema Operativo educativo (UNSA 2026-B)\n");
    return CLAMP(n, max);
}

void shell_register_procfs(void) {
    vfs_register_proc("procesos", gen_ps);
    vfs_register_proc("meminfo", gen_meminfo);
    vfs_register_proc("uptime", gen_uptime);
    vfs_register_proc("cpuinfo", gen_cpuinfo);
    vfs_register_proc("interrupts", gen_interrupts);
    vfs_register_proc("version", gen_version);
}

/* ------------------------------ Comandos --------------------------------- */
typedef void (*cmd_fn)(int argc, char** argv, const char* rest);
typedef struct { const char* name; cmd_fn fn; int cat; const char* usage; const char* help; } cmd_t;
static const char* categories[] = {
    "General", "Procesos", "Planificación", "Sincronización", "Memoria", "Archivos", "E/S"
};

static void cmd_help(int argc, char** argv, const char* rest);

static void cmd_clear(int argc, char** argv, const char* rest) { console_clear(); }

static void cmd_echo(int argc, char** argv, const char* rest) {
    char text[LINE_MAX];
    strlcpy(text, rest, sizeof(text));
    char* gt = strchr(text, '>');
    if (!gt) { kprintf("%s\n", text); return; }
    int append = (gt[1] == '>');
    char* file = gt + (append ? 2 : 1);
    while (*file == ' ') file++;
    *gt = 0;
    int l = strlen(text);
    while (l > 0 && text[l - 1] == ' ') text[--l] = 0;
    if (!*file) { print_err("echo", "falta el nombre del archivo"); return; }
    int n = vfs_lookup(cwd, file);
    if (n < 0) n = vfs_create(cwd, file, VN_FILE);
    if (n < 0) { print_err("echo", vfs_strerror(n)); return; }
    text[l] = '\n';
    int r = vfs_write(n, text, l + 1, append);
    if (r < 0) print_err("echo", vfs_strerror(r));
}

static void cmd_about(int argc, char** argv, const char* rest) {
    kprintc(C_LCYAN, "MistiOS 1.0");
    kprintf(" - Mini Sistema Operativo educativo para x86 (32 bits)\n");
    kprintf("Curso de Sistemas Operativos - UNSA - 2026-B\n");
    kprintf("Kernel monolítico en C y ensamblador. Arranca con su propio bootloader en QEMU.\n");
    kprintf("Componentes: boot, shell, procesos/PCB, planificación RR y prioridades,\n");
    kprintf("hilos, mutex y semáforos, paginación bajo demanda, E/S por interrupciones,\n");
    kprintf("VFS (ramfs + procfs), detección de deadlocks y algoritmo del banquero.\n");
}

static void cmd_uptime(int argc, char** argv, const char* rest) {
    u32 s = ticks / TIMER_HZ;
    u32 idle = threads[0].cpu_ticks, busy = ticks > idle ? ticks - idle : 0;
    kprintf("Encendido: %d:%02d:%02d (%d ticks). CPU ocupada: %d%%. Cambios de contexto: %d\n",
            s / 3600, (s / 60) % 60, s % 60, ticks, ticks ? busy * 100 / ticks : 0, context_switches);
}

static void cmd_date(int argc, char** argv, const char* rest) {
    rtc_time_t t;
    rtc_read(&t);
    kprintf("%02d/%02d/%d %02d:%02d:%02d (leído del reloj CMOS/RTC)\n",
            t.day, t.month, t.year, t.hour, t.min, t.sec);
}

static void cmd_history(int argc, char** argv, const char* rest) {
    for (int i = 0; i < hist_count; i++) kprintf("  %2d  %s\n", i + 1, history[i]);
}

static void cmd_teclado(int argc, char** argv, const char* rest) {
    if (argc < 2) { kprintf("Distribución actual: %s. Uso: teclado la|us\n", keyboard_layout()); return; }
    if (!keyboard_set_layout(argv[1])) { print_err("teclado", "use 'la' o 'us'"); return; }
    kprintf("Distribución de teclado: %s\n", keyboard_layout());
}

static void cmd_sleep(int argc, char** argv, const char* rest) {
    int ms;
    if (argc < 2 || !get_int(argv[1], &ms) || ms < 0) { print_err("sleep", "uso: sleep <ms>"); return; }
    sleep_ms(ms);
}

static void cmd_reboot(int argc, char** argv, const char* rest) {
    kprintf("Reiniciando...\n");
    while (inb(0x64) & 2) ;
    outb(0x64, 0xFE);
}

static void cmd_apagar(int argc, char** argv, const char* rest) {
    kprintc(C_YELLOW, "Apagando MistiOS. Hasta luego!\n");
    outw(0x604, 0x2000);       /* QEMU (ACPI) */
    outw(0xB004, 0x2000);      /* Bochs / QEMU antiguo */
    __asm__ volatile("cli");
    kprintf("Ya puede cerrar la ventana.\n");
    for (;;) cpu_hlt();
}

/* ---- Procesos ---- */
static void cmd_ps(int argc, char** argv, const char* rest) {
    int n = gen_ps(big, sizeof(big));
    console_write(big, n);
}

static void cmd_threads(int argc, char** argv, const char* rest) {
    kprintf("  TID  PID NOMBRE       ESTADO      PRIO CPU(ms) CAMBIOS ESPERA\n");
    u32 f = irq_save();
    for (int i = 0; i < MAX_THREADS; i++) {
        thread_t* t = &threads[i];
        if (t->state == T_UNUSED) continue;
        char wait[24] = "";
        if (t->state == T_BLOCKED && t->blocked_mutex) snprintf(wait, sizeof(wait), "mutex %s", t->blocked_mutex->name);
        else if (t->state == T_BLOCKED) snprintf(wait, sizeof(wait), "%s", t->wait_reason ? t->wait_reason : "");
        else if (t->state == T_SLEEPING) snprintf(wait, sizeof(wait), "%d ms", (t->wake_tick - ticks) * 10);
        kprintf("  %3d %4d %-12s %-11s %4d %7d %7d %s\n", t->tid, t->proc->pid, t->name,
                tstate_name(t), t->priority, t->cpu_ticks * 10, t->switches, wait);
    }
    irq_restore(f);
}

static void cmd_pcb(int argc, char** argv, const char* rest) {
    int pid;
    if (argc < 2 || !get_int(argv[1], &pid)) { print_err("pcb", "uso: pcb <pid>"); return; }
    process_t* p = process_get(pid);
    if (!p) { print_err("pcb", "no existe ese proceso"); return; }
    kprintc(C_YELLOW, "PCB del proceso %d\n", p->pid);
    kprintf("  Nombre: %s   PPID: %d   Estado: %s   Prioridad: %d\n", p->name, p->ppid, process_state_name(p), p->priority);
    kprintf("  Tipo: %s   Directorio de páginas (CR3): 0x%x\n", p->user ? "usuario" : "kernel",
            p->pd ? (u32)p->pd : (u32)kernel_pd_get());
    kprintf("  Memoria: %d páginas en uso (límite %d), %d fallos de página\n", p->pages_used, p->mem_limit_pages, p->page_faults);
    kprintf("  CPU usada: %d ms   Creado en el tick %d   Hilos: %d\n", p->cpu_ticks * 10, p->created_tick, p->nthreads);
    for (int i = 0; i < MAX_THREADS; i++) {
        thread_t* t = &threads[i];
        if (t->state == T_UNUSED || t->proc != p) continue;
        kprintc(C_LCYAN, "  TCB hilo %d (%s): %s, prioridad %d, pila 0x%x-0x%x\n", t->tid, t->name,
                tstate_name(t), t->priority, (u32)t->stack, (u32)t->stack + THREAD_STACK_SIZE);
        if (t == current) { kprintf("    (en ejecución: es el hilo que atiende este comando)\n"); continue; }
        if (!t->stack) continue;
        struct regs* r = (struct regs*)t->esp;
        kprintf("    Contexto guardado: EIP=0x%x ESP=0x%x EFLAGS=0x%x\n", r->eip, t->esp, r->eflags);
        kprintf("    EAX=0x%x EBX=0x%x ECX=0x%x EDX=0x%x\n", r->eax, r->ebx, r->ecx, r->edx);
    }
}

static const program_t* find_program(const char* name) {
    if (!strncmp(name, "/bin/", 5)) name += 5;
    for (int i = 0; i < program_count; i++)
        if (!strcmp(programs[i].name, name)) return &programs[i];
    return NULL;
}

static void cmd_progs(int argc, char** argv, const char* rest) {
    kprintf("Programas disponibles (run <programa> [argumento] [prioridad]):\n");
    for (int i = 0; i < program_count; i++)
        kprintf("  %-10s %s\n", programs[i].name, programs[i].desc);
}

static void cmd_run(int argc, char** argv, const char* rest) {
    if (argc < 2) { cmd_progs(argc, argv, rest); return; }
    const program_t* pr = find_program(argv[1]);
    if (!pr) { print_err("run", "programa no encontrado (ver 'progs')"); return; }
    int arg = pr->default_arg, prio = PRIO_DEFAULT;
    if (argc > 2 && !get_int(argv[2], &arg)) { print_err("run", "argumento inválido"); return; }
    if (argc > 3 && (!get_int(argv[3], &prio) || prio < PRIO_MIN || prio > PRIO_MAX)) {
        print_err("run", "prioridad inválida (1-10)");
        return;
    }
    process_t* p = process_create(pr->name, pr->fn, (void*)arg, prio, 1);
    if (!p) { print_err("run", "no se pudo crear el proceso (tabla llena o sin memoria)"); return; }
    kprintf("Proceso '%s' creado: PID %d, prioridad %d\n", pr->name, p->pid, prio);
    yield();
}

static void cmd_kill(int argc, char** argv, const char* rest) {
    int pid;
    if (argc < 2 || !get_int(argv[1], &pid)) { print_err("kill", "uso: kill <pid>"); return; }
    int r = process_kill(pid);
    if (r == -1) print_err("kill", "no existe ese proceso");
    else if (r == -2) print_err("kill", "no se puede terminar al kernel ni a la shell");
    else kprintf("Proceso %d terminado.\n", pid);
}

static void cmd_nice(int argc, char** argv, const char* rest) {
    int pid, prio;
    if (argc < 3 || !get_int(argv[1], &pid) || !get_int(argv[2], &prio) || prio < PRIO_MIN || prio > PRIO_MAX) {
        print_err("nice", "uso: nice <pid> <prioridad 1-10>");
        return;
    }
    if (process_set_priority(pid, prio) < 0) print_err("nice", "no existe ese proceso");
    else kprintf("Prioridad del proceso %d cambiada a %d\n", pid, prio);
}

/* ---- Planificacion ---- */
static void cmd_sched(int argc, char** argv, const char* rest) {
    if (argc >= 2 && !strcmp(argv[1], "rr")) sched_policy = POLICY_RR;
    else if (argc >= 2 && !strcmp(argv[1], "prio")) sched_policy = POLICY_PRIO;
    else if (argc >= 3 && !strcmp(argv[1], "quantum")) {
        int q;
        if (!get_int(argv[2], &q) || q < 1 || q > 100) { print_err("sched", "quantum entre 1 y 100 ticks"); return; }
        sched_quantum = q;
    } else if (argc >= 2) { print_err("sched", "uso: sched [rr | prio | quantum <ticks>]"); return; }
    kprintf("Política: %s | Quantum: %d ticks (%d ms) | Cambios de contexto: %d\n",
            sched_policy == POLICY_RR ? "Round Robin" : "Prioridades apropiativo",
            sched_quantum, sched_quantum * 10, context_switches);
}

static void cmd_simsched(int argc, char** argv, const char* rest) {
    int q = 2;
    if (argc >= 3) get_int(argv[2], &q);
    else if (argc == 2 && get_int(argv[1], &q)) { schedsim_run(NULL, q); return; }
    schedsim_run(argc >= 2 ? argv[1] : NULL, q);
}

static void cmd_bench(int argc, char** argv, const char* rest) {
    int s = 3;
    if (argc >= 2 && (!get_int(argv[1], &s) || s < 1 || s > 30)) { print_err("bench", "uso: bench [segundos 1-30]"); return; }
    demo_bench(s);
}

/* ---- Sincronizacion y deadlocks ---- */
static void cmd_race(int argc, char** argv, const char* rest) {
    int use_mutex = 0, iters = 1500000;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "mutex")) use_mutex = 1;
        else get_int(argv[i], &iters);
    }
    if (iters < 1 || iters > 5000000) iters = 1500000;
    demo_race(use_mutex, iters);
}

static void cmd_prodcons(int argc, char** argv, const char* rest) {
    int n = 8;
    if (argc >= 2) get_int(argv[1], &n);
    if (n < 1 || n > 50) n = 8;
    demo_prodcons(n);
}

static void cmd_deadlock(int argc, char** argv, const char* rest) {
    int n = 2;
    if (argc >= 2) get_int(argv[1], &n);
    demo_deadlock(n);
}

static void cmd_detect(int argc, char** argv, const char* rest) {
    if (argc >= 3 && !strcmp(argv[1], "auto")) {
        deadlock_auto = !strcmp(argv[2], "on");
        kprintf("Detección automática (demonio deadlockd): %s\n", deadlock_auto ? "ACTIVADA" : "desactivada");
        return;
    }
    thread_t* cycle[MAX_THREADS];
    int n;
    int found = deadlock_detect(1, cycle, &n);
    if (found) deadlocks_detected++;
    if (found && argc >= 2 && !strcmp(argv[1], "recover")) {
        deadlock_recover(cycle, n);
        sleep_ms(500);
        deadlock_detect(1, cycle, &n);
    } else if (found) {
        kprintf("Use 'detect recover' para eliminar una víctima y romper el ciclo.\n");
    }
}

static void cmd_banker(int argc, char** argv, const char* rest) {
    if (argc >= 2 && !strcmp(argv[1], "reset")) { banker_reset(); kprintf("Tabla restaurada.\n"); }
    if (argc >= 6 && !strcmp(argv[1], "req")) {
        int p, r[3];
        if (!get_int(argv[2], &p) || p < 0 || p > 4 || !get_int(argv[3], &r[0]) ||
            !get_int(argv[4], &r[1]) || !get_int(argv[5], &r[2])) {
            print_err("banker", "uso: banker req <proceso 0-4> <A> <B> <C>");
            return;
        }
        banker_request(p, r);
        return;
    }
    kprintc(C_YELLOW, "Algoritmo del banquero (evasión de deadlocks)\n");
    banker_show();
    banker_safety(1);
    kprintf("Pruebe: banker req 1 1 0 2  |  banker req 0 0 2 0  |  banker reset\n");
}

/* ---- Memoria ---- */
static void cmd_mem(int argc, char** argv, const char* rest) {
    u32 cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));
    u32 ksize = (u32)__kernel_end - (u32)__kernel_start;
    kprintc(C_YELLOW, "Memoria física\n");
    kprintf("  Total:            %d MB\n", mem_total_bytes / (1024 * 1024));
    kprintf("  Kernel:           0x%x - 0x%x (%d KB)\n", (u32)__kernel_start, (u32)__kernel_end, ksize / 1024);
    kprintf("  Heap del kernel:  0x%x - 0x%x: usado %d KB, libre %d KB, %d bloques\n",
            KHEAP_START, KHEAP_END, heap_used / 1024, heap_free_bytes() / 1024, heap_block_count());
    kprintf("  Marcos de 4 KB:   %d en total, %d usados, %d libres\n",
            frames_total, frames_used, frames_total - frames_used);
    kprintc(C_YELLOW, "Paginación\n");
    kprintf("  Activa (CR0.PG = 1), 2 niveles, páginas de 4 KB. CR3 actual = 0x%x\n", cr3);
    kprintf("  Fallos de página atendidos: %d\n", page_faults_total);
    if (argc >= 2 && !strcmp(argv[1], "mapa")) {
        kprintf("  Mapa de los primeros 512 marcos desde 4 MB (# usado, . libre):\n");
        for (int r = 0; r < 8; r++) {
            kprintf("  ");
            for (int c = 0; c < 64; c++) kprintf("%c", frame_is_used(frames_first + r * 64 + c) ? '#' : '.');
            kprintf("\n");
        }
    } else {
        kprintf("  ('mem mapa' muestra el mapa de bits de marcos)\n");
    }
}

static void cmd_vmap(int argc, char** argv, const char* rest) {
    int pid;
    u32 va;
    if (argc < 3 || !get_int(argv[1], &pid) || !parse_uint(argv[2], &va)) {
        print_err("vmap", "uso: vmap <pid> <dirección>  (ej: vmap 5 0x40000000)");
        return;
    }
    process_t* p = process_get(pid);
    if (!p) { print_err("vmap", "no existe ese proceso"); return; }
    u32* pd = p->pd ? p->pd : kernel_pd_get();
    u32 pa = 0, pde, pte;
    int ok = vmm_translate(pd, va, &pa, &pde, &pte);
    kprintf("Traducción de 0x%08x en el proceso %d (directorio en 0x%x)\n", va, pid, (u32)pd);
    kprintf("  Índice directorio = %d, índice tabla = %d, desplazamiento = 0x%x\n",
            va >> 22, (va >> 12) & 0x3FF, va & 0xFFF);
    kprintf("  PDE[%d] = 0x%08x %s\n", va >> 22, pde, (pde & 1) ? "(presente)" : "(NO presente)");
    if (pde & 1) kprintf("  PTE[%d] = 0x%08x %s\n", (va >> 12) & 0x3FF, pte, (pte & 1) ? "(presente)" : "(NO presente)");
    if (ok) kprintc(C_LGREEN, "  Dirección física = 0x%08x\n", pa);
    else kprintc(C_YELLOW, "  No mapeada: un acceso provocaría un fallo de página.\n");
}

static void cmd_pages(int argc, char** argv, const char* rest) {
    int pid;
    if (argc < 2 || !get_int(argv[1], &pid)) { print_err("pages", "uso: pages <pid>"); return; }
    process_t* p = process_get(pid);
    if (!p) { print_err("pages", "no existe ese proceso"); return; }
    if (!p->pd) { kprintf("El proceso %d usa el espacio del kernel (mapeo identidad).\n", pid); return; }
    kprintf("Páginas privadas del proceso %d (%s):\n", pid, p->name);
    int shown = 0;
    for (int i = USER_BASE >> 22; i < 1024 && shown < 20; i++) {
        if (!(p->pd[i] & 1)) continue;
        u32* pt = (u32*)(p->pd[i] & ~0xFFF);
        for (int j = 0; j < 1024 && shown < 20; j++)
            if (pt[j] & 1) {
                kprintf("  virtual 0x%08x -> marco físico 0x%08x\n", (i << 22) | (j << 12), pt[j] & ~0xFFF);
                shown++;
            }
    }
    if (!shown) kprintf("  (ninguna: aún no ha accedido a su memoria)\n");
    kprintf("Total: %d páginas, %d fallos de página\n", p->pages_used, p->page_faults);
}

static void cmd_heap(int argc, char** argv, const char* rest) {
    kprintf("Heap del kernel: usado %d bytes, libre %d bytes, %d bloques, %d asignaciones, %d liberaciones\n",
            heap_used, heap_free_bytes(), heap_block_count(), heap_allocs, heap_frees);
    if (argc >= 2 && !strcmp(argv[1], "test")) {
        void* a = kmalloc(1000);
        void* b = kmalloc(2000);
        void* c = kmalloc(3000);
        kprintf("  kmalloc: a=0x%x (1000 B)  b=0x%x (2000 B)  c=0x%x (3000 B) -> %d bloques\n",
                (u32)a, (u32)b, (u32)c, heap_block_count());
        kfree(b);
        kprintf("  kfree(b): hueco libre en medio -> %d bloques\n", heap_block_count());
        void* d = kmalloc(500);
        kprintf("  kmalloc(500) = 0x%x (first-fit reutiliza el hueco de b)\n", (u32)d);
        kfree(a); kfree(c); kfree(d);
        kprintf("  kfree(a, c, d): los bloques libres se fusionan -> %d bloques\n", heap_block_count());
    }
}

/* ---- Archivos ---- */
static void cmd_pwd(int argc, char** argv, const char* rest) {
    char path[128];
    vfs_path(cwd, path, sizeof(path));
    kprintf("%s\n", path);
}

static void cmd_ls(int argc, char** argv, const char* rest) {
    int dir = argc >= 2 ? vfs_lookup(cwd, argv[1]) : cwd;
    if (dir < 0) { print_err("ls", vfs_strerror(dir)); return; }
    if (vnodes[dir].type != VN_DIR) { kprintf("%s  %d bytes\n", vnodes[dir].name, vnodes[dir].size); return; }
    int count = 0;
    for (int c = vnodes[dir].child; c >= 0; c = vnodes[c].sibling, count++) {
        vnode_t* v = &vnodes[c];
        if (v->type == VN_DIR) kprintc(C_LBLUE, "  %-20s", v->name), kprintf(" <DIR>\n");
        else if (v->type == VN_PROC) kprintc(C_LCYAN, "  %-20s", v->name), kprintf(" (virtual)\n");
        else kprintf("  %-20s %d bytes\n", v->name, v->size);
    }
    if (!count) kprintf("  (vacío)\n");
}

static void cmd_cd(int argc, char** argv, const char* rest) {
    int n = vfs_lookup(cwd, argc >= 2 ? argv[1] : "/");
    if (n < 0) { print_err("cd", vfs_strerror(n)); return; }
    if (vnodes[n].type != VN_DIR) { print_err("cd", vfs_strerror(VFS_ENOTDIR)); return; }
    cwd = n;
}

static void cmd_mkdir(int argc, char** argv, const char* rest) {
    if (argc < 2) { print_err("mkdir", "uso: mkdir <directorio>"); return; }
    int r = vfs_create(cwd, argv[1], VN_DIR);
    if (r < 0) print_err("mkdir", vfs_strerror(r));
}

static void cmd_touch(int argc, char** argv, const char* rest) {
    if (argc < 2) { print_err("touch", "uso: touch <archivo>"); return; }
    int n = vfs_lookup(cwd, argv[1]);
    if (n >= 0) { vnodes[n].mtime = ticks; return; }
    int r = vfs_create(cwd, argv[1], VN_FILE);
    if (r < 0) print_err("touch", vfs_strerror(r));
}

static void cmd_cat(int argc, char** argv, const char* rest) {
    if (argc < 2) { print_err("cat", "uso: cat <archivo>"); return; }
    for (int i = 1; i < argc; i++) {
        int n = vfs_lookup(cwd, argv[i]);
        if (n < 0) { print_err(argv[i], vfs_strerror(n)); continue; }
        int len = vfs_read(n, big, sizeof(big));
        if (len < 0) { print_err(argv[i], vfs_strerror(len)); continue; }
        console_write(big, len);
        if (len > 0 && big[len - 1] != '\n') kprintf("\n");
    }
}

static void cmd_write(int argc, char** argv, const char* rest) {
    if (argc < 3) { print_err("write", "uso: write <archivo> <texto...>"); return; }
    const char* text = rest;
    while (*text && *text != ' ') text++;      /* saltar el nombre del archivo */
    while (*text == ' ') text++;
    int n = vfs_lookup(cwd, argv[1]);
    if (n < 0) n = vfs_create(cwd, argv[1], VN_FILE);
    if (n < 0) { print_err("write", vfs_strerror(n)); return; }
    char buf[LINE_MAX + 1];
    int l = snprintf(buf, sizeof(buf), "%s\n", text);
    int r = vfs_write(n, buf, l, 0);
    if (r < 0) print_err("write", vfs_strerror(r));
    else kprintf("%d bytes escritos en %s\n", r, argv[1]);
}

static void cmd_rm(int argc, char** argv, const char* rest) {
    if (argc < 2) { print_err("rm", "uso: rm <archivo | directorio vacío>"); return; }
    int r = vfs_remove(cwd, argv[1]);
    if (r < 0) print_err("rm", vfs_strerror(r));
}

static void cmd_mv(int argc, char** argv, const char* rest) {
    if (argc < 3) { print_err("mv", "uso: mv <origen> <destino>"); return; }
    int r = vfs_move(cwd, argv[1], argv[2]);
    if (r < 0) print_err("mv", vfs_strerror(r));
}

static void cmd_cp(int argc, char** argv, const char* rest) {
    if (argc < 3) { print_err("cp", "uso: cp <origen> <destino>"); return; }
    int s = vfs_lookup(cwd, argv[1]);
    if (s < 0) { print_err("cp", vfs_strerror(s)); return; }
    int len = vfs_read(s, big, sizeof(big));
    if (len < 0) { print_err("cp", vfs_strerror(len)); return; }
    int d = vfs_lookup(cwd, argv[2]);
    if (d >= 0 && vnodes[d].type == VN_DIR) {
        char path[128];
        snprintf(path, sizeof(path), "%s/%s", argv[2], vnodes[s].name);
        d = vfs_create(cwd, path, VN_FILE);
    } else if (d < 0) {
        d = vfs_create(cwd, argv[2], VN_FILE);
    }
    if (d < 0) { print_err("cp", vfs_strerror(d)); return; }
    int r = vfs_write(d, big, len, 0);
    if (r < 0) print_err("cp", vfs_strerror(r));
}

static void cmd_stat(int argc, char** argv, const char* rest) {
    if (argc < 2) { print_err("stat", "uso: stat <ruta>"); return; }
    int n = vfs_lookup(cwd, argv[1]);
    if (n < 0) { print_err("stat", vfs_strerror(n)); return; }
    vnode_t* v = &vnodes[n];
    char path[128];
    vfs_path(n, path, sizeof(path));
    const char* type = v->type == VN_DIR ? "directorio" : v->type == VN_PROC ? "virtual (procfs)" : "archivo regular (ramfs)";
    kprintf("  Ruta:    %s\n  Inodo:   %d\n  Tipo:    %s\n  Tamaño:  %d bytes (capacidad %d)\n",
            path, n, type, v->size, v->cap);
    kprintf("  Padre:   inodo %d\n  Creado:  %d.%02d s   Modificado: %d.%02d s (desde el arranque)\n",
            v->parent, v->ctime / 100, v->ctime % 100, v->mtime / 100, v->mtime % 100);
}

static void tree_rec(int n, int depth) {
    for (int c = vnodes[n].child; c >= 0; c = vnodes[c].sibling) {
        kprintf("  ");
        for (int i = 0; i < depth; i++) kprintf("|   ");
        kprintf("|-- ");
        if (vnodes[c].type == VN_DIR) kprintc(C_LBLUE, "%s/\n", vnodes[c].name);
        else kprintf("%s\n", vnodes[c].name);
        if (vnodes[c].type == VN_DIR && depth < 8) tree_rec(c, depth + 1);
    }
}

static void cmd_tree(int argc, char** argv, const char* rest) {
    int n = argc >= 2 ? vfs_lookup(cwd, argv[1]) : cwd;
    if (n < 0) { print_err("tree", vfs_strerror(n)); return; }
    char path[128];
    vfs_path(n, path, sizeof(path));
    kprintc(C_LBLUE, "  %s\n", path);
    tree_rec(n, 0);
}

static void cmd_df(int argc, char** argv, const char* rest) {
    int nodes;
    u32 bytes;
    vfs_stats(&nodes, &bytes);
    kprintf("Sistema de archivos   Inodos usados   Inodos libres   Datos\n");
    kprintf("ramfs + procfs        %13d   %13d   %d bytes\n", nodes, VFS_MAX_NODES - nodes, bytes);
}

/* ---- E/S ---- */
static void cmd_irq(int argc, char** argv, const char* rest) {
    int n = gen_interrupts(big, sizeof(big));
    console_write(big, n);
    kprintf(" Caracteres recibidos (teclado/serie): %d\n", tty_chars_in);
}

static const cmd_t commands[] = {
    { "help",     cmd_help,     0, "help [comando]",           "Muestra la ayuda" },
    { "clear",    cmd_clear,    0, "clear",                    "Limpia la pantalla" },
    { "echo",     cmd_echo,     0, "echo <texto> [> archivo]", "Imprime texto o lo guarda en un archivo (> o >>)" },
    { "about",    cmd_about,    0, "about",                    "Información del sistema" },
    { "uptime",   cmd_uptime,   0, "uptime",                   "Tiempo encendido y uso de CPU" },
    { "history",  cmd_history,  0, "history",                  "Historial de comandos (flechas arriba/abajo)" },
    { "teclado",  cmd_teclado,  0, "teclado [la|us]",          "Cambia la distribución del teclado" },
    { "sleep",    cmd_sleep,    0, "sleep <ms>",               "La shell duerme <ms> milisegundos" },
    { "reboot",   cmd_reboot,   0, "reboot",                   "Reinicia la máquina" },
    { "apagar",   cmd_apagar,   0, "apagar",                   "Apaga la máquina virtual" },
    { "ps",       cmd_ps,       1, "ps",                       "Lista los procesos (PCB)" },
    { "threads",  cmd_threads,  1, "threads",                  "Lista los hilos (TCB) y en qué esperan" },
    { "pcb",      cmd_pcb,      1, "pcb <pid>",                "Muestra el PCB completo y el contexto guardado" },
    { "progs",    cmd_progs,    1, "progs",                    "Lista los programas ejecutables" },
    { "run",      cmd_run,      1, "run <prog> [arg] [prio]",  "Crea un proceso nuevo" },
    { "kill",     cmd_kill,     1, "kill <pid>",               "Termina un proceso" },
    { "nice",     cmd_nice,     1, "nice <pid> <prio>",        "Cambia la prioridad (1-10)" },
    { "sched",    cmd_sched,    2, "sched [rr|prio|quantum n]", "Política del planificador real" },
    { "simsched", cmd_simsched, 2, "simsched [alg] [quantum]", "Simula FCFS, SJF, SRTF, prioridad y RR" },
    { "bench",    cmd_bench,    2, "bench [segundos]",         "Experimento: reparto de CPU entre 3 procesos" },
    { "race",     cmd_race,     3, "race [mutex] [n]",         "Condición de carrera sin/con mutex" },
    { "prodcons", cmd_prodcons, 3, "prodcons [n]",             "Productor-consumidor con semáforos" },
    { "deadlock", cmd_deadlock, 3, "deadlock [n]",             "Provoca un deadlock con n hilos (2-5)" },
    { "detect",   cmd_detect,   3, "detect [recover|auto on|off]", "Detecta (y resuelve) deadlocks" },
    { "banker",   cmd_banker,   3, "banker [req p a b c|reset]", "Algoritmo del banquero" },
    { "mem",      cmd_mem,      4, "mem [mapa]",               "Estado de la memoria física y paginación" },
    { "vmap",     cmd_vmap,     4, "vmap <pid> <dir>",         "Traduce una dirección virtual a física" },
    { "pages",    cmd_pages,    4, "pages <pid>",              "Páginas mapeadas de un proceso" },
    { "heap",     cmd_heap,     4, "heap [test]",              "Estado del heap del kernel (kmalloc)" },
    { "ls",       cmd_ls,       5, "ls [ruta]",                "Lista un directorio" },
    { "cd",       cmd_cd,       5, "cd [ruta]",                "Cambia de directorio" },
    { "pwd",      cmd_pwd,      5, "pwd",                      "Directorio actual" },
    { "mkdir",    cmd_mkdir,    5, "mkdir <dir>",              "Crea un directorio" },
    { "touch",    cmd_touch,    5, "touch <archivo>",          "Crea un archivo vacío" },
    { "cat",      cmd_cat,      5, "cat <archivo...>",         "Muestra el contenido de archivos" },
    { "write",    cmd_write,    5, "write <archivo> <texto>",  "Escribe texto en un archivo" },
    { "rm",       cmd_rm,       5, "rm <ruta>",                "Borra un archivo o directorio vacío" },
    { "mv",       cmd_mv,       5, "mv <origen> <destino>",    "Mueve o renombra" },
    { "cp",       cmd_cp,       5, "cp <origen> <destino>",    "Copia un archivo" },
    { "stat",     cmd_stat,     5, "stat <ruta>",              "Información del inodo" },
    { "tree",     cmd_tree,     5, "tree [ruta]",              "Árbol de directorios" },
    { "df",       cmd_df,       5, "df",                       "Uso del sistema de archivos" },
    { "irq",      cmd_irq,      6, "irq",                      "Interrupciones por dispositivo" },
    { "date",     cmd_date,     6, "date",                     "Fecha y hora del reloj RTC" },
    { NULL, NULL, 0, NULL, NULL }
};

static void cmd_help(int argc, char** argv, const char* rest) {
    if (argc >= 2) {
        for (const cmd_t* c = commands; c->name; c++)
            if (!strcmp(c->name, argv[1])) {
                kprintc(C_YELLOW, "%s", c->usage);
                kprintf("\n  %s\n", c->help);
                return;
            }
        print_err("help", "comando desconocido");
        return;
    }
    kprintc(C_WHITE, "Comandos de MistiOS (help <comando> para más detalles)\n");
    for (int cat = 0; cat < 7; cat++) {
        kprintc(C_YELLOW, "  %-15s", categories[cat]);
        int col = 17;
        for (const cmd_t* c = commands; c->name; c++) {
            if (c->cat != cat) continue;
            int l = strlen(c->name) + 1;
            if (col + l > 79) { kprintf("\n                 "); col = 17; }
            kprintf("%s ", c->name);
            col += l;
        }
        kprintf("\n");
    }
    kprintf("Programas para 'run': ");
    for (int i = 0; i < program_count; i++) kprintf("%s ", programs[i].name);
    kprintf("\n");
}

/* --------------------------- Lectura de lineas --------------------------- */
static void prompt(void) {
    char path[128];
    vfs_path(cwd, path, sizeof(path));
    kprintc(C_LGREEN, "misti");
    kprintf(":");
    kprintc(C_LBLUE, "%s", path);
    kprintf("$ ");
}

static void erase_line(int len) {
    while (len-- > 0) kprintf("\b \b");
}

static void readline(char* buf) {
    int len = 0, hpos = hist_count;
    buf[0] = 0;
    for (;;) {
        int c = tty_getc();
        if (c == '\n') { kprintf("\n"); buf[len] = 0; return; }
        if (c == '\b') { if (len > 0) { len--; kprintf("\b \b"); } continue; }
        if (c == KEY_UP || c == KEY_DOWN) {
            if (c == KEY_UP && hpos > 0) hpos--;
            else if (c == KEY_DOWN && hpos < hist_count) hpos++;
            else continue;
            erase_line(len);
            if (hpos < hist_count) strlcpy(buf, history[hpos], LINE_MAX);
            else buf[0] = 0;
            len = strlen(buf);
            kprintf("%s", buf);
            continue;
        }
        if (c == 12) { buf[len] = 0; console_clear(); prompt(); kprintf("%s", buf); continue; }  /* Ctrl+L */
        if (c < 32 || c > 126) continue;
        if (len < LINE_MAX - 1) {
            buf[len++] = (char)c;
            char s[2] = { (char)c, 0 };
            kprintf("%s", s);
        }
    }
}

static void add_history(const char* line) {
    if (hist_count && !strcmp(history[hist_count - 1], line)) return;
    if (hist_count == HIST_MAX) {
        for (int i = 1; i < HIST_MAX; i++) strlcpy(history[i - 1], history[i], LINE_MAX);
        hist_count--;
    }
    strlcpy(history[hist_count++], line, LINE_MAX);
}

static int tokenize(char* s, char** argv) {
    int argc = 0;
    while (*s && argc < MAX_ARGS) {
        while (*s == ' ') s++;
        if (!*s) break;
        if (*s == '"') {
            argv[argc++] = ++s;
            while (*s && *s != '"') s++;
        } else {
            argv[argc++] = s;
            while (*s && *s != ' ') s++;
        }
        if (*s) *s++ = 0;
    }
    return argc;
}

static void execute(const char* line) {
    char copy[LINE_MAX];
    char* argv[MAX_ARGS];
    strlcpy(copy, line, sizeof(copy));
    int argc = tokenize(copy, argv);
    if (!argc) return;
    const char* rest = line;
    while (*rest == ' ') rest++;
    while (*rest && *rest != ' ') rest++;
    while (*rest == ' ') rest++;
    for (const cmd_t* c = commands; c->name; c++)
        if (!strcmp(c->name, argv[0])) { c->fn(argc, argv, rest); return; }
    if (find_program(argv[0])) {                   /* atajo: escribir el programa directamente */
        char* nargv[MAX_ARGS + 1];
        nargv[0] = "run";
        for (int i = 0; i < argc && i < MAX_ARGS; i++) nargv[i + 1] = argv[i];
        cmd_run(argc + 1, nargv, rest);
        return;
    }
    kprintc(C_LRED, "%s: comando no encontrado. ", argv[0]);
    kprintf("Escriba 'help' para ver los comandos.\n");
}

void shell_main(void* arg) {
    (void)arg;
    char line[LINE_MAX];
    int motd = vfs_lookup(0, "/etc/motd");
    if (motd >= 0) {
        int n = vfs_read(motd, big, sizeof(big));
        kprintc(C_LCYAN, "\n");
        console_write_color(COLOR(C_LCYAN, C_BLACK), big, n);
    }
    kprintf("Escriba 'help' para ver los comandos. Teclado: %s\n\n", keyboard_layout());
    for (;;) {
        prompt();
        readline(line);
        int i = 0;
        while (line[i] == ' ') i++;
        if (!line[i]) continue;
        add_history(line + i);
        execute(line + i);
    }
}
