/* =============================================================================
 *  MistiOS - Controlador de consola (E/S)
 *  - Pantalla VGA en modo texto 80x25: memoria de video en 0xB8000.
 *    Cada celda = 2 bytes: caracter + atributo de color.
 *  - Todo lo que se escribe tambien se envia al puerto serie COM1, lo que
 *    permite usar MistiOS desde una terminal y automatizar pruebas.
 *  - Convierte las tildes y la n~ (UTF-8) a la pagina de codigos 437 de la VGA.
 * ===========================================================================*/
#include "console.h"
#include "io.h"
#include "lib.h"
#include "serial.h"

#define VGA_MEM  ((volatile u16*)0xB8000)
#define COLS 80
#define ROWS 25

static int row, col;
static u8 color = DEFAULT_COLOR;
static int utf8_pending;
static u8  utf8_lead;

static void hw_cursor(void) {
    u16 pos = row * COLS + col;
    outb(0x3D4, 0x0F); outb(0x3D5, pos & 0xFF);
    outb(0x3D4, 0x0E); outb(0x3D5, pos >> 8);
}

static void scroll(void) {
    if (row < ROWS) return;
    memmove((void*)VGA_MEM, (const void*)(VGA_MEM + COLS), (ROWS - 1) * COLS * 2);
    for (int i = 0; i < COLS; i++) VGA_MEM[(ROWS - 1) * COLS + i] = (u16)(color << 8) | ' ';
    row = ROWS - 1;
}

static void vga_put(u8 c) {
    switch (c) {
    case '\n': col = 0; row++; break;
    case '\r': col = 0; break;
    case '\b':
        if (col > 0) col--;
        VGA_MEM[row * COLS + col] = (u16)(color << 8) | ' ';
        break;
    case '\t':
        col = (col + 8) & ~7;
        if (col >= COLS) { col = 0; row++; }
        break;
    default:
        VGA_MEM[row * COLS + col] = (u16)(color << 8) | c;
        if (++col >= COLS) { col = 0; row++; }
    }
    scroll();
}

/* UTF-8 (2 bytes, prefijo C2/C3) -> pagina de codigos 437 */
static u8 utf8_to_cp437(u8 lead, u8 c) {
    if (lead == 0xC3) {
        switch (c) {
        case 0xA1: return 0xA0; /* a' */
        case 0xA9: return 0x82; /* e' */
        case 0xAD: return 0xA1; /* i' */
        case 0xB3: return 0xA2; /* o' */
        case 0xBA: return 0xA3; /* u' */
        case 0xB1: return 0xA4; /* n~ */
        case 0x91: return 0xA5; /* N~ */
        case 0xBC: return 0x81; /* u: */
        case 0x89: return 0x90; /* E' */
        case 0x81: return 'A';
        case 0x8D: return 'I';
        case 0x93: return 'O';
        case 0x9A: return 'U';
        }
    } else if (lead == 0xC2) {
        switch (c) {
        case 0xBF: return 0xA8; /* signo de pregunta inicial */
        case 0xA1: return 0xAD; /* signo de exclamacion inicial */
        case 0xB0: return 0xF8; /* grado */
        }
    }
    return '?';
}

static void put_char(u8 c) {
    serial_putc(c);
    if (utf8_pending) {
        utf8_pending = 0;
        vga_put(utf8_to_cp437(utf8_lead, c));
        return;
    }
    if (c == 0xC2 || c == 0xC3) { utf8_pending = 1; utf8_lead = c; return; }
    if (c >= 0x80) return;
    vga_put(c);
}

void console_init(void) {
    console_clear();
}

void console_clear(void) {
    u32 f = irq_save();
    for (int i = 0; i < ROWS * COLS; i++) VGA_MEM[i] = (u16)(color << 8) | ' ';
    row = col = 0;
    hw_cursor();
    irq_restore(f);
}

void console_write(const char* s, int n) {
    u32 f = irq_save();
    for (int i = 0; i < n; i++) put_char((u8)s[i]);
    hw_cursor();
    irq_restore(f);
}

void console_write_color(u8 c, const char* s, int n) {
    u32 f = irq_save();
    u8 old = color;
    color = c;
    for (int i = 0; i < n; i++) put_char((u8)s[i]);
    color = old;
    hw_cursor();
    irq_restore(f);
}

void kprintf(const char* fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > (int)sizeof(buf) - 1) n = sizeof(buf) - 1;
    console_write(buf, n);
}

void kprintc(u8 fg, const char* fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > (int)sizeof(buf) - 1) n = sizeof(buf) - 1;
    console_write_color(COLOR(fg, C_BLACK), buf, n);
}
