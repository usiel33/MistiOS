/* MistiOS - deteccion y recuperacion de deadlocks + algoritmo del banquero */
#ifndef DEADLOCK_H
#define DEADLOCK_H
#include "process.h"

extern int deadlock_auto;           /* 1 = el demonio deadlockd resuelve solo */
extern u32 deadlocks_detected, deadlocks_resolved;

int  deadlock_detect(int verbose, thread_t** cycle, int* ncycle);  /* 1 si hay ciclo */
void deadlock_recover(thread_t** cycle, int n);
void deadlockd(void* arg);          /* hilo demonio del kernel */

void banker_reset(void);
void banker_show(void);
int  banker_safety(int verbose);    /* 1 = estado seguro */
void banker_request(int p, int* req);

#endif
