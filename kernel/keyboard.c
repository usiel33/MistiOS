/* =============================================================================
 *  MistiOS - Controlador de teclado PS/2 (IRQ1, puerto 0x60)
 *  Traduce "scancodes" (set 1) a caracteres ASCII. Soporta Shift, Bloq Mayus,
 *  Ctrl, AltGr, flechas arriba/abajo (historial) y dos distribuciones:
 *  latinoamericana (por defecto) y estadounidense.
 * ===========================================================================*/
#include "keyboard.h"
#include "io.h"
#include "lib.h"
#include "interrupts.h"
#include "tty.h"

static const char us_normal[128] = {
    0, 27, '1','2','3','4','5','6','7','8','9','0','-','=', '\b',
    '\t','q','w','e','r','t','y','u','i','o','p','[',']','\n',
    0, 'a','s','d','f','g','h','j','k','l',';','\'','`',
    0, '\\','z','x','c','v','b','n','m',',','.','/', 0,
    '*', 0, ' ', 0
};
static const char us_shift[128] = {
    0, 27, '!','@','#','$','%','^','&','*','(',')','_','+', '\b',
    '\t','Q','W','E','R','T','Y','U','I','O','P','{','}','\n',
    0, 'A','S','D','F','G','H','J','K','L',':','"','~',
    0, '|','Z','X','C','V','B','N','M','<','>','?', 0,
    '*', 0, ' ', 0
};

static char map_normal[128], map_shift[128], map_altgr[128];
static int layout_la = 1;
static int shift, ctrl, altgr, caps, e0;

static void build_layout(int la) {
    memcpy(map_normal, us_normal, 128);
    memcpy(map_shift, us_shift, 128);
    memset(map_altgr, 0, 128);
    if (!la) return;
    /* Distribucion latinoamericana: mismas teclas fisicas, otros simbolos */
    const char la_shift_nums[10] = { '!','"','#','$','%','&','/','(',')','=' };
    for (int i = 0; i < 10; i++) map_shift[0x02 + i] = la_shift_nums[i];
    map_normal[0x0C] = '\''; map_shift[0x0C] = '?';
    map_normal[0x0D] = 0;    map_shift[0x0D] = 0;     /* tecla de signos invertidos */
    map_normal[0x1A] = 0;    map_shift[0x1A] = 0;     /* tilde muerta */
    map_normal[0x1B] = '+';  map_shift[0x1B] = '*';
    map_normal[0x27] = 'n';  map_shift[0x27] = 'N';   /* la n con tilde se escribe como n */
    map_normal[0x28] = '{';  map_shift[0x28] = '[';
    map_normal[0x29] = '|';  map_shift[0x29] = 0;
    map_normal[0x2B] = '}';  map_shift[0x2B] = ']';
    map_normal[0x33] = ',';  map_shift[0x33] = ';';
    map_normal[0x34] = '.';  map_shift[0x34] = ':';
    map_normal[0x35] = '-';  map_shift[0x35] = '_';
    map_normal[0x56] = '<';  map_shift[0x56] = '>';
    map_altgr[0x10] = '@';   map_altgr[0x0C] = '\\';
    map_altgr[0x1B] = '~';   map_altgr[0x28] = '^';
    map_altgr[0x2B] = '`';
}

static void keyboard_irq(struct regs* r) {
    (void)r;
    u8 sc = inb(0x60);
    if (sc == 0xE0) { e0 = 1; return; }
    int released = sc & 0x80;
    u8 code = sc & 0x7F;

    if (e0) {                               /* teclas extendidas */
        e0 = 0;
        if (code == 0x38) altgr = !released;
        else if (code == 0x1D) ctrl = !released;
        else if (!released && code == 0x48) tty_input(KEY_UP);
        else if (!released && code == 0x50) tty_input(KEY_DOWN);
        return;
    }
    if (code == 0x2A || code == 0x36) { shift = !released; return; }
    if (code == 0x1D) { ctrl = !released; return; }
    if (code == 0x38) return;               /* Alt izquierdo */
    if (released) return;
    if (code == 0x3A) { caps = !caps; return; }

    char c = altgr ? map_altgr[code] : (shift ? map_shift[code] : map_normal[code]);
    if (!c) return;
    if (caps && c >= 'a' && c <= 'z') c -= 32;
    else if (caps && shift && c >= 'A' && c <= 'Z') c += 32;
    if (ctrl && c >= 'a' && c <= 'z') c = c - 'a' + 1;   /* Ctrl+L = 12 */
    tty_input((u8)c);
}

void keyboard_init(void) {
    build_layout(layout_la);
    while (inb(0x64) & 1) inb(0x60);        /* vaciar el buffer del controlador */
    irq_install(1, keyboard_irq);
}

int keyboard_set_layout(const char* name) {
    if (!strcmp(name, "la")) layout_la = 1;
    else if (!strcmp(name, "us")) layout_la = 0;
    else return 0;
    u32 f = irq_save();
    build_layout(layout_la);
    irq_restore(f);
    return 1;
}

const char* keyboard_layout(void) { return layout_la ? "la (latinoamericano)" : "us (estadounidense)"; }
