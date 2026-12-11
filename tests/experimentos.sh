#!/bin/bash
# MistiOS - Experimentos: ejecuta cargas con distintas configuraciones y guarda la salida.
cd "$(dirname "$0")/.." || exit 1
LOG=tests/salida_experimentos.log
COMMANDS=$(cat <<'CMDS'
1 echo === E1 simulador de planificacion ===
2 simsched
1 simsched fcfs
1 simsched srtf
1 simsched rr 4
1 echo === E2 reparto de CPU: quantum y politica ===
1 sched quantum 1
5 bench 3
1 sched quantum 5
5 bench 3
1 sched quantum 20
5 bench 3
1 sched quantum 5
1 sched prio
5 bench 3
1 sched rr
1 echo === E3 condicion de carrera segun quantum ===
1 sched quantum 1
4 race
1 sched quantum 5
4 race
1 sched quantum 20
4 race
1 sched quantum 5
8 race mutex
1 echo === E4 memoria y paginacion bajo demanda ===
1 mem
3 run memtest 8
1 run memtest 4
2 mem
25 sleep 1
1 mem
1 echo === E5 deadlocks con n hilos ===
1 detect auto on
4 deadlock 2
4 deadlock 3
4 deadlock 5
1 detect auto off
1 echo === E6 banquero ===
1 banker
1 banker req 1 1 0 2
1 banker req 4 3 3 0
1 banker req 0 0 2 0
1 uptime
1 irq
1 apagar
CMDS
)
{ sleep 3; while read -r w c; do printf '%s\n' "$c"; sleep "$w"; done <<< "$COMMANDS"; sleep 2; } |
  timeout 300 qemu-system-i386 -drive format=raw,file=build/os.img -m 32 -display none -serial stdio -no-reboot 2>&1 |
  tr -d '\r' > "$LOG"
echo "Listo: $LOG"
