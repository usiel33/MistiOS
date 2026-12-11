/* MistiOS - controlador de teclado PS/2 */
#ifndef KEYBOARD_H
#define KEYBOARD_H

void keyboard_init(void);
int  keyboard_set_layout(const char* name);  /* "la" (latinoamericano) o "us" */
const char* keyboard_layout(void);

#endif
