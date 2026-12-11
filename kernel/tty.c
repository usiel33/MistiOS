/* =============================================================================
 *  MistiOS - Terminal (E/S dirigida por interrupciones)
 *  Los manejadores del teclado (IRQ1) y del puerto serie (IRQ4) depositan los
 *  caracteres en un buffer circular. El hilo que lee (la shell) se BLOQUEA si
 *  el buffer esta vacio y es despertado por la interrupcion: no hay espera activa.
 * ===========================================================================*/
#include "tty.h"
#include "io.h"
#include "process.h"

#define TTY_BUF 256
static volatile u8 buf[TTY_BUF];
static volatile u32 head, tail;
static waitq_t readers;
u32 tty_chars_in;

void tty_input(u8 c) {
    u32 next = (head + 1) % TTY_BUF;
    if (next == tail) return;            /* buffer lleno: se descarta */
    buf[head] = c;
    head = next;
    tty_chars_in++;
    thread_t* t = waitq_pop(&readers);   /* despertar al lector bloqueado */
    if (t) thread_wake(t);
}

int tty_getc(void) {
    u32 f = irq_save();
    while (head == tail) {
        waitq_push(&readers, current);
        block_current("teclado");
    }
    u8 c = buf[tail];
    tail = (tail + 1) % TTY_BUF;
    irq_restore(f);
    return c;
}
