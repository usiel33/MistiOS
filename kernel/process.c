/* =============================================================================
 *  MistiOS - Procesos, hilos y planificacion de CPU
 *
 *  - Un PROCESO (PCB) agrupa recursos: PID, espacio de direcciones (directorio
 *    de paginas), memoria usada, prioridad, estadisticas.
 *  - Un HILO (TCB) es la unidad que se ejecuta: tiene su pila y su contexto de
 *    CPU. Los hilos de un mismo proceso comparten el espacio de direcciones.
 *  - Planificador APROPIATIVO: el reloj (PIT, 100 Hz) interrumpe al hilo
 *    actual; cuando se agota su quantum se elige otro hilo:
 *        * Round Robin (RR): turno circular entre hilos listos.
 *        * Prioridades: siempre el hilo listo de mayor prioridad (1..10);
 *          entre iguales, Round Robin. Un hilo de mayor prioridad que se
 *          vuelve listo desaloja al actual.
 *  - Estados: LISTO -> EJECUTANDO -> (BLOQUEADO | DURMIENDO) -> LISTO ... -> TERMINADO
 * ===========================================================================*/
#include "process.h"
#include "io.h"
#include "lib.h"
#include "console.h"
#include "memory.h"
#include "timer.h"
#include "sync.h"

thread_t threads[MAX_THREADS];
process_t procs[MAX_PROCS];
thread_t* current;
policy_t sched_policy = POLICY_RR;
u32 sched_quantum = 5;                 /* ticks de 10 ms -> 50 ms */
u32 context_switches;

static thread_t* idle_thread;
static u32* current_pd;
static int next_pid = 1, next_tid = 1;

/* ------------------------------ Colas de espera -------------------------- */
void waitq_push(waitq_t* q, thread_t* t) {
    t->next_waiter = NULL;
    t->waitq = q;
    if (!q->head) { q->head = t; return; }
    thread_t* c = q->head;
    while (c->next_waiter) c = c->next_waiter;
    c->next_waiter = t;
}

thread_t* waitq_pop(waitq_t* q) {
    thread_t* t = q->head;
    if (t) { q->head = t->next_waiter; t->next_waiter = NULL; t->waitq = NULL; }
    return t;
}

void waitq_remove(waitq_t* q, thread_t* t) {
    thread_t** pp = &q->head;
    while (*pp) {
        if (*pp == t) { *pp = t->next_waiter; t->next_waiter = NULL; t->waitq = NULL; return; }
        pp = &(*pp)->next_waiter;
    }
}

/* ------------------------------ Creacion --------------------------------- */
static void thread_trampoline(void) {
    current->entry(current->arg);
    thread_exit();
}

thread_t* thread_create(process_t* p, const char* name, void (*fn)(void*), void* arg, int prio) {
    u32 f = irq_save();
    thread_t* t = NULL;
    for (int i = 1; i < MAX_THREADS; i++)
        if (threads[i].state == T_UNUSED) { t = &threads[i]; break; }
    if (!t) { irq_restore(f); return NULL; }
    u8* stack = kmalloc(THREAD_STACK_SIZE);
    if (!stack) { irq_restore(f); return NULL; }

    memset(t, 0, sizeof(*t));
    t->tid = next_tid++;
    t->proc = p;
    strlcpy(t->name, name, sizeof(t->name));
    t->stack = stack;
    t->priority = prio;
    t->entry = fn;
    t->arg = arg;
    t->created_tick = ticks;

    /* Pila inicial que simula una interrupcion: al "regresar" de ella con
     * iret, el hilo comienza a ejecutarse en thread_trampoline. */
    u32* sp = (u32*)(stack + THREAD_STACK_SIZE);
    *--sp = 0x202;                     /* EFLAGS (IF = 1: interrupciones activas) */
    *--sp = 0x08;                      /* CS */
    *--sp = (u32)thread_trampoline;    /* EIP */
    *--sp = 0;                         /* codigo de error */
    *--sp = 0;                         /* numero de interrupcion */
    for (int i = 0; i < 8; i++) *--sp = 0;   /* registros generales (pusha) */
    for (int i = 0; i < 4; i++) *--sp = 0x10; /* ds, es, fs, gs */
    t->esp = (u32)sp;

    p->nthreads++;
    t->state = T_READY;
    irq_restore(f);
    return t;
}

process_t* process_create(const char* name, void (*fn)(void*), void* arg, int prio, int user) {
    u32 f = irq_save();
    process_t* p = NULL;
    for (int i = 1; i < MAX_PROCS; i++)
        if (procs[i].state == P_UNUSED) { p = &procs[i]; break; }
    if (!p) { irq_restore(f); return NULL; }
    memset(p, 0, sizeof(*p));
    p->pid = next_pid++;
    p->ppid = current ? current->proc->pid : 0;
    strlcpy(p->name, name, sizeof(p->name));
    p->priority = prio;
    p->user = user;
    p->created_tick = ticks;
    p->mem_limit_pages = 64;           /* 256 KB de memoria privada maxima */
    if (user) {
        p->pd = vmm_create_space();
        if (!p->pd) { irq_restore(f); return NULL; }
    }
    p->state = P_ACTIVE;
    if (!thread_create(p, name, fn, arg, prio)) {
        if (p->pd) vmm_destroy_space(p->pd);
        p->state = P_UNUSED;
        irq_restore(f);
        return NULL;
    }
    irq_restore(f);
    return p;
}

process_t* process_get(int pid) {
    for (int i = 0; i < MAX_PROCS; i++)
        if (procs[i].state != P_UNUSED && procs[i].pid == pid) return &procs[i];
    return NULL;
}

thread_t* thread_get(int tid) {
    for (int i = 0; i < MAX_THREADS; i++)
        if (threads[i].state != T_UNUSED && threads[i].tid == tid) return &threads[i];
    return NULL;
}

/* ---------------------------- Terminacion -------------------------------- */
void thread_terminate(thread_t* t) {
    if (t->state == T_UNUSED || t->state == T_TERMINATED) return;
    if (t->waitq) waitq_remove(t->waitq, t);
    t->blocked_mutex = NULL;
    while (t->nowned > 0) mutex_force_release(t->owned[t->nowned - 1], t);
    t->state = T_TERMINATED;
}

void process_terminate_all(process_t* p) {
    for (int i = 0; i < MAX_THREADS; i++)
        if (threads[i].state != T_UNUSED && threads[i].proc == p) thread_terminate(&threads[i]);
}

void thread_kill(thread_t* t) {
    u32 f = irq_save();
    thread_terminate(t);
    irq_restore(f);
    if (t == current) yield();
}

int process_kill(int pid) {
    if (pid <= 1) return -2;           /* no se puede matar al kernel ni a la shell */
    u32 f = irq_save();
    process_t* p = process_get(pid);
    if (!p) { irq_restore(f); return -1; }
    process_terminate_all(p);
    int self = (current->proc == p);
    irq_restore(f);
    if (self) yield();
    return 0;
}

int process_set_priority(int pid, int prio) {
    process_t* p = process_get(pid);
    if (!p) return -1;
    u32 f = irq_save();
    p->priority = prio;
    for (int i = 0; i < MAX_THREADS; i++)
        if (threads[i].state != T_UNUSED && threads[i].proc == p) threads[i].priority = prio;
    irq_restore(f);
    return 0;
}

/* Libera los recursos de hilos terminados (no el que se acaba de dejar) */
static void reap(thread_t* prev) {
    for (int i = 1; i < MAX_THREADS; i++) {
        thread_t* t = &threads[i];
        if (t->state != T_TERMINATED || t == prev || t == current) continue;
        process_t* p = t->proc;
        kfree(t->stack);
        t->state = T_UNUSED;
        if (--p->nthreads <= 0) {
            if (p->pd) { vmm_destroy_space(p->pd); p->pd = NULL; }
            p->state = P_UNUSED;
        }
    }
}

/* ----------------------------- Planificador ------------------------------ */
static thread_t* pick_next(void) {
    int start = current ? (int)(current - threads) : 0;
    thread_t* best = NULL;
    for (int i = 1; i <= MAX_THREADS; i++) {
        thread_t* t = &threads[(start + i) % MAX_THREADS];
        if (t->state != T_READY || t == idle_thread) continue;
        if (sched_policy == POLICY_RR) return t;      /* siguiente en la ronda */
        if (!best || t->priority > best->priority) best = t;
    }
    return best ? best : idle_thread;
}

/* Guarda el contexto del hilo actual y devuelve el del siguiente hilo */
u32 schedule(struct regs* r) {
    thread_t* prev = current;
    prev->esp = (u32)r;
    if (prev->state == T_RUNNING) prev->state = T_READY;

    thread_t* next = pick_next();
    if (next != prev) { context_switches++; next->switches++; }
    next->state = T_RUNNING;
    next->quantum_left = sched_quantum;

    u32* pd = next->proc->pd ? next->proc->pd : kernel_pd_get();
    if (pd != current_pd) { load_cr3(pd); current_pd = pd; }   /* cambia el espacio de direcciones */
    current = next;
    reap(prev);
    return next->esp;
}

/* Se ejecuta en cada interrupcion del reloj */
u32 sched_tick(struct regs* r) {
    if (!current) return (u32)r;
    for (int i = 0; i < MAX_THREADS; i++)            /* despertar hilos dormidos */
        if (threads[i].state == T_SLEEPING && (i32)(ticks - threads[i].wake_tick) >= 0)
            threads[i].state = T_READY;

    current->cpu_ticks++;
    current->proc->cpu_ticks++;
    if (current == idle_thread) return schedule(r);

    if (current->quantum_left) current->quantum_left--;
    if (current->quantum_left == 0) return schedule(r);          /* quantum agotado */

    if (sched_policy == POLICY_PRIO)                            /* desalojo por prioridad */
        for (int i = 0; i < MAX_THREADS; i++)
            if (threads[i].state == T_READY && threads[i].priority > current->priority)
                return schedule(r);
    return (u32)r;
}

/* ---------------------------- Llamadas al sistema ------------------------ */
u32 syscall_dispatch(struct regs* r) {
    switch (r->eax) {
    case SYS_YIELD:
        return schedule(r);
    case SYS_WRITE:
        console_write((const char*)r->ebx, (int)r->ecx);
        r->eax = r->ecx;
        return (u32)r;
    case SYS_SLEEP: {
        u32 t = r->ebx / (1000 / TIMER_HZ);
        current->wake_tick = ticks + (t ? t : 1);
        current->state = T_SLEEPING;
        return schedule(r);
    }
    case SYS_EXIT:
        thread_terminate(current);
        return schedule(r);
    case SYS_GETPID:
        r->eax = current->proc->pid;
        return (u32)r;
    case SYS_GETTID:
        r->eax = current->tid;
        return (u32)r;
    }
    r->eax = (u32)-1;
    return (u32)r;
}

void yield(void)          { syscall0(SYS_YIELD); }
void sleep_ms(u32 ms)     { syscall2(SYS_SLEEP, ms, 0); }
void thread_exit(void)    { syscall0(SYS_EXIT); for (;;) ; }

void block_current(const char* reason) {
    current->state = T_BLOCKED;
    current->wait_reason = reason;
    yield();
}

void thread_wake(thread_t* t) {
    if (t->state == T_BLOCKED) t->state = T_READY;
}

const char* tstate_name(thread_t* t) {
    switch (t->state) {
    case T_READY:      return t->switches == 0 ? "NUEVO" : "LISTO";
    case T_RUNNING:    return "EJECUTANDO";
    case T_BLOCKED:    return "BLOQUEADO";
    case T_SLEEPING:   return "DURMIENDO";
    case T_TERMINATED: return "TERMINADO";
    default:           return "-";
    }
}

/* El estado del proceso se deriva del de sus hilos */
const char* process_state_name(process_t* p) {
    int run = 0, ready = 0, blocked = 0, sleeping = 0, alive = 0;
    for (int i = 0; i < MAX_THREADS; i++) {
        thread_t* t = &threads[i];
        if (t->state == T_UNUSED || t->proc != p) continue;
        if (t->state == T_RUNNING) run++;
        else if (t->state == T_READY) ready++;
        else if (t->state == T_BLOCKED) blocked++;
        else if (t->state == T_SLEEPING) sleeping++;
        if (t->state != T_TERMINATED) alive++;
    }
    if (run) return "EJECUTANDO";
    if (ready) return "LISTO";
    if (blocked) return "BLOQUEADO";
    if (sleeping) return "DURMIENDO";
    return alive ? "?" : "TERMINADO";
}

void sched_init(void) {
    /* Proceso 0 "kernel": contiene el hilo ocioso (idle) y los demonios */
    process_t* k = &procs[0];
    memset(k, 0, sizeof(*k));
    k->pid = 0;
    strlcpy(k->name, "kernel", sizeof(k->name));
    k->state = P_ACTIVE;
    k->nthreads = 1;

    idle_thread = &threads[0];
    memset(idle_thread, 0, sizeof(*idle_thread));
    idle_thread->tid = 0;
    idle_thread->proc = k;
    strlcpy(idle_thread->name, "idle", sizeof(idle_thread->name));
    idle_thread->state = T_RUNNING;
    idle_thread->switches = 1;
    current = idle_thread;
    current_pd = kernel_pd_get();
}

/* El flujo de arranque se convierte en el hilo ocioso */
void sched_start(void) {
    __asm__ volatile("sti");
    for (;;) cpu_hlt();
}
