/* MistiOS - primitivas de sincronizacion: mutex y semaforos */
#ifndef SYNC_H
#define SYNC_H
#include "process.h"

#define MAX_MUTEXES 32

typedef struct mutex {
    char name[16];
    thread_t* owner;           /* hilo que lo posee (NULL = libre) */
    waitq_t q;                 /* hilos bloqueados esperandolo */
    u32 acquisitions, contentions;
    int registered;
} mutex_t;

typedef struct semaphore {
    char name[16];
    int count;
    waitq_t q;
} semaphore_t;

void mutex_init(mutex_t* m, const char* name);
void mutex_lock(mutex_t* m);
void mutex_unlock(mutex_t* m);
void mutex_force_release(mutex_t* m, thread_t* t);   /* usado al matar hilos */

void sem_init(semaphore_t* s, const char* name, int value);
void sem_wait(semaphore_t* s);     /* P() / down() */
void sem_signal(semaphore_t* s);   /* V() / up()   */

extern mutex_t* mutex_registry[MAX_MUTEXES];
extern int mutex_registry_count;

#endif
