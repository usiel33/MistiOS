#!/bin/bash
# =============================================================================
#  MistiOS - Pruebas automaticas
#  Arranca el sistema en QEMU sin ventana, envia comandos por el puerto serie
#  y verifica que la salida contenga los resultados esperados.
#  Uso: make test      (o: bash tests/run_tests.sh)
# =============================================================================
cd "$(dirname "$0")/.." || exit 1
IMG=build/os.img
LOG=tests/salida_pruebas.log
[ -f "$IMG" ] || { echo "Primero compile con: make"; exit 1; }

# Cada linea: <segundos a esperar despues> <comando>
COMMANDS=$(cat <<'EOF'
1 help
1 about
1 uptime
1 date
1 ps
1 progs
2 run hola
4 run memtest 4
1 pages 3
1 vmap 3 0x40001000
1 vmap 3 0x40100000
2 run segv
2 run hilos 3
1 mem
1 heap test
1 irq
6 race
4 race mutex
1 sched
2 simsched
1 simsched rr 2
1 simsched sjf
4 bench 2
1 sched prio
4 bench 2
1 sched rr
4 prodcons 8
2 deadlock
1 threads
1 detect
2 detect recover
1 detect auto on
3 deadlock 3
1 detect auto off
1 banker
1 banker req 1 1 0 2
1 banker req 0 0 2 0
1 mkdir /home/proyecto
1 cd /home/proyecto
1 write notas.txt Hola desde MistiOS
1 echo segunda linea >> notas.txt
1 cat notas.txt
1 cp notas.txt copia.txt
1 mv copia.txt /tmp/movido.txt
1 ls
1 stat notas.txt
1 cd /
1 tree
1 cat /proc/meminfo
1 cat /proc/cpuinfo
1 rm /home/proyecto
1 rm /home/proyecto/notas.txt
1 rm /home/proyecto
1 df
1 kill 1
1 noexiste
1 apagar
EOF
)

echo "Ejecutando MistiOS en QEMU y enviando comandos..."
{
  sleep 3
  while read -r wait cmd; do
    printf '%s\n' "$cmd"
    sleep "$wait"
  done <<< "$COMMANDS"
  sleep 2
} | timeout 180 qemu-system-i386 -drive format=raw,file="$IMG" -m 32 \
      -display none -serial stdio -no-reboot 2>&1 | tr -d '\r' > "$LOG"

PASS=0; FAIL=0
check() {   # check "<descripcion>" "<texto esperado (regex)>"
  if grep -aqE "$2" "$LOG"; then
    printf '  [PASA]  %s\n' "$1"; PASS=$((PASS+1))
  else
    printf '  [FALLA] %s   (se esperaba: %s)\n' "$1" "$2"; FAIL=$((FAIL+1))
  fi
}

echo
echo "=== 1. Arranque y kernel ==="
check "El bootloader carga el kernel"              "Cargando kernel"
check "GDT inicializada"                           "\[ OK \] GDT"
check "IDT inicializada"                           "\[ OK \] IDT"
check "Paginacion activada"                        "\[ OK \] Paginaci"
check "Shell iniciada como proceso 1"              "Shell iniciada como proceso 1"
echo "=== 2. Shell ==="
check "help lista los comandos"                    "Comandos de MistiOS"
check "Comando desconocido informa el error"       "noexiste: comando no encontrado"
check "date lee el reloj RTC"                      "le.do del reloj CMOS/RTC"
echo "=== 3. Procesos y PCB ==="
check "ps muestra la tabla de procesos"            "PID PPID NOMBRE"
check "run crea un proceso"                        "Proceso 'hola' creado: PID"
check "El proceso usa la llamada al sistema write" "Hola desde un proceso de MistiOS"
check "No se puede matar a la shell"               "no se puede terminar al kernel ni a la shell"
echo "=== 4. Planificacion de CPU ==="
check "Simulador compara 5 algoritmos"             "Menor tiempo de espera promedio"
check "Diagrama de Gantt de Round Robin"           "Round Robin \(quantum = 2\) - Diagrama de Gantt"
check "Experimento con Round Robin"                "Pol.tica: Round Robin"
check "Experimento con prioridades"                "Pol.tica: Prioridades"
echo "=== 5. Hilos y sincronizacion ==="
check "Condicion de carrera SIN mutex pierde datos" "INCORRECTO \([0-9]+ incrementos perdidos\)"
check "CON mutex el resultado es correcto"          "CON mutex"
check "Proceso con varios hilos"                    "Todos los hilos usaron la misma pagina f.sica"
check "Productor-consumidor termina"                "Productor-consumidor terminado: 8 producidos"
echo "=== 6. Memoria y paginacion ==="
check "Paginacion bajo demanda (fallo de pagina)"   "fallo de pagina: marco asignado"
check "Traduccion virtual -> fisica"                "Direcci.n f.sica = 0x"
check "Direccion no mapeada detectada"              "No mapeada"
check "Acceso invalido termina al proceso"          "Fallo de segmentacion"
check "Heap del kernel (kmalloc/kfree)"             "los bloques libres se fusionan"
echo "=== 7. Entrada/Salida ==="
check "Contadores de interrupciones"                "Temporizador \(PIT\)"
check "Entrada por puerto serie"                    "Caracteres recibidos"
echo "=== 8. Sistema de archivos ==="
check "write + echo >> + cat"                       "segunda linea"
check "mv a otro directorio"                        "movido.txt"
check "No borra un directorio con contenido"        "no est. vac.o"
check "procfs genera /proc/meminfo"                 "MarcosLibres"
check "df informa el uso"                           "ramfs \+ procfs"
echo "=== 9. Deadlocks ==="
check "Grafo de espera muestra el ciclo"            "DEADLOCK detectado! Ciclo"
check "Recuperacion termina a una victima"          "Recuperacion: se termina a la victima"
check "El hilo sobreviviente termina"               "obtuvo R[0-9] y R[0-9]"
check "Demonio deadlockd resuelve automaticamente"  "\[deadlockd\] Deadlock detectado"
check "Banquero: estado seguro"                     "Secuencia segura: <P1, P3, P4, P0, P2>"
check "Banquero: solicitud concedida"               "Solicitud CONCEDIDA"
check "Banquero: solicitud denegada (insegura)"     "Solicitud DENEGADA"
echo
echo "Resultado: $PASS pruebas pasaron, $FAIL fallaron. Salida completa en $LOG"
[ "$FAIL" -eq 0 ]
