/* MistiOS - tipos basicos (no usamos la libreria estandar de C) */
#ifndef TYPES_H
#define TYPES_H

typedef unsigned char       u8;
typedef unsigned short      u16;
typedef unsigned int        u32;
typedef unsigned long long  u64;
typedef signed char         i8;
typedef short               i16;
typedef int                 i32;
typedef long long           i64;
typedef unsigned int        size_t;

#define NULL ((void*)0)

typedef __builtin_va_list va_list;
#define va_start(v, l) __builtin_va_start(v, l)
#define va_end(v)       __builtin_va_end(v)
#define va_arg(v, t)    __builtin_va_arg(v, t)

#endif
