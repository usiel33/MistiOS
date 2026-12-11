/* MistiOS - mini libreria de C del kernel */
#ifndef LIB_H
#define LIB_H
#include "types.h"

void*  memset(void* d, int c, size_t n);
void*  memcpy(void* d, const void* s, size_t n);
void*  memmove(void* d, const void* s, size_t n);
int    memcmp(const void* a, const void* b, size_t n);
size_t strlen(const char* s);
int    strcmp(const char* a, const char* b);
int    strncmp(const char* a, const char* b, size_t n);
void   strlcpy(char* d, const char* s, size_t n);
char*  strchr(const char* s, int c);
char*  strrchr(const char* s, int c);
int    atoi(const char* s);
int    parse_uint(const char* s, u32* out);   /* decimal o 0x hexadecimal */

int vsnprintf(char* buf, size_t size, const char* fmt, va_list ap);
int snprintf(char* buf, size_t size, const char* fmt, ...);

#endif
