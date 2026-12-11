#!/usr/bin/env python3
"""Genera capturas de pantalla de MistiOS (pantalla VGA) para la documentacion.
Arranca QEMU, envia comandos por el puerto serie y usa el monitor de QEMU
(screendump) para guardar la pantalla. Convierte PPM -> PNG sin librerias externas.
Uso (en Linux/WSL, desde la raiz del proyecto): python3 docs/capturas.py
"""
import os, socket, struct, subprocess, sys, time, zlib

OUT = "docs/img"
SOCK = "/tmp/mistios-mon.sock"


def ppm_to_png(src, dst):
    data = open(src, "rb").read()
    parts, idx = [], 0
    while len(parts) < 4:                      # P6, ancho, alto, maxval
        while data[idx:idx + 1].isspace():
            idx += 1
        start = idx
        while not data[idx:idx + 1].isspace():
            idx += 1
        parts.append(data[start:idx])
    idx += 1
    w, h = int(parts[1]), int(parts[2])
    pix = data[idx:idx + w * h * 3]
    raw = b"".join(b"\x00" + pix[y * w * 3:(y + 1) * w * 3] for y in range(h))

    def chunk(tag, body):
        c = struct.pack(">I", len(body)) + tag + body
        return c + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    open(dst, "wb").write(png)


def monitor(cmd):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.connect(SOCK)
    time.sleep(0.2)
    s.recv(4096)
    s.sendall((cmd + "\n").encode())
    time.sleep(0.5)
    s.close()


def main():
    os.makedirs(OUT, exist_ok=True)
    if os.path.exists(SOCK):
        os.remove(SOCK)
    q = subprocess.Popen(["qemu-system-i386", "-drive", "format=raw,file=build/os.img", "-m", "32",
                          "-display", "none", "-serial", "stdio", "-no-reboot",
                          "-monitor", f"unix:{SOCK},server,nowait"],
                         stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def send(line, wait=1.0):
        q.stdin.write((line + "\n").encode())
        q.stdin.flush()
        time.sleep(wait)

    def shot(name):
        ppm = f"/tmp/{name}.ppm"
        monitor(f"screendump {ppm}")
        time.sleep(0.5)
        ppm_to_png(ppm, f"{OUT}/{name}.png")
        print("captura:", name)

    time.sleep(3)
    shot("01_arranque")
    for name, cmds in [
        ("02_help", [("clear", .3), ("help", 1)]),
        ("03_procesos", [("run hilos 3", 2), ("clear", .3), ("run contador 30", .5), ("run cpu 20 3", .5),
                         ("ps", .5), ("threads", .8)]),
        ("04_pcb", [("clear", .3), ("pcb 4", 1)]),
        ("05_simsched", [("clear", .3), ("simsched", 1)]),
        ("06_gantt_rr", [("clear", .3), ("simsched rr 2", 1)]),
        ("07_bench", [("kill 3", .2), ("kill 4", .2), ("clear", .3), ("bench 2", 3), ("sched prio", .3),
                      ("bench 2", 3), ("sched rr", .5)]),
        ("08_race", [("clear", .3), ("race", 2), ("race mutex", 5)]),
        ("09_prodcons", [("clear", .3), ("prodcons 8", 4)]),
        ("10_memtest", [("clear", .3), ("run memtest 5", 1.5), ("pages 14", .5), ("vmap 14 0x40002000", 1)]),
        ("11_segv_mem", [("clear", .3), ("run segv", 1), ("mem mapa", 1)]),
        ("12_deadlock", [("clear", .3), ("deadlock", 1.5), ("threads", .5), ("detect", 1)]),
        ("13_recover", [("clear", .3), ("detect recover", 2)]),
        ("14_banker", [("clear", .3), ("banker", 1), ("banker req 0 0 2 0", 1)]),
        ("15_archivos", [("clear", .3), ("mkdir /home/demo", .3), ("cd /home/demo", .3),
                         ("write hola.txt Hola desde MistiOS", .3), ("echo otra linea >> hola.txt", .3),
                         ("cat hola.txt", .3), ("cd /", .3), ("tree", .5), ("stat /home/demo/hola.txt", 1)]),
        ("16_proc_irq", [("clear", .3), ("cat /proc/meminfo", .5), ("irq", .5), ("date", .5), ("uptime", 1)]),
    ]:
        for c, w in cmds:
            send(c, w)
        shot(name)
    send("apagar", 1)
    q.kill()


if __name__ == "__main__":
    sys.exit(main())
