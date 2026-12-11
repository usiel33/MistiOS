/* =============================================================================
 *  MistiOS - Temporizador programable (PIT, IRQ0) y reloj CMOS (RTC)
 *  El PIT genera TIMER_HZ interrupciones por segundo. Cada "tick" el
 *  planificador descuenta el quantum del hilo en ejecucion (ver process.c).
 * ===========================================================================*/
#include "timer.h"
#include "io.h"
#include "interrupts.h"

volatile u32 ticks;

static void timer_irq(struct regs* r) {
    (void)r;
    ticks++;
}

void timer_init(u32 hz) {
    u32 divisor = 1193182 / hz;         /* frecuencia base del PIT: 1.193182 MHz */
    outb(0x43, 0x36);                   /* canal 0, modo 3 (onda cuadrada) */
    outb(0x40, divisor & 0xFF);
    outb(0x40, (divisor >> 8) & 0xFF);
    irq_install(0, timer_irq);
}

static u8 cmos(u8 reg) { outb(0x70, reg); return inb(0x71); }
static int bcd(int v) { return (v & 0x0F) + (v >> 4) * 10; }

void rtc_read(rtc_time_t* t) {
    while (cmos(0x0A) & 0x80) ;         /* esperar si el RTC se esta actualizando */
    int s = cmos(0x00), m = cmos(0x02), h = cmos(0x04);
    int d = cmos(0x07), mo = cmos(0x08), y = cmos(0x09);
    if (!(cmos(0x0B) & 0x04)) {         /* valores en BCD */
        s = bcd(s); m = bcd(m); h = bcd(h & 0x7F) | (h & 0x80);
        d = bcd(d); mo = bcd(mo); y = bcd(y);
    }
    t->sec = s; t->min = m; t->hour = h & 0x7F;
    t->day = d; t->month = mo; t->year = 2000 + y;
}
