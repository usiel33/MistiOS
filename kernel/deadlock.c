/* =============================================================================
 *  MistiOS - Interbloqueos (deadlocks)
 *
 *  1) DETECCION con el grafo de espera (wait-for graph):
 *     nodo = hilo; arista Ti -> Tj si Ti esta bloqueado esperando un mutex que
 *     posee Tj. Hay deadlock si y solo si el grafo tiene un CICLO.
 *     Como cada hilo espera a lo sumo un mutex, basta seguir la cadena de
 *     aristas desde cada hilo bloqueado.
 *  2) RECUPERACION: se elige una victima del ciclo (menor prioridad; si
 *     empatan, la mas reciente) y se termina; sus mutex se liberan y los
 *     demas hilos pueden continuar.
 *  3) EVASION: algoritmo del banquero (Dijkstra) sobre una tabla de recursos.
 * ===========================================================================*/
#include "deadlock.h"
#include "sync.h"
#include "io.h"
#include "lib.h"
#include "console.h"

int deadlock_auto;
u32 deadlocks_detected, deadlocks_resolved;

int deadlock_detect(int verbose, thread_t** cycle, int* ncycle) {
    u32 f = irq_save();
    int found = 0, edges = 0;
    *ncycle = 0;

    if (verbose) {
        kprintc(C_YELLOW, "Grafo de espera (Ti --[mutex]--> Tj : Ti espera a Tj)\n");
        for (int i = 0; i < MAX_THREADS; i++) {
            thread_t* t = &threads[i];
            if (t->state != T_BLOCKED || !t->blocked_mutex || !t->blocked_mutex->owner) continue;
            thread_t* o = t->blocked_mutex->owner;
            kprintf("  T%d (%s) --[%s]--> T%d (%s)\n", t->tid, t->name,
                    t->blocked_mutex->name, o->tid, o->name);
            edges++;
        }
        if (!edges) kprintf("  (sin aristas: ningun hilo espera un mutex ocupado)\n");
    }

    for (int i = 0; i < MAX_THREADS && !found; i++) {
        thread_t* start = &threads[i];
        if (start->state != T_BLOCKED || !start->blocked_mutex) continue;
        thread_t* path[MAX_THREADS];
        int n = 0;
        thread_t* cur = start;
        while (n < MAX_THREADS) {
            path[n++] = cur;
            mutex_t* m = cur->blocked_mutex;
            if (!m || !m->owner || cur->state != T_BLOCKED) break;
            thread_t* nxt = m->owner;
            if (nxt == start) {                         /* volvimos al inicio: ciclo */
                found = 1;
                for (int k = 0; k < n; k++) cycle[k] = path[k];
                *ncycle = n;
                break;
            }
            int seen = 0;
            for (int k = 0; k < n; k++) if (path[k] == nxt) seen = 1;
            if (seen) break;                            /* ciclo que no incluye a start */
            cur = nxt;
        }
    }
    irq_restore(f);

    if (verbose) {
        if (found) {
            kprintc(C_LRED, "DEADLOCK detectado! Ciclo: ");
            for (int k = 0; k < *ncycle; k++) kprintf("T%d -> ", cycle[k]->tid);
            kprintf("T%d\n", cycle[0]->tid);
        } else {
            kprintc(C_LGREEN, "No hay deadlock (el grafo de espera no tiene ciclos).\n");
        }
    }
    return found;
}

void deadlock_recover(thread_t** cycle, int n) {
    if (n <= 0) return;
    thread_t* victim = cycle[0];
    for (int i = 1; i < n; i++) {
        thread_t* t = cycle[i];
        if (t->priority < victim->priority ||
            (t->priority == victim->priority && t->tid > victim->tid)) victim = t;
    }
    kprintc(C_YELLOW, "Recuperacion: se termina a la victima T%d (%s, prioridad %d);"
                      " sus mutex se liberan.\n", victim->tid, victim->name, victim->priority);
    thread_kill(victim);
    deadlocks_resolved++;
}

/* Demonio del kernel: revisa el grafo cada segundo */
void deadlockd(void* arg) {
    (void)arg;
    thread_t* cycle[MAX_THREADS];
    int n;
    for (;;) {
        sleep_ms(1000);
        if (!deadlock_auto) continue;
        if (deadlock_detect(0, cycle, &n)) {
            deadlocks_detected++;
            kprintc(C_LRED, "\n[deadlockd] Deadlock detectado en un ciclo de %d hilos: ", n);
            for (int k = 0; k < n; k++) kprintf("T%d -> ", cycle[k]->tid);
            kprintf("T%d\n", cycle[0]->tid);
            deadlock_recover(cycle, n);
        }
    }
}

/* ------------------------- Algoritmo del banquero ------------------------ */
#define BP 5   /* procesos */
#define BR 3   /* tipos de recurso */
static int avail[BR], maxm[BP][BR], alloc[BP][BR];

void banker_reset(void) {
    /* Ejemplo clasico (Silberschatz): recursos A=10, B=5, C=7 */
    static const int a0[BR] = { 3, 3, 2 };
    static const int m0[BP][BR] = { {7,5,3}, {3,2,2}, {9,0,2}, {2,2,2}, {4,3,3} };
    static const int al0[BP][BR] = { {0,1,0}, {2,0,0}, {3,0,2}, {2,1,1}, {0,0,2} };
    memcpy(avail, a0, sizeof(avail));
    memcpy(maxm, m0, sizeof(maxm));
    memcpy(alloc, al0, sizeof(alloc));
}

void banker_show(void) {
    kprintc(C_YELLOW, "       Asignado   Maximo    Necesita\n");
    kprintf("        A  B  C   A  B  C   A  B  C\n");
    for (int i = 0; i < BP; i++) {
        kprintf("  P%d  ", i);
        for (int j = 0; j < BR; j++) kprintf("%3d", alloc[i][j]);
        kprintf("  ");
        for (int j = 0; j < BR; j++) kprintf("%3d", maxm[i][j]);
        kprintf("  ");
        for (int j = 0; j < BR; j++) kprintf("%3d", maxm[i][j] - alloc[i][j]);
        kprintf("\n");
    }
    kprintf("  Disponible: A=%d B=%d C=%d\n", avail[0], avail[1], avail[2]);
}

int banker_safety(int verbose) {
    int work[BR], finish[BP] = { 0 }, seq[BP], ns = 0;
    memcpy(work, avail, sizeof(work));
    int progress = 1;
    while (progress) {
        progress = 0;
        for (int i = 0; i < BP; i++) {
            if (finish[i]) continue;
            int ok = 1;
            for (int j = 0; j < BR; j++) if (maxm[i][j] - alloc[i][j] > work[j]) ok = 0;
            if (!ok) continue;
            for (int j = 0; j < BR; j++) work[j] += alloc[i][j];
            finish[i] = 1;
            seq[ns++] = i;
            progress = 1;
            if (verbose)
                kprintf("  P%d puede terminar -> libera recursos, Trabajo = (%d,%d,%d)\n",
                        i, work[0], work[1], work[2]);
        }
    }
    int safe = (ns == BP);
    if (verbose) {
        if (safe) {
            kprintc(C_LGREEN, "Estado SEGURO. Secuencia segura: <");
            for (int k = 0; k < ns; k++) kprintc(C_LGREEN, "P%d%s", seq[k], k < ns - 1 ? ", " : "");
            kprintc(C_LGREEN, ">\n");
        } else {
            kprintc(C_LRED, "Estado INSEGURO: no existe secuencia segura (posible deadlock).\n");
        }
    }
    return safe;
}

void banker_request(int p, int* req) {
    kprintf("Solicitud de P%d: (%d,%d,%d)\n", p, req[0], req[1], req[2]);
    for (int j = 0; j < BR; j++)
        if (req[j] > maxm[p][j] - alloc[p][j]) {
            kprintc(C_LRED, "Rechazada: excede la necesidad maxima declarada de P%d.\n", p);
            return;
        }
    for (int j = 0; j < BR; j++)
        if (req[j] > avail[j]) {
            kprintc(C_YELLOW, "P%d debe ESPERAR: no hay recursos disponibles suficientes.\n", p);
            return;
        }
    for (int j = 0; j < BR; j++) { avail[j] -= req[j]; alloc[p][j] += req[j]; }   /* simular */
    if (banker_safety(1)) {
        kprintc(C_LGREEN, "Solicitud CONCEDIDA (el sistema queda en estado seguro).\n");
    } else {
        for (int j = 0; j < BR; j++) { avail[j] += req[j]; alloc[p][j] -= req[j]; } /* revertir */
        kprintc(C_LRED, "Solicitud DENEGADA: dejaria al sistema en estado inseguro.\n");
    }
}
