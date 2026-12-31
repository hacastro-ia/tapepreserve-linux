#!/bin/bash
#
# configurar_firewire.sh — permisos LIMITADOS para /dev/fw* en Linux.
#
# Qué hace (y SOLO esto):
#   1) Crea /etc/udev/rules.d/60-tapepreserve-firewire.rules con:
#         SUBSYSTEM=="firewire", GROUP="video", MODE="0660"
#      (solo los nodos /dev/fw* del subsistema firewire, accesibles por el grupo video)
#   2) Añade tu usuario al grupo "video"
#   3) Recarga las reglas de udev
#
# Lo que NO hace:
#   - NO ejecuta TapePreserve como root.
#   - NO instala setuid ni cambia propietarios de la aplicación.
#   - NO toca ningún otro dispositivo.
#
# Uso:
#   sudo bash herramientas/configurar_firewire.sh
#   sudo bash herramientas/configurar_firewire.sh --yes
#   sudo bash herramientas/configurar_firewire.sh --usuario mi_usuario
#
set -euo pipefail

USUARIO_OBJETIVO="${SUDO_USER:-}"
CONFIRMAR=1
while [ $# -gt 0 ]; do
    case "$1" in
        --yes|-y) CONFIRMAR=0 ;;
        --usuario)
            shift
            USUARIO_OBJETIVO="${1:-}"
            ;;
        -h|--help)
            echo "Uso: sudo bash herramientas/configurar_firewire.sh [--yes] [--usuario NOMBRE]"
            exit 0
            ;;
        *)
            echo "error: opción desconocida: $1" >&2
            exit 2
            ;;
    esac
    shift
done

if [ "$(uname -s)" != "Linux" ]; then
    echo "error: este script es para Linux." >&2
    exit 1
fi

if [ "$(id -u)" -ne 0 ]; then
    echo "error: este script necesita permisos de administrador para escribir la regla udev y cambiar el grupo." >&2
    echo "       Ejecútalo así:  sudo bash herramientas/configurar_firewire.sh" >&2
    exit 1
fi

if [ -z "$USUARIO_OBJETIVO" ] || [ "$USUARIO_OBJETIVO" = "root" ]; then
    echo "error: ejecútalo con 'sudo' desde tu usuario normal (no como root directo)." >&2
    echo "       O indica el usuario: sudo bash herramientas/configurar_firewire.sh --usuario TU_USUARIO" >&2
    exit 1
fi

if ! id "$USUARIO_OBJETIVO" >/dev/null 2>&1; then
    echo "error: el usuario '$USUARIO_OBJETIVO' no existe." >&2
    exit 1
fi

REGLA="/etc/udev/rules.d/60-tapepreserve-firewire.rules"
echo "Se realizarán SOLO estos cambios limitados:"
echo "  1) Crear ${REGLA} con:"
echo "         SUBSYSTEM==\"firewire\", GROUP=\"video\", MODE=\"0660\""
echo "  2) Añadir el usuario '\$USUARIO_OBJETIVO' al grupo 'video'"
echo "  3) Recargar las reglas de udev (udevadm control --reload-rules y trigger del subsistema firewire)"
echo
echo "La aplicación TapePreserve NO se ejecuta como root ni tendrá setuid."
echo

if [ "$CONFIRMAR" -eq 1 ]; then
    read -r -p "¿Continuar? [s/N] " RESPUESTA
    case "$RESPUESTA" in
        s|S|si|sí|SI|SÍ) ;;
        *) echo "Cancelado."; exit 0 ;;
    esac
fi

if ! getent group video >/dev/null 2>&1; then
    echo "-- Creando el grupo del sistema 'video'..."
    groupadd --system video
fi

echo "-- Escribiendo ${REGLA}..."
cat > "$REGLA" <<'EOF'
# TapePreserve: acceso limitado a los nodos /dev/fw* para el grupo video.
# No ejecuta la aplicación como root.
SUBSYSTEM=="firewire", GROUP="video", MODE="0660"
EOF
chmod 644 "$REGLA"

echo "-- Añadiendo '${USUARIO_OBJETIVO}' al grupo video..."
usermod -aG video "$USUARIO_OBJETIVO"

echo "-- Recargando reglas de udev..."
udevadm control --reload-rules
udevadm trigger --subsystem-match=firewire || true

echo
echo "Hecho. Estado actual:"
ls -l /dev/fw* 2>/dev/null || echo "  (no hay /dev/fw* en este momento; aparecerán al conectar la cámara)"
echo
echo "IMPORTANTE: cierra sesión y vuelve a entrar (o reinicia) para que el grupo 'video'"
echo "se aplique a tu usuario. Comprueba con:  id"
echo
echo "Después podrás ejecutar TapePreserve como usuario normal, sin sudo."
