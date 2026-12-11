/* MistiOS - puerto serie COM1 (UART 16550) */
#ifndef SERIAL_H
#define SERIAL_H
#include "types.h"

void serial_init(void);          /* configura 38400 baudios, 8N1 */
void serial_enable_irq(void);    /* recepcion por interrupcion (IRQ4) */
void serial_putc(u8 c);

#endif
