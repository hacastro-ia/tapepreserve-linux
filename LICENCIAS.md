# Licencias y procedencia del código de terceros

TapePreserve reutiliza código de los siguientes proyectos. Este archivo y las
cabeceras originales de cada archivo se conservan en el repositorio y deben
incluirse también en el paquete final de la aplicación.

## 1. tapecap

- Proyecto: https://github.com/xingrz/tapecap
- Código revisado: rama `master`, commit `826b9a2a1c1982222114de2e52fc0f6652f2a222` (v0.4.0).
- Licencia: **MIT**.
- Texto completo: `third_party/tapecap/LICENSE`.
- Uso en TapePreserve: base de `src/sonda_main.cpp` (orquestación de la captura
  DV/HDV, detección de formato, comandos AV/C y utilidades de estado).

## 2. AVCVideoServices (Apple)

- Origen: Apple **FireWire SDK 26**, `Examples/AVCVideoServices-42`.
- Obtenido por tapecap desde el Internet Archive, ítem
  `13572357-firewiresdk-26` (archivo `13572357-firewiresdk26.dmg`, SHA-256
  `d2e3f21543ca45307e41af51f6e68e1d30ad69ccb13897132259ca2f3877018c`).
- Licencia: **Apple Sample Code License** (texto completo en la cabecera de cada
  archivo de `third_party/AVCVideoServices/`).
- Procedencia y cambios: `third_party/AVCVideoServices/NOTICE.md`.
- Uso en TapePreserve: recepción isócrona FireWire (DV y MPEG-2 TS), gestión de
  conexión y control AV/C.
- Se conservan todos los avisos de copyright y descargos de responsabilidad.

## 3. dvmeta (portado de iina-dv-timecode)

- Proyecto original: https://github.com/xingrz/iina-dv-timecode
- Licencia: **MIT** (texto en `third_party/iina-dv-timecode/LICENSE`).
- Uso en TapePreserve: `src/dvmeta.h` y `src/dvmeta.cpp`, tomados de tapecap,
  que a su vez los portó de iina-dv-timecode. Se conserva la cabecera original.

## 4. Dependencias del sistema en Linux (no se incluyen en el repositorio)

La versión para Linux Mint usa herramientas y bibliotecas del sistema, que se
instalan como paquetes y no se redistribuyen en este repositorio:

- **dvgrab** (obligatorio para capturar): se ejecuta como proceso externo, sin
  modificar su código. Es software libre GPL-2.0 (Dan Dennedy y colaboradores);
  enlaza a su vez con libraw1394, libiec61883 y libavc1394.
- **libraw1394** y **libavc1394**: licencia LGPL (detección de cámara y control
  AV/C en reposo).
- **GTK 3** (y GLib, GObject, GdkPixbuf, Pango, Cairo): LGPL.
- **ffmpeg** (opcional, solo vista previa): se usa el binario instalado en el
  sistema; no se incluye en el repositorio.

El paquete `.deb` generado por `make instalador` declara esas dependencias en
`DEBIAN/control`.

## 5. Código propio de TapePreserve

El código propio de este repositorio (interfaz, indexado, división de escenas,
informes) pertenece a su autor. Esta licencia no se refiere a los componentes
de terceros anteriores.
