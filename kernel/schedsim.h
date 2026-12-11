/* MistiOS - simulador de algoritmos de planificacion (para experimentos) */
#ifndef SCHEDSIM_H
#define SCHEDSIM_H

/* alg: "fcfs", "sjf", "srtf", "prio", "rr" o NULL para el resumen comparativo */
void schedsim_run(const char* alg, int quantum);

#endif
