#!/bin/bash
#
# probar_simulacion.sh — prueba de integración de la captura Linux con un
# dvgpr simulado (sin cámara FireWire). Se ejecuta en Linux después de "make sonda".
#
set -euo pipefail
RAIZ="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$RAIZ"

if [ "$(uname -s)" != "Linux" ]; then
    echo "error: esta prueba requiere Linux (usa libresolv/POSIX y un dvgrab simulado)." >&2
    exit 1
fi
if [ ! -x build/sonda ]; then
    echo "error: falta build/sonda; ejecuta antes: make sonda" >&2
    exit 1
fi

export TAPEPRESERVE_SIMULAR=1
export TAPEPRESERVE_DVGRAB="$RAIZ/tests/simulacion/fake_dvgrab.py"
chmod +x "$TAPEPRESERVE_DVGRAB"

rm -rf build/sim-dv build/sim-hdv

echo "=== Simulación DV (90 fotogramas, 2 escenas) ==="
TAPEPRESERVE_SIM_FORMATO=dv ./build/sonda capturar --segundos 3 --formato auto --etiqueta CI-DV --destino build/sim-dv
MAESTRO_DV="$(find build/sim-dv -type f -name 'MAESTRO_*.dv' -print -quit)"
[ -n "$MAESTRO_DV" ] || { echo "FALLO: no se creó el maestro DV"; exit 1; }
N_ESC_DV="$(find build/sim-dv -type f -path '*/escenas/*.dv' | wc -l)"
[ "$N_ESC_DV" -ge 2 ] || { echo "FALLO: se esperaban >=2 escenas DV y hay $N_ESC_DV"; exit 1; }
echo "Maestro DV: $MAESTRO_DV / escenas: $N_ESC_DV"

echo "=== Simulación HDV (10 GOPs, 2 escenas) ==="
TAPEPRESERVE_SIM_FORMATO=hdv ./build/sonda capturar --segundos 3 --formato auto --etiqueta CI-HDV --destino build/sim-hdv
MAESTRO_HDV="$(find build/sim-hdv -type f -name 'MAESTRO_*.m2t' -print -quit)"
[ -n "$MAESTRO_HDV" ] || { echo "FALLO: no se creó el maestro HDV"; exit 1; }
N_ESC_HDV="$(find build/sim-hdv -type f -path '*/escenas/*.m2t' | wc -l)"
[ "$N_ESC_HDV" -ge 2 ] || { echo "FALLO: se esperaban >=2 escenas HDV y hay $N_ESC_HDV"; exit 1; }
echo "Maestro HDV: $MAESTRO_HDV / escenas: $N_ESC_HDV"

echo "SIMULACIÓN OK"
