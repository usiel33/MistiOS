/* MistiOS - consola: pantalla VGA en modo texto + espejo en el puerto serie */
#ifndef CONSOLE_H
#define CONSOLE_H
#include "types.h"

enum {
    C_BLACK = 0, C_BLUE, C_GREEN, C_CYAN, C_RED, C_MAGENTA, C_BROWN, C_LGRAY,
    C_DGRAY, C_LBLUE, C_LGREEN, C_LCYAN, C_LRED, C_LMAGENTA, C_YELLOW, C_WHITE
};
#define COLOR(fg, bg) (u8)(((bg) << 4) | (fg))
#define DEFAULT_COLOR COLOR(C_LGRAY, C_BLACK)

void console_init(void);
void console_clear(void);
void console_write(const char* s, int n);
void console_write_color(u8 color, const char* s, int n);

void kprintf(const char* fmt, ...);
void kprintc(u8 fg, const char* fmt, ...);   /* imprime con un color de texto */

#endif
