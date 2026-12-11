/* =============================================================================
 *  MistiOS - Controlador del puerto serie COM1 (E/S por puertos + IRQ4)
 * ===========================================================================*/
#include "serial.h"
#include "io.h"
#include "interrupts.h"
#include "tty.h"

#define COM1 0x3F8
static int serial_ready;
static int esc_state;   /* para interpretar flechas enviadas como ESC [ A */

void serial_init(void) {
    outb(COM1 + 1, 0x00);    /* sin interrupciones por ahora */
    outb(COM1 + 3, 0x80);    /* DLAB = 1 para fijar la velocidad */
    outb(COM1 + 0, 0x03);    /* divisor 3 -> 38400 baudios */
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03);    /* 8 bits, sin paridad, 1 bit de parada */
    outb(COM1 + 2, 0xC7);    /* FIFO habilitada */
    outb(COM1 + 4, 0x0B);    /* OUT2 habilitado (necesario para IRQ) */
    serial_ready = 1;
}

void serial_putc(u8 c) {
    if (!serial_ready) return;
    if (c == '\n') serial_putc('\r');
    while (!(inb(COM1 + 5) & 0x20)) ;   /* esperar a que el transmisor este libre */
    outb(COM1, c);
}

static void serial_irq(struct regs* r) {
    (void)r;
    while (inb(COM1 + 5) & 1) {          /* hay un byte recibido */
        u8 c = inb(COM1);
        if (esc_state == 1) { esc_state = (c == '[') ? 2 : 0; continue; }
        if (esc_state == 2) {
            esc_state = 0;
            if (c == 'A') tty_input(KEY_UP);
            else if (c == 'B') tty_input(KEY_DOWN);
            continue;
        }
        if (c == 27) { esc_state = 1; continue; }
        if (c == '\r') c = '\n';
        if (c == 127) c = '\b';
        tty_input(c);
    }
}

void serial_enable_irq(void) {
    irq_install(4, serial_irq);
    outb(COM1 + 1, 0x01);                /* interrupcion al recibir datos */
}
