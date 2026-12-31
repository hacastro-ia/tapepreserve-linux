#!/bin/bash
#
# crear_deb.sh — construye un paquete .deb de TapePreserve para Linux Mint / Ubuntu.
#
# Uso (en el Linux Mint, después de compilar la app):
#   make app
#   make instalador        # o: bash herramientas/crear_deb.sh
#   sudo apt install ./build/tapepreserve_<versión>_<arch>.deb
#
# Requiere: dpkg-deb (viene con Debian/Ubuntu/Mint).
#
set -euo pipefail

RAIZ="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$RAIZ"

if [ "$(uname -s)" != "Linux" ]; then
    echo "error: este script genera un paquete .deb y solo puede ejecutarse en Linux." >&2
    exit 1
fi

BIN="build/tapepreserve"
if [ ! -x "$BIN" ]; then
    echo "error: no existe ${BIN}." >&2
    echo "       Compila primero la aplicación con:  make app" >&2
    exit 1
fi

VERSION="$(cat VERSION 2>/dev/null || echo '0.3.0')"
ARCH="$(dpkg --print-architecture)"
STAGE="build/deb_raiz"
SALIDA="build/tapepreserve_${VERSION}_${ARCH}.deb"

echo "== TapePreserve ${VERSION}: preparando paquete .deb (${ARCH}) =="

rm -rf "$STAGE"
mkdir -p "$STAGE/DEBIAN" \
         "$STAGE/usr/bin" \
         "$STAGE/usr/share/applications" \
         "$STAGE/usr/share/icons/hicolor/scalable/apps" \
         "$STAGE/usr/share/doc/tapepreserve"

install -m 755 "$BIN" "$STAGE/usr/bin/tapepreserve"
install -m 644 resources/tapepreserve.desktop "$STAGE/usr/share/applications/tapepreserve.desktop"
install -m 644 resources/tapepreserve.svg "$STAGE/usr/share/icons/hicolor/scalable/apps/tapepreserve.svg"
install -m 644 README.md "$STAGE/usr/share/doc/tapepreserve/README.md"
install -m 644 LICENCIAS.md "$STAGE/usr/share/doc/tapepreserve/LICENCIAS.md"
install -m 644 third_party/tapecap/LICENSE "$STAGE/usr/share/doc/tapepreserve/LICENSE-tapecap"
install -m 644 third_party/iina-dv-timecode/LICENSE "$STAGE/usr/share/doc/tapepreserve/LICENSE-iina-dv-timecode"

cat > "$STAGE/DEBIAN/control" <<EOF
Package: tapepreserve
Version: ${VERSION}
Section: video
Priority: optional
Architecture: ${ARCH}
Depends: dvgrab, libgtk-3-0 | libgtk-3-0t64, libraw1394-11 | libraw1394-11t64, libavc1394-0 | libavc1394-0t64
Recommends: ffmpeg
Maintainer: Hamilton Castro <hacastro-ia@users.noreply.github.com>
Description: Captura y preservación de cintas MiniDV, Digital8 y HDV por FireWire
 Captura el flujo DV/Digital8 (.dv) o HDV MPEG-2 TS (.m2t) tal como sale de la
 cámara, sin recomprimir. Guarda un maestro completo, lo divide en escenas por
 fecha/hora y timecode (DV por fotograma, HDV por GOP) y genera un informe por
 cinta. Interfaz GTK en español, optimizada para equipos antiguos.
EOF

chmod 755 "$STAGE" "$STAGE/usr" "$STAGE/usr/bin" "$STAGE/usr/share" \
          "$STAGE/usr/share/applications" "$STAGE/usr/share/icons" \
          "$STAGE/usr/share/icons/hicolor" "$STAGE/usr/share/icons/hicolor/scalable" \
          "$STAGE/usr/share/icons/hicolor/scalable/apps" "$STAGE/usr/share/doc" \
          "$STAGE/usr/share/doc/tapepreserve"
chmod 644 "$STAGE/DEBIAN/control"

rm -f "$SALIDA"
if dpkg-deb --help 2>&1 | grep -q -- '--root-owner-group'; then
    dpkg-deb --root-owner-group --build "$STAGE" "$SALIDA" >/dev/null
else
    dpkg-deb --build "$STAGE" "$SALIDA" >/dev/null
fi

echo "   OK: $RAIZ/${SALIDA}"
echo
echo "Instalar en Linux Mint:"
echo "  sudo apt install \"$RAIZ/${SALIDA}\""
echo "Después: menú de aplicaciones -> TapePreserve (o ejecuta: tapepreserve)"
echo
echo "Nota: si /dev/fw0 no es accesible, añade tu usuario al grupo video:"
echo "  sudo usermod -aG video \$USER    (y cierra sesión y vuelve a entrar)"
