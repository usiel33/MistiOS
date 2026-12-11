/* MistiOS - programas de ejemplo y demostraciones */
#ifndef PROGRAMS_H
#define PROGRAMS_H

typedef struct {
    const char* name;
    void (*fn)(void*);
    const char* desc;
    int default_arg;
} program_t;

extern const program_t programs[];
extern const int program_count;

void uprintf(const char* fmt, ...);        /* printf que usa la llamada al sistema write */

void demo_race(int use_mutex, int iters);  /* condicion de carrera con/sin mutex */
void demo_prodcons(int items);             /* productor-consumidor con semaforos */
void demo_deadlock(int n);                 /* n hilos en espera circular */
void demo_bench(int seconds);              /* experimento del planificador real */

#endif
