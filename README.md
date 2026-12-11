# MistiOS — Mini Sistema Operativo educativo

Proyecto final del curso **Sistemas Operativos** (UNSA, VI ciclo, 2026-B).

MistiOS es un sistema operativo pequeño para x86 de 32 bits, escrito en **C y ensamblador**.
Arranca con **su propio bootloader** en una máquina virtual **QEMU** y muestra de forma
práctica los conceptos del curso.

| # | Requisito | Dónde está | Cómo se demuestra |
|---|-----------|------------|-------------------|
| 1 | Kernel y arranque (boot) | `boot/boot.asm`, `kernel/entry.asm`, `kernel/kernel.c` | Mensajes de arranque `[ OK ]` |
| 2 | Shell con comandos propios | `kernel/shell.c` | `help` (45 comandos) |
| 3 | Procesos y PCB | `kernel/process.c/.h` | `run`, `ps`, `pcb`, `kill`, `nice` |
| 4 | Planificación de CPU | `kernel/process.c`, `kernel/schedsim.c` | `sched`, `bench`, `simsched` |
| 5 | Threads y sincronización | `kernel/sync.c`, `kernel/programs.c` | `threads`, `race`, `race mutex`, `prodcons`, `run hilos` |
| 6 | Memoria y paginación | `kernel/memory.c` | `mem`, `run memtest`, `pages`, `vmap`, `run segv`, `heap test` |
| 7 | Manejo de E/S | `kernel/console.c`, `keyboard.c`, `serial.c`, `timer.c`, `tty.c` | `irq`, `date`, teclado y puerto serie |
| 8 | Sistema de archivos virtual | `kernel/vfs.c` | `ls`, `cd`, `mkdir`, `write`, `cat`, `tree`, `cat /proc/meminfo` |
| 9 | Deadlocks | `kernel/deadlock.c` | `deadlock`, `detect`, `detect recover`, `detect auto on`, `banker` |

## Requisitos

- Linux, o Windows 10/11 con **WSL (Ubuntu)**
- Paquetes: `gcc`, `make`, `nasm`, `qemu-system-x86`, `git`

```bash
sudo apt update
sudo apt install -y build-essential nasm qemu-system-x86 git
```

## Compilar y ejecutar

```bash
make            # genera build/os.img (bootloader + kernel)
make run        # abre QEMU en una ventana; la terminal también funciona como consola
make run-nox    # ejecuta solo en la terminal (salir: Ctrl+A y luego X)
make test       # ejecuta las pruebas automáticas
make clean
```

También se puede ejecutar la imagen ya compilada con QEMU para Windows:

```
qemu-system-i386 -drive format=raw,file=os.img -m 32 -rtc base=localtime
```

## Estructura

```
boot/boot.asm        Bootloader (MBR, 512 bytes): modo real -> modo protegido
kernel/entry.asm     Entrada del kernel, rutinas de interrupción, cambio de contexto
kernel/kernel.c      kmain: secuencia de inicialización
kernel/interrupts.c  GDT, IDT, PIC y despachador de interrupciones/excepciones
kernel/process.c     PCB/TCB, planificador RR y por prioridades, llamadas al sistema
kernel/sync.c        Mutex y semáforos con colas de espera
kernel/deadlock.c    Grafo de espera, recuperación, algoritmo del banquero
kernel/memory.c      Marcos físicos, paginación (bajo demanda) y heap del kernel
kernel/vfs.c         Sistema de archivos virtual (ramfs + procfs)
kernel/console.c     Pantalla VGA en modo texto
kernel/keyboard.c    Teclado PS/2 (latinoamericano / US)
kernel/serial.c      Puerto serie COM1
kernel/timer.c       Temporizador PIT y reloj RTC
kernel/tty.c         Buffer de entrada de la terminal
kernel/schedsim.c    Simulador FCFS / SJF / SRTF / Prioridad / RR
kernel/programs.c    Programas de ejemplo y demostraciones
kernel/shell.c       Intérprete de comandos
tests/run_tests.sh   Pruebas automáticas
```

## Ejemplo de sesión

```
misti:/$ run memtest 4        # paginación bajo demanda
misti:/$ pages 2              # páginas del proceso 2
misti:/$ vmap 2 0x40001000    # traducción virtual -> física
misti:/$ race                 # condición de carrera (se pierden incrementos)
misti:/$ race mutex           # con mutex: resultado correcto
misti:/$ deadlock             # dos hilos en espera circular
misti:/$ detect recover       # detecta el ciclo y elimina una víctima
misti:/$ simsched             # compara algoritmos de planificación
```
