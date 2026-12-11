/* =============================================================================
 *  MistiOS - Simulador de planificacion de CPU
 *  Compara FCFS, SJF, SRTF, Prioridades y Round Robin sobre la misma carga
 *  de trabajo; dibuja el diagrama de Gantt y calcula los tiempos de espera,
 *  retorno (turnaround) y respuesta.
 * ===========================================================================*/
#include "schedsim.h"
#include "lib.h"
#include "console.h"

#define NJ 5
#define MAX_SEGS 64

typedef struct { const char* name; int arrival, burst, prio; } job_t;
/* Carga de trabajo de ejemplo. Prioridad: mayor numero = mayor prioridad */
static const job_t jobs[NJ] = {
    { "P1", 0, 8, 2 },
    { "P2", 1, 4, 4 },
    { "P3", 2, 9, 1 },
    { "P4", 3, 5, 3 },
    { "P5", 4, 2, 5 },
};

typedef struct { int job, start, end; } seg_t;
typedef struct {
    seg_t segs[MAX_SEGS];
    int nsegs;
    int finish[NJ], first[NJ];
    int switches;
} result_t;

static void add_seg(result_t* r, int job, int t) {
    if (r->nsegs && r->segs[r->nsegs - 1].job == job && r->segs[r->nsegs - 1].end == t) {
        r->segs[r->nsegs - 1].end = t + 1;
        return;
    }
    if (r->nsegs < MAX_SEGS) {
        r->segs[r->nsegs].job = job;
        r->segs[r->nsegs].start = t;
        r->segs[r->nsegs].end = t + 1;
        r->nsegs++;
    }
    if (job >= 0 && r->first[job] < 0) r->first[job] = t;
}

/* Simulacion paso a paso (1 unidad de tiempo). mode: 0 FCFS, 1 SJF, 2 SRTF, 3 PRIO */
static void simulate(int mode, result_t* r) {
    int rem[NJ], done = 0, t = 0, running = -1;
    memset(r, 0, sizeof(*r));
    for (int i = 0; i < NJ; i++) { rem[i] = jobs[i].burst; r->first[i] = -1; }
    while (done < NJ) {
        int preemptive = (mode == 2);
        if (running < 0 || preemptive) {
            int best = -1;
            for (int i = 0; i < NJ; i++) {
                if (rem[i] == 0 || jobs[i].arrival > t) continue;
                if (best < 0) { best = i; continue; }
                int better = 0;
                if (mode == 0) better = jobs[i].arrival < jobs[best].arrival;
                else if (mode == 1) better = jobs[i].burst < jobs[best].burst;
                else if (mode == 2) better = rem[i] < rem[best];
                else better = jobs[i].prio > jobs[best].prio;
                if (better) best = i;
            }
            if (running >= 0 && best != running) r->switches++;
            running = best;
        }
        add_seg(r, running, t);
        if (running >= 0 && --rem[running] == 0) {
            r->finish[running] = t + 1;
            done++;
            running = -1;
            r->switches++;
        }
        t++;
    }
}

static void simulate_rr(int q, result_t* r) {
    int rem[NJ], queue[64], qh = 0, qt = 0, added[NJ] = { 0 }, done = 0, t = 0;
    memset(r, 0, sizeof(*r));
    for (int i = 0; i < NJ; i++) { rem[i] = jobs[i].burst; r->first[i] = -1; }
#define ENQ_ARRIVALS() for (int i = 0; i < NJ; i++) \
        if (!added[i] && jobs[i].arrival <= t) { queue[qt++ % 64] = i; added[i] = 1; }
    ENQ_ARRIVALS();
    while (done < NJ) {
        if (qh == qt) { add_seg(r, -1, t); t++; ENQ_ARRIVALS(); continue; }
        int j = queue[qh++ % 64];
        int slice = rem[j] < q ? rem[j] : q;
        for (int k = 0; k < slice; k++) { add_seg(r, j, t); t++; ENQ_ARRIVALS(); }
        rem[j] -= slice;
        r->switches++;
        if (rem[j] == 0) { r->finish[j] = t; done++; }
        else queue[qt++ % 64] = j;     /* vuelve al final de la cola */
    }
#undef ENQ_ARRIVALS
}

static void print_gantt(result_t* r) {
    char top[160], bot[160];
    int pos = 0;
    memset(bot, ' ', sizeof(bot));
    for (int s = 0; s < r->nsegs && pos < 150; s++) {
        int len = r->segs[s].end - r->segs[s].start;
        int w = len < 2 ? 2 : len;
        const char* label = r->segs[s].job >= 0 ? jobs[r->segs[s].job].name : "--";
        char num[8];
        int nl = snprintf(num, sizeof(num), "%d", r->segs[s].start);
        for (int k = 0; k < nl && pos + k < 150; k++) bot[pos + k] = num[k];
        top[pos++] = '|';
        for (int k = 0; k < w; k++) top[pos++] = k < 2 ? label[k] : ' ';
    }
    top[pos] = '|';
    char num[8];
    int nl = snprintf(num, sizeof(num), "%d", r->segs[r->nsegs - 1].end);
    for (int k = 0; k < nl; k++) bot[pos + k] = num[k];
    top[pos + 1] = 0;
    bot[pos + nl] = 0;
    kprintf(" %s\n %s\n", top, bot);
}

static void averages(result_t* r, int* wait100, int* tat100, int* resp100) {
    int w = 0, ta = 0, rs = 0;
    for (int i = 0; i < NJ; i++) {
        int tat = r->finish[i] - jobs[i].arrival;
        ta += tat;
        w += tat - jobs[i].burst;
        rs += r->first[i] - jobs[i].arrival;
    }
    *wait100 = w * 100 / NJ;
    *tat100 = ta * 100 / NJ;
    *resp100 = rs * 100 / NJ;
}

static void run_one(int idx, int q, result_t* r) {
    if (idx == 4) simulate_rr(q, r);
    else simulate(idx, r);
}

static const char* names[5] = { "FCFS", "SJF", "SRTF", "Prioridad", "Round Robin" };
static const char* keys[5]  = { "fcfs", "sjf", "srtf", "prio", "rr" };

void schedsim_run(const char* alg, int q) {
    if (q <= 0) q = 2;
    result_t r;
    if (!alg) {
        kprintc(C_YELLOW, "Carga de trabajo (prioridad: mayor número = más prioridad)\n");
        kprintf("  Proceso  Llegada  Ráfaga  Prioridad\n");
        for (int i = 0; i < NJ; i++)
            kprintf("  %-7s  %7d  %6d  %9d\n", jobs[i].name, jobs[i].arrival, jobs[i].burst, jobs[i].prio);
        kprintc(C_YELLOW, "\nComparación de algoritmos (RR con quantum = %d)\n", q);
        kprintf("  Algoritmo     Espera prom.  Retorno prom.  Respuesta prom.  Cambios\n");
        int best = 0, bestw = 1 << 30;
        for (int a = 0; a < 5; a++) {
            run_one(a, q, &r);
            int w, t, rs;
            averages(&r, &w, &t, &rs);
            if (w < bestw) { bestw = w; best = a; }
            kprintf("  %-12s  %6d.%02d      %6d.%02d       %6d.%02d       %4d\n", names[a],
                    w / 100, w % 100, t / 100, t % 100, rs / 100, rs % 100, r.switches);
        }
        kprintc(C_LGREEN, "  -> Menor tiempo de espera promedio: %s\n", names[best]);
        kprintf("  Detalle con Gantt: simsched <fcfs|sjf|srtf|prio|rr> [quantum]\n");
        return;
    }
    int a = -1;
    for (int i = 0; i < 5; i++) if (!strcmp(alg, keys[i])) a = i;
    if (a < 0) { kprintf("Algoritmo desconocido: %s\n", alg); return; }
    run_one(a, q, &r);
    if (a == 4) kprintc(C_YELLOW, "Round Robin (quantum = %d) - Diagrama de Gantt\n", q);
    else kprintc(C_YELLOW, "%s - Diagrama de Gantt\n", names[a]);
    print_gantt(&r);
    kprintf("\n  Proceso  Llegada  Ráfaga  Fin  Retorno  Espera  Respuesta\n");
    for (int i = 0; i < NJ; i++) {
        int tat = r.finish[i] - jobs[i].arrival;
        kprintf("  %-7s  %7d  %6d  %3d  %7d  %6d  %9d\n", jobs[i].name, jobs[i].arrival,
                jobs[i].burst, r.finish[i], tat, tat - jobs[i].burst, r.first[i] - jobs[i].arrival);
    }
    int w, t, rs;
    averages(&r, &w, &t, &rs);
    kprintc(C_LGREEN, "  Promedios -> espera: %d.%02d  retorno: %d.%02d  respuesta: %d.%02d\n",
            w / 100, w % 100, t / 100, t % 100, rs / 100, rs % 100);
}
