#!/usr/bin/env python3
# -*- coding: utf-8 -*-
#
# fake_dvgrab.py — simula a dvgrab para probar TapePreserve sin cámara FireWire.
# Lo usa tests/simulacion/probar_simulacion.sh con TAPEPRESERVE_DVGRAB.
#
# Genera un flujo DV (90 fotogramas, 2 escenas) o HDV (10 GOPs, 2 escenas)
# cuando recibe 'c' por stdin, como el modo interactivo de dvgrab, y termina
# limpiamente al recibir 'q' o una señal.
#
import os
import select
import signal
import sys
import time

salir = False

def al_senal(signum, frame):
    global salir
    salir = True

for _s in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
    signal.signal(_s, al_senal)


def bcd(v):
    return ((v // 10) << 4) | (v % 10)


def poner_bits(p, offset, bits, value):
    """Escribe bits MSB-first igual que GETBITS de dvgrab (SonyA1)."""
    for k in range(bits):
        if ((value >> (bits - 1 - k)) & 1) == 0:
            continue
        pos = offset + k
        p[pos // 8] |= 0x80 >> (pos % 8)


def fecha_mas_segundos(fecha, hora, extra):
    import datetime
    y, mo, d = fecha
    h, mi, s = hora
    t = datetime.datetime(y, mo, d, h, mi, s) + datetime.timedelta(seconds=extra)
    return (t.year, t.month, t.day), (t.hour, t.minute, t.second)


def dv_frame(pal, fecha, hora, tc):
    y, mo, d = fecha
    h, mi, s = hora
    th, tm, ts, tf = tc
    n = 144000 if pal else 120000
    f = bytearray(n)
    f[0] = 0x1f; f[1] = 0x07; f[2] = 0x00; f[3] = 0x80 if pal else 0x00
    p = 1 * 80 + 6
    f[p] = 0x13; f[p + 1] = bcd(tf); f[p + 2] = bcd(ts); f[p + 3] = bcd(tm); f[p + 4] = bcd(th)
    q = 3 * 80 + 3
    f[q] = 0x62; f[q + 2] = bcd(d); f[q + 3] = bcd(mo); f[q + 4] = bcd(y % 100)
    r = 3 * 80 + 8
    f[r] = 0x63; f[r + 2] = bcd(s); f[r + 3] = bcd(mi); f[r + 4] = bcd(h)
    return bytes(f)


def generar_dv():
    unidades = []
    # 45 fotogramas por escena (NTSC 29,97 fps): 2 escenas
    for i in range(45):
        fecha, hora = fecha_mas_segundos((2005, 7, 14), (18, 32, 5), i // 30)
        tc = (0, 0, (i // 30) % 60, i % 30)
        unidades.append(dv_frame(False, fecha, hora, tc))
    for i in range(45):
        fecha, hora = fecha_mas_segundos((2005, 7, 14), (18, 45, 10), i // 30)
        tc = (0, 0, (i // 30) % 60, i % 30)
        unidades.append(dv_frame(False, fecha, hora, tc))
    return unidades


def ts_pkt(payload, pid, pusi, cc):
    p = bytearray([0xFF] * 188)
    p[0] = 0x47
    p[1] = (0x40 if pusi else 0x00) | ((pid >> 8) & 0x1F)
    p[2] = pid & 0xFF
    p[3] = 0x10 | (cc & 0x0F)
    n = min(len(payload), 184)
    p[4:4 + n] = payload[:n]
    return bytes(p)


class GenTs:
    def __init__(self):
        self.cc = {}
        self.datos = bytearray()

    def agregar(self, payload, pid, pusi=True):
        c = self.cc.get(pid, 0)
        self.datos += ts_pkt(payload, pid, pusi, c)
        self.cc[pid] = (c + 1) & 0x0F

    def pat(self):
        self.agregar(bytes([0x00, 0x00, 0xB0, 0x0D, 0x00, 0x01, 0xC1, 0x00, 0x00,
                             0x00, 0x01, 0xE1, 0x00, 0x00, 0x00, 0x00, 0x00]), 0)

    def pmt(self):
        self.agregar(bytes([0x00, 0x02, 0xB0, 0x1C, 0x00, 0x01, 0xC1, 0x00, 0x00,
                             0xE1, 0x01, 0xF0, 0x00,
                             0x02, 0xE1, 0x01, 0xF0, 0x00,
                             0x03, 0xE1, 0x02, 0xF0, 0x00,
                             0xA1, 0xE1, 0x03, 0xF0, 0x00,
                             0x00, 0x00, 0x00, 0x00]), 0x100)

    def video(self):
        p = bytearray([0x00, 0x00, 0x01, 0xE0, 0x00, 0x00, 0x80, 0x00, 0x00])
        p += bytes([0x00, 0x00, 0x01, 0xB3, 0x5A, 0x04, 0x38, 0x03, 0x3D, 0x09, 0x00])
        p += bytes([0x00, 0x00, 0x01, 0xB8, 0x00, 0x08, 0x00, 0x00])
        for k in range(2):
            p += bytes([0x00, 0x00, 0x01, 0x00, 0x00, 0x0F])
            p += bytes([(0x10 + k + z) & 0xFF for z in range(100)])
        self.agregar(bytes(p), 0x101)

    def aux(self, fecha, hora, tc):
        y, mo, d = fecha
        h, mi, s = hora
        th, tm, ts, tf = tc
        payload = bytearray(121)
        payload[0:6] = bytes([0x00, 0x00, 0x01, 0xBF, 0x00, 0x73])
        poner_bits(payload, 298, 6, bcd(tf))
        poner_bits(payload, 305, 7, bcd(ts))
        poner_bits(payload, 313, 7, bcd(tm))
        poner_bits(payload, 322, 6, bcd(th))
        poner_bits(payload, 338, 6, bcd(d))
        poner_bits(payload, 347, 5, bcd(mo))
        poner_bits(payload, 352, 8, bcd(y % 100))
        poner_bits(payload, 369, 7, bcd(s))
        poner_bits(payload, 377, 7, bcd(mi))
        poner_bits(payload, 386, 6, bcd(h))
        poner_bits(payload, 394, 1, 1)  # bit 1 = no es inicio de escena
        self.agregar(bytes(payload), 0x103)


def generar_hdv():
    unidades = []
    for gop in range(10):
        g = GenTs()
        g.pat(); g.pmt()
        if gop < 5:
            local = gop
            fecha, hora = fecha_mas_segundos((2010, 10, 29), (14, 9, 26), (local * 2) // 25)
        else:
            local = gop - 5
            fecha, hora = fecha_mas_segundos((2010, 10, 29), (14, 20, 0), (local * 2) // 25)
        tc_frame = local * 2
        g.aux(fecha, hora, (0, 0, tc_frame // 25, tc_frame % 25))
        g.video()
        unidades.append(bytes(g.datos))
    return unidades


def main():
    global salir
    args = sys.argv[1:]
    if args and args[0] in ("-v", "--version", "-version"):
        print("dvgrab 3.5+simulado")
        return 0
    if any(a in ("-h", "--help", "-help") for a in args):
        print("""dvgrab 3.5+simulado
Usage: dvgrab [options] [file] [-]
Options:
  -a[n],-autosplit[=n] start a new file when a new recording is detected
  -buffers number      the number of internal frames to buffer
  -card number         card number [default automatic]
  -d, -duration time   total capture duration
  -f -format type      raw | hdv
  -F, -frames number   max number of frames per split
  -guid hex            select one of multiple DV devices by its GUID
  -i, -interactive     go interactive with camera VTR and capture control
  -noavc               disable use of AV/C VTR control
  -s, -size number     max file size, 0 = unlimited
  -showstatus          show the recording status while capturing
  -stdin               read from stdin pipe
""")
        return 0

    fmt = "raw"
    base = None
    i = 0
    while i < len(args):
        a = args[i]
        if a in ("-format", "-f", "--format") and i + 1 < len(args):
            fmt = args[i + 1]; i += 2
        elif a in ("-card", "-guid", "-s", "-size", "-F", "-frames", "-buffers", "-channel",
                    "-d", "-duration", "-csize", "-cmincutsize", "-every") and i + 1 < len(args):
            i += 2
        elif a.startswith("-"):
            i += 1
        else:
            base = a; i += 1
    if not base:
        base = "dvgrab-"
    ext = ".m2t" if fmt in ("hdv", "mpeg2") else ".dv"

    print("Going interactive. Press '?' for help.", file=sys.stderr, flush=True)

    archivo = None
    unidades = []
    indice = 0
    capturando = False
    pausado = False

    while not salir:
        try:
            r, _, _ = select.select([sys.stdin], [], [], 0.02)
        except (OSError, ValueError):
            break
        if r:
            datos = os.read(sys.stdin.fileno(), 64)
            if not datos:
                break
            for c in datos:
                ch = chr(c)
                if ch == 'c' and not capturando:
                    archivo = open(base + "001" + ext, "wb")
                    unidades = generar_hdv() if ext == ".m2t" else generar_dv()
                    capturando = True
                    print("Capture Started", file=sys.stderr, flush=True)
                elif ch == 'k':
                    pausado = True
                elif ch == 'p':
                    pausado = False
                elif ch in ('q', '\x1b'):
                    salir = True
                    break
        if capturando and not pausado and indice < len(unidades):
            archivo.write(unidades[indice])
            archivo.flush()
            indice += 1
            time.sleep(0.02)

    if archivo:
        archivo.flush()
        archivo.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
