/* MistiOS - terminal: buffer de entrada compartido por teclado y puerto serie */
#ifndef TTY_H
#define TTY_H
#include "types.h"

#define KEY_UP   0x11
#define KEY_DOWN 0x12

void tty_input(u8 c);     /* lo llaman los manejadores de interrupcion */
int  tty_getc(void);      /* bloquea al hilo que llama hasta que haya un caracter */
extern u32 tty_chars_in;

#endif
