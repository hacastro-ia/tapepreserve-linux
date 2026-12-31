#!/bin/bash
#
# probar_gtk_simulacion.sh — prueba de integración de la interfaz GTK con cámara
# y dvgrab simulados, bajo Xvfb (sin hardware FireWire).
#
# Necesita: build/tapepreserve, Xvfb y xdotool.
#
set -euo pipefail
RAIZ="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$RAIZ"

if [ "$(uname -s)" != "Linux" ]; then
    echo "error: esta prueba requiere Linux." >&2
    exit 1
fi
if [ ! -x build/tapepreserve ]; then
    echo "error: falta build/tapepreserve; ejecuta antes: make app" >&2
    exit 1
fi

export TAPEPRESERVE_SIMULAR=1
export TAPEPRESERVE_SIM_FORMATO=dv
export TAPEPRESERVE_DVGRAB="$RAIZ/tests/simulacion/fake_dvgrab.py"
chmod +x "$TAPEPRESERVE_DVGRAB"

rm -rf build/gtk-home build/gtk.log
mkdir -p build/gtk-home
export HOME="$RAIZ/build/gtk-home"

Xvfb :99 -screen 0 1280x800x24 >/dev/null 2>&1 &
XVFB_PID=$!
trap 'kill "$XVFB_PID" 2>/dev/null || true' EXIT
sleep 1

DISPLAY=:99 ./build/tapepreserve > build/gtk.log 2>&1 &
APP_PID=$!
trap 'kill "$APP_PID" 2>/dev/null || true; kill "$XVFB_PID" 2>/dev/null || true' EXIT
sleep 3

WID="$(DISPLAY=:99 xdotool search --onlyvisible --name '^TapePreserve$' | head -n1)"
if [ -z "$WID" ]; then
    echo "FALLO: no se encontró la ventana TapePreserve"
    cat build/gtk.log || true
    exit 1
fi
echo "Ventana: $WID"
DISPLAY=:99 xdotool getwindowgeometry --shell "$WID"

# Botón "CAPTURAR CINTA": parte inferior de la columna izquierda.
DISPLAY=:99 xdotool mousemove --window "$WID" 160 705 click 1
sleep 5

if ! kill -0 "$APP_PID" 2>/dev/null; then
    echo "FALLO: la aplicación terminó inesperadamente al capturar"
    cat build/gtk.log
    exit 1
fi

if ! grep -q "Captura iniciada con dvgrab" build/gtk.log; then
    echo "FALLO: no se inició la captura con el clic"
    cat build/gtk.log
    exit 1
fi

# Segundo clic: detener.
DISPLAY=:99 xdotool mousemove --window "$WID" 160 705 click 1
for i in $(seq 1 15); do
    sleep 1
    echo "t+${i}s log_bytes=$(wc -c < build/gtk.log)"
    if grep -q "Listo:" build/gtk.log; then break; fi
done
echo "--- Procesos ---"
ps -eo pid,stat,comm,args | grep -E 'tapepreserve|ffmpeg|fake_dvgrab' | grep -v grep || true
if ! kill -0 "$APP_PID" 2>/dev/null; then
    echo "FALLO: la aplicación terminó inesperadamente al detener"
    cat build/gtk.log
    exit 1
fi

echo "--- Registro de la aplicación ---"
cat build/gtk.log

grep -q "Listo:" build/gtk.log || { echo "FALLO: la captura no terminó ni generó informe"; exit 1; }
grep -q "2 escena(s)" build/gtk.log || { echo "FALLO: no se generaron 2 escenas"; exit 1; }

echo "GTK SIMULACIÓN OK"
