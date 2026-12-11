/* =============================================================================
 *  MistiOS - Sincronizacion
 *  En un solo CPU, la atomicidad se garantiza deshabilitando interrupciones
 *  durante la operacion (irq_save/irq_restore). Si el recurso no esta
 *  disponible el hilo se BLOQUEA en una cola FIFO (sin espera activa) y cede
 *  la CPU; quien libera el recurso despierta al primero de la cola.
 * ===========================================================================*/
#include "sync.h"
#include "io.h"
#include "lib.h"

mutex_t* mutex_registry[MAX_MUTEXES];
int mutex_registry_count;

static void owned_add(thread_t* t, mutex_t* m) {
    if (t->nowned < MAX_OWNED) t->owned[t->nowned++] = m;
}

static void owned_remove(thread_t* t, mutex_t* m) {
    for (int i = 0; i < t->nowned; i++)
        if (t->owned[i] == m) {
            t->owned[i] = t->owned[--t->nowned];
            return;
        }
}

void mutex_init(mutex_t* m, const char* name) {
    u32 f = irq_save();
    int reg = m->registered;
    memset(m, 0, sizeof(*m));
    strlcpy(m->name, name, sizeof(m->name));
    m->registered = reg;
    if (!m->registered && mutex_registry_count < MAX_MUTEXES) {
        mutex_registry[mutex_registry_count++] = m;   /* para detectar deadlocks */
        m->registered = 1;
    }
    irq_restore(f);
}

/* Entrega el mutex al siguiente hilo en espera (o lo deja libre) */
static void handoff(mutex_t* m) {
    if (m->owner) owned_remove(m->owner, m);
    thread_t* t = waitq_pop(&m->q);
    m->owner = t;
    if (t) {
        t->blocked_mutex = NULL;
        owned_add(t, m);
        m->acquisitions++;
        thread_wake(t);
    }
}

void mutex_lock(mutex_t* m) {
    u32 f = irq_save();
    if (!m->owner) {
        m->owner = current;
        owned_add(current, m);
        m->acquisitions++;
    } else {
        m->contentions++;
        current->blocked_mutex = m;
        waitq_push(&m->q, current);
        block_current("mutex");        /* al despertar ya es el dueno */
    }
    irq_restore(f);
}

void mutex_unlock(mutex_t* m) {
    u32 f = irq_save();
    if (m->owner == current) handoff(m);
    irq_restore(f);
}

void mutex_force_release(mutex_t* m, thread_t* t) {
    u32 f = irq_save();
    if (m->owner == t) handoff(m);
    else owned_remove(t, m);
    irq_restore(f);
}

void sem_init(semaphore_t* s, const char* name, int value) {
    memset(s, 0, sizeof(*s));
    strlcpy(s->name, name, sizeof(s->name));
    s->count = value;
}

void sem_wait(semaphore_t* s) {
    u32 f = irq_save();
    if (s->count > 0) {
        s->count--;
    } else {
        waitq_push(&s->q, current);
        block_current("semaforo");
    }
    irq_restore(f);
}

void sem_signal(semaphore_t* s) {
    u32 f = irq_save();
    thread_t* t = waitq_pop(&s->q);
    if (t) thread_wake(t);             /* se le pasa la unidad directamente */
    else s->count++;
    irq_restore(f);
}
