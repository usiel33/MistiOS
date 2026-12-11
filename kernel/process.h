/* MistiOS - procesos (PCB), hilos (TCB), planificador y llamadas al sistema */
#ifndef PROCESS_H
#define PROCESS_H
#include "types.h"
#include "interrupts.h"

#define MAX_PROCS         32
#define MAX_THREADS       64
#define THREAD_STACK_SIZE 16384
#define MAX_OWNED         8
#define PRIO_MIN          1
#define PRIO_MAX          10
#define PRIO_DEFAULT      5

typedef enum { T_UNUSED = 0, T_READY, T_RUNNING, T_BLOCKED, T_SLEEPING, T_TERMINATED } tstate_t;
typedef enum { P_UNUSED = 0, P_ACTIVE } pstate_t;
typedef enum { POLICY_RR = 0, POLICY_PRIO } policy_t;

struct process;
struct mutex;
struct waitq;

/* TCB: bloque de control de hilo (la unidad que se planifica) */
typedef struct thread {
    int tid;
    tstate_t state;
    struct process* proc;            /* proceso al que pertenece */
    char name[16];
    u32 esp;                         /* contexto guardado (apunta a struct regs) */
    u8* stack;                       /* pila del hilo (kmalloc) */
    int priority;                    /* 1 (baja) .. 10 (alta) */
    u32 quantum_left;
    u32 cpu_ticks, created_tick, wake_tick, switches;
    void (*entry)(void*);
    void* arg;
    struct thread* next_waiter;      /* enlace en colas de espera */
    struct waitq* waitq;             /* cola en la que esta bloqueado */
    const char* wait_reason;
    struct mutex* blocked_mutex;     /* para el grafo de espera (deadlocks) */
    struct mutex* owned[MAX_OWNED];  /* mutex que posee */
    int nowned;
} thread_t;

/* PCB: bloque de control de proceso */
typedef struct process {
    int pid, ppid;
    pstate_t state;
    char name[16];
    int user;                        /* 1 = proceso de usuario con espacio propio */
    u32* pd;                         /* directorio de paginas (NULL = el del kernel) */
    u32 mem_limit_pages, pages_used, page_faults;
    int nthreads;
    int priority;
    u32 cpu_ticks, created_tick;
} process_t;

typedef struct waitq { thread_t* head; } waitq_t;

extern thread_t threads[MAX_THREADS];
extern process_t procs[MAX_PROCS];
extern thread_t* current;
extern policy_t sched_policy;
extern u32 sched_quantum;
extern u32 context_switches;

void sched_init(void);
void sched_start(void) __attribute__((noreturn));

process_t* process_create(const char* name, void (*fn)(void*), void* arg, int prio, int user);
thread_t*  thread_create(process_t* p, const char* name, void (*fn)(void*), void* arg, int prio);
process_t* process_get(int pid);
thread_t*  thread_get(int tid);
int  process_kill(int pid);             /* 0 = ok, <0 = error */
void process_terminate_all(process_t* p);  /* con interrupciones deshabilitadas */
void thread_kill(thread_t* t);
void thread_terminate(thread_t* t);     /* con interrupciones deshabilitadas */
int  process_set_priority(int pid, int prio);
const char* tstate_name(thread_t* t);
const char* process_state_name(process_t* p);

void yield(void);
void sleep_ms(u32 ms);
void thread_exit(void) __attribute__((noreturn));
void block_current(const char* reason); /* llamar con interrupciones deshabilitadas */
void thread_wake(thread_t* t);

void      waitq_push(waitq_t* q, thread_t* t);
thread_t* waitq_pop(waitq_t* q);
void      waitq_remove(waitq_t* q, thread_t* t);

u32 schedule(struct regs* r);
u32 sched_tick(struct regs* r);
u32 syscall_dispatch(struct regs* r);

/* ----------------------- Llamadas al sistema (int 0x80) ------------------ */
enum { SYS_YIELD = 0, SYS_WRITE, SYS_SLEEP, SYS_EXIT, SYS_GETPID, SYS_GETTID };

static inline u32 syscall0(u32 n) {
    u32 r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(n) : "memory");
    return r;
}
static inline u32 syscall2(u32 n, u32 a, u32 b) {
    u32 r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b) : "memory");
    return r;
}

#endif
