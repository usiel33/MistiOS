/* MistiOS - temporizador PIT 8253/8254 y reloj de tiempo real (RTC) */
#ifndef TIMER_H
#define TIMER_H
#include "types.h"

#define TIMER_HZ 100
extern volatile u32 ticks;          /* interrupciones del reloj desde el arranque */

void timer_init(u32 hz);

typedef struct { int year, month, day, hour, min, sec; } rtc_time_t;
void rtc_read(rtc_time_t* t);

#endif
