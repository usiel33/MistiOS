/* MistiOS - mini libreria de C del kernel (cadenas, memoria y printf) */
#include "lib.h"

void* memset(void* d, int c, size_t n) {
    u8* p = d;
    while (n--) *p++ = (u8)c;
    return d;
}

void* memcpy(void* d, const void* s, size_t n) {
    u8* a = d;
    const u8* b = s;
    while (n--) *a++ = *b++;
    return d;
}

void* memmove(void* d, const void* s, size_t n) {
    u8* a = d;
    const u8* b = s;
    if (a < b) {
        while (n--) *a++ = *b++;
    } else {
        a += n; b += n;
        while (n--) *--a = *--b;
    }
    return d;
}

int memcmp(const void* x, const void* y, size_t n) {
    const u8* a = x;
    const u8* b = y;
    for (; n; n--, a++, b++)
        if (*a != *b) return *a - *b;
    return 0;
}

size_t strlen(const char* s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

int strcmp(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return (u8)*a - (u8)*b;
}

int strncmp(const char* a, const char* b, size_t n) {
    while (n && *a && *a == *b) { a++; b++; n--; }
    if (!n) return 0;
    return (u8)*a - (u8)*b;
}

void strlcpy(char* d, const char* s, size_t n) {
    size_t i = 0;
    if (!n) return;
    for (; i + 1 < n && s[i]; i++) d[i] = s[i];
    d[i] = 0;
}

char* strchr(const char* s, int c) {
    for (; *s; s++)
        if (*s == (char)c) return (char*)s;
    return c == 0 ? (char*)s : NULL;
}

char* strrchr(const char* s, int c) {
    const char* r = NULL;
    for (; *s; s++)
        if (*s == (char)c) r = s;
    return (char*)r;
}

int atoi(const char* s) {
    int sign = 1, v = 0;
    while (*s == ' ') s++;
    if (*s == '-') { sign = -1; s++; }
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return v * sign;
}

int parse_uint(const char* s, u32* out) {
    u32 v = 0;
    if (!s || !*s) return 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
        if (!*s) return 0;
        for (; *s; s++) {
            char c = *s;
            u32 d;
            if (c >= '0' && c <= '9') d = c - '0';
            else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
            else return 0;
            v = v * 16 + d;
        }
    } else {
        for (; *s; s++) {
            if (*s < '0' || *s > '9') return 0;
            v = v * 10 + (*s - '0');
        }
    }
    *out = v;
    return 1;
}

/* Convierte un entero sin signo a texto; devuelve la longitud */
static int fmt_uint(char* out, u32 v, int base, int upper) {
    const char* digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    char tmp[34];
    int n = 0;
    do { tmp[n++] = digits[v % base]; v /= base; } while (v);
    for (int i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
    out[n] = 0;
    return n;
}

/* printf minimo: %d %u %x %X %p %s %c %% con ancho, '-' (izquierda) y '0' */
int vsnprintf(char* buf, size_t size, const char* fmt, va_list ap) {
    size_t pos = 0;
#define PUT(ch) do { if (pos + 1 < size) buf[pos] = (ch); pos++; } while (0)
    for (; *fmt; fmt++) {
        if (*fmt != '%') { PUT(*fmt); continue; }
        fmt++;
        int left = 0, zero = 0, width = 0;
        if (*fmt == '-') { left = 1; fmt++; }
        if (*fmt == '0') { zero = 1; fmt++; }
        while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');

        char tmp[36];
        const char* s = tmp;
        int len = 0, neg = 0;
        switch (*fmt) {
        case 'd': {
            int v = va_arg(ap, int);
            u32 u = (u32)v;
            if (v < 0) { neg = 1; u = (u32)(-(v + 1)) + 1; }
            len = fmt_uint(tmp, u, 10, 0);
            break;
        }
        case 'u': len = fmt_uint(tmp, va_arg(ap, u32), 10, 0); break;
        case 'x': len = fmt_uint(tmp, va_arg(ap, u32), 16, 0); break;
        case 'X': len = fmt_uint(tmp, va_arg(ap, u32), 16, 1); break;
        case 'p':
            tmp[0] = '0'; tmp[1] = 'x';
            { char h[12]; int hl = fmt_uint(h, va_arg(ap, u32), 16, 0);
              int k = 2; for (int i = hl; i < 8; i++) tmp[k++] = '0';
              for (int i = 0; i < hl; i++) tmp[k++] = h[i];
              tmp[k] = 0; len = k; }
            break;
        case 's':
            s = va_arg(ap, const char*);
            if (!s) s = "(null)";
            len = strlen(s);
            break;
        case 'c': tmp[0] = (char)va_arg(ap, int); tmp[1] = 0; len = 1; break;
        case '%': tmp[0] = '%'; tmp[1] = 0; len = 1; break;
        case 0: fmt--; continue;
        default: tmp[0] = '%'; tmp[1] = *fmt; tmp[2] = 0; len = 2; break;
        }
        int vis = len;                 /* ancho visible: un caracter UTF-8 = 1 columna */
        if (*fmt == 's')
            for (int i = 0; i < len; i++) if (((u8)s[i] & 0xC0) == 0x80) vis--;
        int total = vis + neg;
        int pad = width > total ? width - total : 0;
        if (!left && !zero) while (pad-- > 0) PUT(' ');
        if (neg) PUT('-');
        if (!left && zero) while (pad-- > 0) PUT('0');
        for (int i = 0; i < len; i++) PUT(s[i]);
        if (left) while (pad-- > 0) PUT(' ');
    }
    if (size) buf[pos < size ? pos : size - 1] = 0;
#undef PUT
    return (int)pos;
}

int snprintf(char* buf, size_t size, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}
