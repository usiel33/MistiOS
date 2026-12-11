/* =============================================================================
 *  MistiOS - Programas que se ejecutan como procesos y demostraciones de
 *  hilos, sincronizacion, deadlocks y planificacion.
 *  Los programas escriben en pantalla mediante la llamada al sistema
 *  SYS_WRITE (int 0x80), como lo haria un programa de usuario.
 * ===========================================================================*/
#include "programs.h"
#include "process.h"
#include "sync.h"
#include "memory.h"
#include "timer.h"
#include "lib.h"
#include "console.h"
#include "io.h"

void uprintf(const char* fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > (int)sizeof(buf) - 1) n = sizeof(buf) - 1;
    syscall2(SYS_WRITE, (u32)buf, n);
}

static int my_pid(void) { return (int)syscall0(SYS_GETPID); }

/* ------------------------------- Programas ------------------------------- */
static void prog_hola(void* arg) {
    (void)arg;
    uprintf("[pid %d] Hola desde un proceso de MistiOS! (tid %d)\n", my_pid(), syscall0(SYS_GETTID));
}

static void prog_contador(void* arg) {
    int n = (int)arg;
    for (int i = 1; i <= n; i++) {
        uprintf("[pid %d contador] %d/%d\n", my_pid(), i, n);
        sleep_ms(1000);
    }
    uprintf("[pid %d contador] terminado\n", my_pid());
}

static void prog_cpu(void* arg) {
    int secs = (int)arg;
    u32 end = ticks + secs * TIMER_HZ, primes = 0;
    for (u32 n = 2; (i32)(ticks - end) < 0; n++) {      /* trabajo intensivo de CPU */
        int prime = 1;
        for (u32 d = 2; d * d <= n; d++) if (n % d == 0) { prime = 0; break; }
        primes += prime;
    }
    uprintf("[pid %d cpu] %d primos calculados en %d s (uso de CPU: %d ticks)\n",
            my_pid(), primes, secs, current->cpu_ticks);
}

static void prog_memtest(void* arg) {
    int pages = (int)arg;
    process_t* p = current->proc;
    uprintf("[pid %d memtest] Region privada en 0x%x (limite %d paginas)\n",
            p->pid, USER_BASE, p->mem_limit_pages);
    for (int i = 0; i < pages; i++) {
        volatile u32* ptr = (u32*)(USER_BASE + i * PAGE_SIZE);
        u32 before = p->page_faults;
        *ptr = 0xCAFE0000 + i;                 /* primer acceso -> fallo de pagina */
        u32 phys = 0;
        vmm_translate(p->pd, (u32)ptr, &phys, NULL, NULL);
        uprintf("  pag %d: 0x%x -> fisica 0x%x %s\n", i, (u32)ptr, phys,
                p->page_faults > before ? "(fallo de pagina: marco asignado)" : "");
        sleep_ms(100);
    }
    uprintf("[pid %d memtest] fallos de pagina: %d, paginas en uso: %d\n",
            p->pid, p->page_faults, p->pages_used);
    sleep_ms(20000);                           /* permanece vivo 20 s para inspeccionarlo */
}

static void prog_segv(void* arg) {
    (void)arg;
    process_t* p = current->proc;
    u32 bad = USER_BASE + p->mem_limit_pages * PAGE_SIZE;   /* fuera de su region */
    uprintf("[pid %d segv] Escribiendo en 0x%x (fuera de mi region)...\n", p->pid, bad);
    *(volatile u32*)bad = 1;
    uprintf("[pid %d segv] ERROR: esta linea no deberia imprimirse\n", p->pid);
}

static volatile u32* shared_area;
static void hilo_worker(void* arg) {
    int id = (int)arg;
    for (int i = 0; i < 3; i++) {
        shared_area[id]++;                      /* memoria COMPARTIDA del proceso */
        uprintf("  [tid %d] hilo %d escribe en 0x%x (iteracion %d)\n",
                current->tid, id, (u32)&shared_area[id], i + 1);
        sleep_ms(150);
    }
}

static void prog_hilos(void* arg) {
    int n = (int)arg;
    if (n < 2) n = 2;
    if (n > 4) n = 4;
    process_t* p = current->proc;
    shared_area = (u32*)USER_BASE;
    uprintf("[pid %d hilos] Creando %d hilos que comparten el espacio de direcciones\n", p->pid, n);
    for (int i = 1; i < n; i++) {
        char name[16];
        snprintf(name, sizeof(name), "hilo%d", i);
        thread_create(p, name, hilo_worker, (void*)i, p->priority);
    }
    hilo_worker((void*)0);
    sleep_ms(300);
    u32 phys = 0;
    vmm_translate(p->pd, USER_BASE, &phys, NULL, NULL);
    uprintf("[pid %d hilos] Todos los hilos usaron la misma pagina fisica 0x%x\n", p->pid, phys);
}

const program_t programs[] = {
    { "hola",     prog_hola,     "imprime un saludo y termina",                   0 },
    { "contador", prog_contador, "cuenta cada segundo [n veces]",                 10 },
    { "cpu",      prog_cpu,      "proceso intensivo en CPU [segundos]",           5 },
    { "memtest",  prog_memtest,  "paginacion bajo demanda [paginas]",             6 },
    { "segv",     prog_segv,     "acceso ilegal a memoria (el kernel lo termina)", 0 },
    { "hilos",    prog_hilos,    "proceso con varios hilos [2-4]",                3 },
};
const int program_count = sizeof(programs) / sizeof(programs[0]);

/* ---------------------- Demostracion: condicion de carrera ----------------
 * Dos hilos incrementan un contador compartido. contador++ NO es atomico:
 * leer -> sumar -> escribir. Si el reloj interrumpe en medio, se pierden
 * incrementos. Con un mutex la seccion critica es exclusiva. */
static volatile int race_counter;
static int race_iters, race_use_mutex;
static mutex_t race_mtx;
static semaphore_t race_done;

static void race_worker(void* arg) {
    (void)arg;
    for (int i = 0; i < race_iters; i++) {
        if (race_use_mutex) mutex_lock(&race_mtx);
        int tmp = race_counter;                           /* leer  */
        for (volatile int d = 0; d < 30; d++) ;           /* (ventana critica) */
        race_counter = tmp + 1;                           /* escribir */
        if (race_use_mutex) mutex_unlock(&race_mtx);
    }
    sem_signal(&race_done);
}

void demo_race(int use_mutex, int iters) {
    race_counter = 0;
    race_iters = iters;
    race_use_mutex = use_mutex;
    mutex_init(&race_mtx, "race_mtx");
    sem_init(&race_done, "race_done", 0);
    kprintf("2 hilos incrementan un contador compartido %d veces cada uno %s\n",
            iters, use_mutex ? "CON mutex" : "SIN sincronización");
    u32 t0 = ticks, sw0 = context_switches;
    process_t* p = process_create("race", race_worker, NULL, PRIO_DEFAULT, 0);
    if (!p) { kprintf("No se pudo crear el proceso\n"); return; }
    thread_create(p, "race2", race_worker, NULL, PRIO_DEFAULT);
    sem_wait(&race_done);
    sem_wait(&race_done);
    int expected = iters * 2;
    kprintf("  Esperado: %d   Obtenido: %d   ", expected, race_counter);
    if (race_counter == expected) kprintc(C_LGREEN, "CORRECTO\n");
    else kprintc(C_LRED, "INCORRECTO (%d incrementos perdidos)\n", expected - race_counter);
    kprintf("  Tiempo: %d ms, cambios de contexto: %d, contención del mutex: %d\n",
            (ticks - t0) * 10, context_switches - sw0, use_mutex ? (int)race_mtx.contentions : 0);
}

/* -------------------- Demostracion: productor-consumidor ------------------ */
#define PC_SIZE 4
static int pc_buf[PC_SIZE], pc_in, pc_out, pc_items, pc_count;
static semaphore_t pc_empty, pc_full, pc_done;
static mutex_t pc_mtx;

static void producer(void* arg) {
    (void)arg;
    for (int i = 1; i <= pc_items; i++) {
        int item = i * 10;
        if (pc_empty.count == 0) kprintc(C_DGRAY, "  [Productor] buffer lleno -> se bloquea\n");
        sem_wait(&pc_empty);
        mutex_lock(&pc_mtx);
        pc_buf[pc_in] = item;
        pc_in = (pc_in + 1) % PC_SIZE;
        pc_count++;
        kprintc(C_LCYAN, "  [Productor] produce %3d   buffer: %d/%d\n", item, pc_count, PC_SIZE);
        mutex_unlock(&pc_mtx);
        sem_signal(&pc_full);
        sleep_ms(60);
    }
    sem_signal(&pc_done);
}

static void consumer(void* arg) {
    (void)arg;
    for (int i = 1; i <= pc_items; i++) {
        if (pc_full.count == 0) kprintc(C_DGRAY, "  [Consumidor] buffer vacío -> se bloquea\n");
        sem_wait(&pc_full);
        mutex_lock(&pc_mtx);
        int item = pc_buf[pc_out];
        pc_out = (pc_out + 1) % PC_SIZE;
        pc_count--;
        kprintc(C_YELLOW, "  [Consumidor] consume %3d  buffer: %d/%d\n", item, pc_count, PC_SIZE);
        mutex_unlock(&pc_mtx);
        sem_signal(&pc_empty);
        sleep_ms(i <= pc_items / 2 ? 200 : 20);     /* lento al inicio, rapido al final */
    }
    sem_signal(&pc_done);
}

void demo_prodcons(int items) {
    pc_in = pc_out = pc_count = 0;
    pc_items = items;
    sem_init(&pc_empty, "vacios", PC_SIZE);
    sem_init(&pc_full, "llenos", 0);
    sem_init(&pc_done, "fin", 0);
    mutex_init(&pc_mtx, "buffer_mtx");
    kprintf("Buffer acotado de %d posiciones. Semáforos: vacíos=%d, llenos=0 + mutex\n", PC_SIZE, PC_SIZE);
    process_t* p = process_create("prodcons", producer, NULL, PRIO_DEFAULT, 0);
    if (!p) return;
    thread_create(p, "consumidor", consumer, NULL, PRIO_DEFAULT);
    sem_wait(&pc_done);
    sem_wait(&pc_done);
    kprintc(C_LGREEN, "Productor-consumidor terminado: %d producidos, %d consumidos, buffer final %d\n",
            items, items, pc_count);
}

/* -------------------- Demostracion: deadlock (espera circular) ------------
 * El hilo i toma R[i] y luego R[(i+1) % n]. Si todos toman el primero antes
 * de pedir el segundo, se cumple la espera circular -> deadlock. */
#define DL_MAX 5
static mutex_t dl_res[DL_MAX];
static int dl_n;

static void dl_worker(void* arg) {
    int i = (int)arg;
    mutex_t* a = &dl_res[i];
    mutex_t* b = &dl_res[(i + 1) % dl_n];
    mutex_lock(a);
    kprintf("  [T%d] tomó %s\n", current->tid, a->name);
    sleep_ms(200);
    kprintf("  [T%d] espera %s...\n", current->tid, b->name);
    mutex_lock(b);
    kprintc(C_LGREEN, "  [T%d] obtuvo %s y %s -> trabaja y termina\n", current->tid, a->name, b->name);
    sleep_ms(100);
    mutex_unlock(b);
    mutex_unlock(a);
}

void demo_deadlock(int n) {
    if (n < 2) n = 2;
    if (n > DL_MAX) n = DL_MAX;
    for (int i = 0; i < n; i++)
        if (dl_res[i].owner || dl_res[i].q.head) {
            kprintf("Hay una demostración de deadlock activa. Usa 'detect recover' primero.\n");
            return;
        }
    dl_n = n;
    for (int i = 0; i < n; i++) {
        char name[16];
        snprintf(name, sizeof(name), "R%d", i + 1);
        mutex_init(&dl_res[i], name);
    }
    process_t* p = process_create("deadlock", dl_worker, (void*)0, PRIO_DEFAULT, 0);
    if (!p) return;
    for (int i = 1; i < n; i++) {
        char name[16];
        snprintf(name, sizeof(name), "dl_hilo%d", i);
        thread_create(p, name, dl_worker, (void*)i, PRIO_DEFAULT - (i % 2));
    }
    kprintf("Proceso %d con %d hilos: cada hilo toma un recurso y pide el del siguiente.\n", p->pid, n);
    sleep_ms(400);
    kprintf("Usa 'detect' para ver el grafo de espera y 'detect recover' para resolverlo.\n");
}

/* --------------------- Experimento: planificador real -------------------- */
static volatile int bench_stop;
static void bench_worker(void* arg) {
    (void)arg;
    while (!bench_stop) for (volatile int i = 0; i < 1000; i++) ;
}

void demo_bench(int secs) {
    static const int prios[3] = { 2, 5, 8 };
    static const char* names[3] = { "cpu_baja", "cpu_media", "cpu_alta" };
    process_t* ps[3];
    bench_stop = 0;
    kprintf("3 procesos de CPU durante %d s. Política: %s, quantum: %d ticks\n",
            secs, sched_policy == POLICY_RR ? "Round Robin" : "Prioridades", sched_quantum);
    u32 sw0 = context_switches;
    for (int i = 0; i < 3; i++) ps[i] = process_create(names[i], bench_worker, NULL, prios[i], 0);
    sleep_ms(secs * 1000);
    u32 c[3], total = 0;
    for (int i = 0; i < 3; i++) { c[i] = ps[i] ? ps[i]->cpu_ticks : 0; total += c[i]; }
    u32 sw = context_switches - sw0;
    bench_stop = 1;
    if (!total) total = 1;
    kprintf("  Proceso     Prio  Ticks CPU   %%CPU\n");
    for (int i = 0; i < 3; i++) {
        u32 pct = c[i] * 100 / total;
        kprintf("  %-10s  %4d  %9d  %4d%%  ", names[i], prios[i], c[i], pct);
        for (u32 k = 0; k < pct / 4; k++) kprintf("#");
        kprintf("\n");
    }
    kprintf("  Cambios de contexto: %d\n", sw);
    sleep_ms(100);
}
