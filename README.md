# TapePreserve para Linux Mint

Aplicación de escritorio para **Linux Mint** que digitaliza cintas **MiniDV,
Digital8 y HDV** capturando por FireWire, **sin recomprimir ni transcodificar**:

- **MiniDV / Digital8** → flujo DV original en archivos `.dv`
- **HDV** → MPEG-2 Transport Stream original en archivos `.m2t`

Este repositorio es la portación específica para Linux Mint del proyecto original
(macOS 10.13). La captura se hace con **dvgrab**, el transporte y la detección de
la cámara con **libraw1394 / libavc1394**, y la interfaz gráfica con **GTK 3**.

---

## Instalación

### 1. Clonar el repositorio

```sh
cd ~
git clone https://github.com/hacastro-ia/tapepreserve-linux.git
cd tapepreserve-linux
```

También puedes descargar el ZIP desde el botón **Code → Download ZIP**.

### 2. Instalar dependencias en Linux Mint

```sh
sudo apt update
sudo apt install build-essential pkg-config \
                 libgtk-3-dev libraw1394-dev libavc1394-dev \
                 dvgrab ffmpeg git
```

- `dvgrab`: obligatorio, hace la captura.
- `ffmpeg`: opcional, solo para la vista previa en vivo.
- `libgtk-3-dev`: interfaz gráfica.
- `libraw1394-dev` y `libavc1394-dev`: detección de la cámara y control de transporte.

### Si `apt` dice que no encontró `libgtk-3-dev` o `dvgrab`

`dvgrab` está en el componente **universe** de Ubuntu/Linux Mint. Primero comprueba tu sistema y tus repositorios:

```sh
lsb_release -a
uname -r
apt-cache policy dvgrab libgtk-3-dev libraw1394-dev libavc1394-dev
grep -Rhv '^#' /etc/apt/sources.list /etc/apt/sources.list.d/*.list 2>/dev/null | grep -v '^
```sh
ls -l /dev/fw*
lsmod | grep firewire
groups
dvgrab -v
dvgrab --help | head -40
```

La aplicación detecta la cámara en **cualquier** `/dev/fw*` (no asume
`/dev/fw1`) y pasa a dvgrab la tarjeta correcta con `-card <número>`.

Si `/dev/fw0` o `/dev/fw1` no existe:

```sh
sudo modprobe firewire-ohci
```

Si tu usuario no puede abrir el dispositivo (permisos), ejecuta
`herramientas/configurar_firewire.sh` (ver más abajo).

### 4. Compilar y ejecutar

```sh
# Pruebas del núcleo de división (sin cámara)
make probar

# Sonda de línea de comandos (diagnóstico y captura de prueba)
make sonda

# Aplicación gráfica
make app

# Abrir la aplicación
./build/tapepreserve
```

### 5. Crear e instalar el paquete `.deb` (opcional)

```sh
make instalador
```

Genera:

```text
build/tapepreserve_0.4.0_amd64.deb
```

Instalar:

```sh
sudo apt install ./build/tapepreserve_0.4.0_amd64.deb
```

Después **TapePreserve** aparece en el menú de aplicaciones y también puedes
ejecutarlo con:

```sh
tapepreserve
```

El paquete instala:

- `/usr/bin/tapepreserve`
- `/usr/share/applications/tapepreserve.desktop`
- `/usr/share/icons/hicolor/scalable/apps/tapepreserve.svg`
- documentación y licencias en `/usr/share/doc/tapepreserve/`

Depende de `dvgrab`, `libgtk-3-0`, `libraw1394-11` y `libavc1394-0` (con
alternativas `t64` en Ubuntu 24.04 / Linux Mint 22) y recomienda `ffmpeg`.

---

## Permisos limitados para /dev/fw* (la app nunca corre como root)

La aplicación **no se ejecuta como root**, no usa setuid y no pide contraseña.
Solo necesita abrir el nodo FireWire (`/dev/fwN`).

El script `herramientas/configurar_firewire.sh` hace **solamente** esto:

1. Crea `/etc/udev/rules.d/60-tapepreserve-firewire.rules` con:

   ```text
   SUBSYSTEM=="firewire", GROUP="video", MODE="0660"
   ```

2. Añade tu usuario al grupo `video`.
3. Recarga las reglas de udev.

Se ejecuta solo cuando tú lo decides, con `sudo`, y pide confirmación:

```sh
sudo bash herramientas/configurar_firewire.sh
```

Después **cierra sesión y vuelve a entrar** (o reinicia) y comprueba con:

```sh
id
ls -l /dev/fw*
```

Si prefieres hacerlo a mano:

```sh
echo 'SUBSYSTEM=="firewire", GROUP="video", MODE="0660"' | sudo tee /etc/udev/rules.d/60-tapepreserve-firewire.rules
sudo usermod -aG video "$USER"
sudo udevadm control --reload-rules
sudo udevadm trigger --subsystem-match=firewire
```

---

## Uso de la aplicación

1. Conecta la cámara al FireWire, enciéndela y ponla en modo **VTR/PLAY** con una
   cinta grabada.
2. Cierra iMovie, Kdenlive, Shotcut, Kino, dvgrab u otro programa que use la cámara.
3. Abre TapePreserve (`./build/tapepreserve` o desde el menú de aplicaciones si
   instalaste el `.deb`).
4. En **CÁMARA** deben aparecer el modelo, el fabricante, el nodo FireWire real
   (`/dev/fwN`), el GUID, el formato detectado y el estado.
5. Elige la **etiqueta de la cinta**, la **carpeta de destino** (`Elegir…`) y el
   **formato** (`Automático → DV / Digital8 → HDV`).
6. Pulsa **● CAPTURAR CINTA**.
7. Al terminar la cinta, pulsa **■ DETENER CAPTURA**.
8. Espera a «Listo: captura y división terminadas.».


> La vista previa y los datos en vivo de la tira LCD (timecode, fecha/hora de
> grabación, duración, tamaño, errores) aparecen **al empezar la captura** con
> `● CAPTURAR CINTA`. Los botones de transporte en reposo mueven la cinta, pero
> no inician la captura ni la vista previa. La vista previa tampoco se muestra si
> `ffmpeg` no está instalado.

### Controles de cinta

- **En reposo:** `Rebobinar`, `Atrás`, `Parar`, `Pausa`, `Reproducir`,
  `Adelantar` (AV/C con libavc1394).
- **Durante la captura:** `Pausa/Reanudar` y `Detener captura`. Se envían a
  dvgrab las teclas documentadas `k` (pausa), `p` (play) y `q` (salir y cerrar
  el archivo). Rebobinar/adelantar se desactivan para no romper el flujo de la
  cinta.

### Comando exacto que ejecuta dvgrab

La aplicación ejecuta, sin shell intermedio:

```text
dvgrab -interactive -card <puerto> -guid <guid> -format raw|hdv -s 0 -F 0 <ruta_base>-
```

- `-card <puerto>`: índice de tarjeta raw1394 que corresponde a `/dev/fwN`.
- `-guid <guid>`: selecciona la cámara detectada.
- `-format raw`: DV/Digital8 (`.dv`); `-format hdv`: HDV (`.m2t`).
- `-s 0 -F 0`: sin límite de tamaño ni de fotogramas, para que la cinta completa
  quede en un solo maestro. No se usa `-autosplit`.
- dvgrab escribe `<ruta_base>-001.dv|.m2t`; al cerrar, la aplicación lo renombra
  a `<ruta_base>.dv|.m2t` sin modificar ningún byte.
- Antes de capturar se ejecutan `dvgrab -v` y `dvgrab --help` para registrar la
  versión instalada y comprobar que la versión de dvgrab anuncia las opciones
  usadas.

### Archivos generados

```text
<destino>/
└── <Etiqueta>_<AAAAMMDD-HHMMSS>/
    ├── maestro/
    │   └── MAESTRO_<Etiqueta>_<AAAAMMDD-HHMMSS>.dv | .m2t
    ├── escenas/
    │   ├── AAAA-MM-DD_HH-MM-SS.dv | .m2t
    │   └── ...
    ├── <Etiqueta>.cinta.json
    ├── informe_<Etiqueta>.txt
    ├── informe_<Etiqueta>.json
    └── captura.txt
```

- El **maestro** es la copia completa y sin modificar de la cinta.
- Las **escenas** son copias literales de rangos de bytes del maestro:
  - DV: límite de fotograma DV (120000 o 144000 bytes).
  - HDV: límite de GOP (inicio de PES de vídeo con `sequence_header` o
    `GOP header`), copiando paquetes TS completos. Si hace falta, se anteponen
    los paquetes PAT y PMT originales del maestro, sin modificar ningún byte.
- Las capturas existentes no se sobrescriben: si la carpeta ya existe se añade
  `_2`, `_3`, … y nunca se reemplaza un maestro existente.
- El informe final incluye tamaño, SHA-256, duración, formato, fecha/hora y
  timecode inicial/final, errores de dvgrab/CC, espacio libre antes y después,
  motivo de parada, lista de escenas con rangos exactos y SHA-256 de cada una.

### Vista previa

La vista previa es opcional y no bloquea la captura:

- La captura lee en **solo lectura** el archivo maestro que dvgrab va creando.
- Un proceso `ffmpeg` aparte decodifica DV/MPEG-TS y entrega fotogramas de
  560×315 a GTK.
- Si `ffmpeg` no está instalado, la aplicación lo indica y la captura sigue igual.
- La cola de vista previa es acotada (8 MB): si se llena, se descartan solo
  datos de vista previa.

---

## Sonda de línea de comandos

```sh
./build/sonda list
./build/sonda info
./build/sonda transporte play
./build/sonda capturar --segundos 60 --formato auto --etiqueta prueba --destino ~/PruebasCintas
```

Opciones de `capturar`:

- `--segundos N`: duración (60 por defecto).
- `--formato auto|dv|hdv`
- `--etiqueta X`: etiqueta de la cinta.
- `--destino RUTA`: carpeta base de salida.
- `--puerto N`: forzar tarjeta FireWire (0 = `/dev/fw0`, 1 = `/dev/fw1`, …).
- `--guid HEX`: elegir una cámara concreta.

La sonda avisa si hay menos de 15 GB libres y se niega a empezar si hay menos de
1 GB.

---

## Pruebas automáticas

```sh
make probar
```

`tests/prueba_nucleo.cpp` comprueba, sin cámara:

- DV NTSC de 225 fotogramas con 3 escenas (cambio de fecha/hora + timecode
  reiniciado, y reinicio solo de timecode).
- DV PAL de 60 fotogramas (144000 bytes por fotograma).
- HDV TS sintético de 10 GOPs y 2 escenas: detección de streams, corte en
  frontera de GOP, prefijo PAT/PMT literal, alineación a 188 bytes y copia byte
  a byte.
- Re-división sin modificar el maestro (SHA-256 antes y después) y lectura de
  `captura.txt`.
- Argumentos de dvgrab (`-interactive -card N -guid GUID -format raw|hdv -s 0 -F 0`)
  y lectura de sus líneas de estado/advertencias.

---

## Estado de verificación

Probado en el entorno de desarrollo (Windows, sin Linux ni FireWire):

- `tests/prueba_nucleo.cpp`: **TODO OK (0 fallos)**.
- `src/nucleo/motor_linux.cpp`, `dvgrab_util.cpp` y `src/linux/sonda_linux.cpp`:
  compilados con clang contra las cabeceras reales de libraw1394 y libavc1394
  para Linux glibc y musl, **sin errores**.
- `herramientas/crear_deb.sh` y `herramientas/configurar_firewire.sh`:
  sintaxis comprobada con `bash -n`.

**Pendiente de probar en tu Linux Mint:**

- `make app` con GTK 3 y arranque de la interfaz.
- Captura real con dvgrab y tu cámara en `/dev/fw1` (maestro, pausa, parada,
  vista previa).
- Creación e instalación del `.deb`.

Si `make app` o `make sonda` da un error en tu Mint, envía el texto completo del
error tal cual para corregirlo.

---

## Limitaciones conocidas

- La detección automática de formato consulta por AV/C el modo de señal de
  salida (opcode `0x78`, el mismo método que usa dvgrab). Algunas cámaras pueden
  reportar mal o no responder: elige `DV / Digital8` o `HDV` manualmente.
- En HDV, el stream de metadatos AUX que se interpreta es el de Sony. Cámaras
  HDV JVC/Canon que no incluyan ese flujo no darán fecha/timecode y no se
  cortarán automáticamente.
- La duración por escena HDV es estimada; los rangos de bytes del maestro son
  exactos.
- Si el disco de destino es FAT32 se avisa; usa ext4, btrfs, xfs, etc.

---

## Licencias

Ver `LICENCIAS.md`. Resumen:

- `tapecap` (orquestación de captura AV/C y detección de formato): **MIT**.
- `dvmeta` (portado de `iina-dv-timecode`): **MIT**.
- En Linux la captura se hace con **dvgrab** (GPL-2.0, proceso externo del
  sistema, no incluido en este repositorio) y se enlaza con **libraw1394**,
  **libavc1394** (LGPL) y **GTK 3** (LGPL).

```

Si `apt-cache policy` no muestra ningún `Candidate` o las líneas de Ubuntu no incluyen `universe`, habilítalo y actualiza:

```sh
sudo apt update
sudo apt install software-properties-common
sudo add-apt-repository universe
sudo add-apt-repository multiverse
sudo apt update
apt-cache policy dvgrab libgtk-3-dev
sudo apt install build-essential pkg-config libgtk-3-dev libraw1394-dev libavc1394-dev dvgrab ffmpeg git
```

También puedes activar los componentes de Ubuntu (`main`, `universe`, `multiverse`, `restricted`) desde la aplicación **Fuentes de software** de Linux Mint.

Si `sudo apt update` muestra errores `404`, «Release file expired» o «no se pudo encontrar el recurso», los repositorios de tu versión de Mint pueden estar caducados o incompletos. En ese caso envíame la salida completa de:

```sh
lsb_release -a
uname -r
sudo apt update
apt-cache policy dvgrab libgtk-3-dev
grep -Rhv '^#' /etc/apt/sources.list /etc/apt/sources.list.d/*.list 2>/dev/null | grep -v '^
```sh
ls -l /dev/fw*
lsmod | grep firewire
groups
dvgrab -v
dvgrab --help | head -40
```

La aplicación detecta la cámara en **cualquier** `/dev/fw*` (no asume
`/dev/fw1`) y pasa a dvgrab la tarjeta correcta con `-card <número>`.

Si `/dev/fw0` o `/dev/fw1` no existe:

```sh
sudo modprobe firewire-ohci
```

Si tu usuario no puede abrir el dispositivo (permisos), ejecuta
`herramientas/configurar_firewire.sh` (ver más abajo).

### 4. Compilar y ejecutar

```sh
# Pruebas del núcleo de división (sin cámara)
make probar

# Sonda de línea de comandos (diagnóstico y captura de prueba)
make sonda

# Aplicación gráfica
make app

# Abrir la aplicación
./build/tapepreserve
```

### 5. Crear e instalar el paquete `.deb` (opcional)

```sh
make instalador
```

Genera:

```text
build/tapepreserve_0.4.0_amd64.deb
```

Instalar:

```sh
sudo apt install ./build/tapepreserve_0.4.0_amd64.deb
```

Después **TapePreserve** aparece en el menú de aplicaciones y también puedes
ejecutarlo con:

```sh
tapepreserve
```

El paquete instala:

- `/usr/bin/tapepreserve`
- `/usr/share/applications/tapepreserve.desktop`
- `/usr/share/icons/hicolor/scalable/apps/tapepreserve.svg`
- documentación y licencias en `/usr/share/doc/tapepreserve/`

Depende de `dvgrab`, `libgtk-3-0`, `libraw1394-11` y `libavc1394-0` (con
alternativas `t64` en Ubuntu 24.04 / Linux Mint 22) y recomienda `ffmpeg`.

---

## Permisos limitados para /dev/fw* (la app nunca corre como root)

La aplicación **no se ejecuta como root**, no usa setuid y no pide contraseña.
Solo necesita abrir el nodo FireWire (`/dev/fwN`).

El script `herramientas/configurar_firewire.sh` hace **solamente** esto:

1. Crea `/etc/udev/rules.d/60-tapepreserve-firewire.rules` con:

   ```text
   SUBSYSTEM=="firewire", GROUP="video", MODE="0660"
   ```

2. Añade tu usuario al grupo `video`.
3. Recarga las reglas de udev.

Se ejecuta solo cuando tú lo decides, con `sudo`, y pide confirmación:

```sh
sudo bash herramientas/configurar_firewire.sh
```

Después **cierra sesión y vuelve a entrar** (o reinicia) y comprueba con:

```sh
id
ls -l /dev/fw*
```

Si prefieres hacerlo a mano:

```sh
echo 'SUBSYSTEM=="firewire", GROUP="video", MODE="0660"' | sudo tee /etc/udev/rules.d/60-tapepreserve-firewire.rules
sudo usermod -aG video "$USER"
sudo udevadm control --reload-rules
sudo udevadm trigger --subsystem-match=firewire
```

---

## Uso de la aplicación

1. Conecta la cámara al FireWire, enciéndela y ponla en modo **VTR/PLAY** con una
   cinta grabada.
2. Cierra iMovie, Kdenlive, Shotcut, Kino, dvgrab u otro programa que use la cámara.
3. Abre TapePreserve (`./build/tapepreserve` o desde el menú de aplicaciones si
   instalaste el `.deb`).
4. En **CÁMARA** deben aparecer el modelo, el fabricante, el nodo FireWire real
   (`/dev/fwN`), el GUID, el formato detectado y el estado.
5. Elige la **etiqueta de la cinta**, la **carpeta de destino** (`Elegir…`) y el
   **formato** (`Automático → DV / Digital8 → HDV`).
6. Pulsa **● CAPTURAR CINTA**.
7. Al terminar la cinta, pulsa **■ DETENER CAPTURA**.
8. Espera a «Listo: captura y división terminadas.».

### Controles de cinta

- **En reposo:** `Rebobinar`, `Atrás`, `Parar`, `Pausa`, `Reproducir`,
  `Adelantar` (AV/C con libavc1394).
- **Durante la captura:** `Pausa/Reanudar` y `Detener captura`. Se envían a
  dvgrab las teclas documentadas `k` (pausa), `p` (play) y `q` (salir y cerrar
  el archivo). Rebobinar/adelantar se desactivan para no romper el flujo de la
  cinta.

### Comando exacto que ejecuta dvgrab

La aplicación ejecuta, sin shell intermedio:

```text
dvgrab -interactive -card <puerto> -guid <guid> -format raw|hdv -s 0 -F 0 <ruta_base>-
```

- `-card <puerto>`: índice de tarjeta raw1394 que corresponde a `/dev/fwN`.
- `-guid <guid>`: selecciona la cámara detectada.
- `-format raw`: DV/Digital8 (`.dv`); `-format hdv`: HDV (`.m2t`).
- `-s 0 -F 0`: sin límite de tamaño ni de fotogramas, para que la cinta completa
  quede en un solo maestro. No se usa `-autosplit`.
- dvgrab escribe `<ruta_base>-001.dv|.m2t`; al cerrar, la aplicación lo renombra
  a `<ruta_base>.dv|.m2t` sin modificar ningún byte.
- Antes de capturar se ejecutan `dvgrab -v` y `dvgrab --help` para registrar la
  versión instalada y comprobar que la versión de dvgrab anuncia las opciones
  usadas.

### Archivos generados

```text
<destino>/
└── <Etiqueta>_<AAAAMMDD-HHMMSS>/
    ├── maestro/
    │   └── MAESTRO_<Etiqueta>_<AAAAMMDD-HHMMSS>.dv | .m2t
    ├── escenas/
    │   ├── AAAA-MM-DD_HH-MM-SS.dv | .m2t
    │   └── ...
    ├── <Etiqueta>.cinta.json
    ├── informe_<Etiqueta>.txt
    ├── informe_<Etiqueta>.json
    └── captura.txt
```

- El **maestro** es la copia completa y sin modificar de la cinta.
- Las **escenas** son copias literales de rangos de bytes del maestro:
  - DV: límite de fotograma DV (120000 o 144000 bytes).
  - HDV: límite de GOP (inicio de PES de vídeo con `sequence_header` o
    `GOP header`), copiando paquetes TS completos. Si hace falta, se anteponen
    los paquetes PAT y PMT originales del maestro, sin modificar ningún byte.
- Las capturas existentes no se sobrescriben: si la carpeta ya existe se añade
  `_2`, `_3`, … y nunca se reemplaza un maestro existente.
- El informe final incluye tamaño, SHA-256, duración, formato, fecha/hora y
  timecode inicial/final, errores de dvgrab/CC, espacio libre antes y después,
  motivo de parada, lista de escenas con rangos exactos y SHA-256 de cada una.

### Vista previa

La vista previa es opcional y no bloquea la captura:

- La captura lee en **solo lectura** el archivo maestro que dvgrab va creando.
- Un proceso `ffmpeg` aparte decodifica DV/MPEG-TS y entrega fotogramas de
  560×315 a GTK.
- Si `ffmpeg` no está instalado, la aplicación lo indica y la captura sigue igual.
- La cola de vista previa es acotada (8 MB): si se llena, se descartan solo
  datos de vista previa.

---

## Sonda de línea de comandos

```sh
./build/sonda list
./build/sonda info
./build/sonda transporte play
./build/sonda capturar --segundos 60 --formato auto --etiqueta prueba --destino ~/PruebasCintas
```

Opciones de `capturar`:

- `--segundos N`: duración (60 por defecto).
- `--formato auto|dv|hdv`
- `--etiqueta X`: etiqueta de la cinta.
- `--destino RUTA`: carpeta base de salida.
- `--puerto N`: forzar tarjeta FireWire (0 = `/dev/fw0`, 1 = `/dev/fw1`, …).
- `--guid HEX`: elegir una cámara concreta.

La sonda avisa si hay menos de 15 GB libres y se niega a empezar si hay menos de
1 GB.

---

## Pruebas automáticas

```sh
make probar
```

`tests/prueba_nucleo.cpp` comprueba, sin cámara:

- DV NTSC de 225 fotogramas con 3 escenas (cambio de fecha/hora + timecode
  reiniciado, y reinicio solo de timecode).
- DV PAL de 60 fotogramas (144000 bytes por fotograma).
- HDV TS sintético de 10 GOPs y 2 escenas: detección de streams, corte en
  frontera de GOP, prefijo PAT/PMT literal, alineación a 188 bytes y copia byte
  a byte.
- Re-división sin modificar el maestro (SHA-256 antes y después) y lectura de
  `captura.txt`.
- Argumentos de dvgrab (`-interactive -card N -guid GUID -format raw|hdv -s 0 -F 0`)
  y lectura de sus líneas de estado/advertencias.

---

## Estado de verificación

Probado en el entorno de desarrollo (Windows, sin Linux ni FireWire):

- `tests/prueba_nucleo.cpp`: **TODO OK (0 fallos)**.
- `src/nucleo/motor_linux.cpp`, `dvgrab_util.cpp` y `src/linux/sonda_linux.cpp`:
  compilados con clang contra las cabeceras reales de libraw1394 y libavc1394
  para Linux glibc y musl, **sin errores**.
- `herramientas/crear_deb.sh` y `herramientas/configurar_firewire.sh`:
  sintaxis comprobada con `bash -n`.

**Pendiente de probar en tu Linux Mint:**

- `make app` con GTK 3 y arranque de la interfaz.
- Captura real con dvgrab y tu cámara en `/dev/fw1` (maestro, pausa, parada,
  vista previa).
- Creación e instalación del `.deb`.

Si `make app` o `make sonda` da un error en tu Mint, envía el texto completo del
error tal cual para corregirlo.

---

## Limitaciones conocidas

- La detección automática de formato consulta por AV/C el modo de señal de
  salida (opcode `0x78`, el mismo método que usa dvgrab). Algunas cámaras pueden
  reportar mal o no responder: elige `DV / Digital8` o `HDV` manualmente.
- En HDV, el stream de metadatos AUX que se interpreta es el de Sony. Cámaras
  HDV JVC/Canon que no incluyan ese flujo no darán fecha/timecode y no se
  cortarán automáticamente.
- La duración por escena HDV es estimada; los rangos de bytes del maestro son
  exactos.
- Si el disco de destino es FAT32 se avisa; usa ext4, btrfs, xfs, etc.

---

## Licencias

Ver `LICENCIAS.md`. Resumen:

- `tapecap` (orquestación de captura AV/C y detección de formato): **MIT**.
- `dvmeta` (portado de `iina-dv-timecode`): **MIT**.
- En Linux la captura se hace con **dvgrab** (GPL-2.0, proceso externo del
  sistema, no incluido en este repositorio) y se enlaza con **libraw1394**,
  **libavc1394** (LGPL) y **GTK 3** (LGPL).

```

y te doy el ajuste exacto para tu versión de Mint.

### 3. Comprobar la cámara y permisos

```sh
ls -l /dev/fw*
lsmod | grep firewire
groups
dvgrab -v
dvgrab --help | head -40
```

La aplicación detecta la cámara en **cualquier** `/dev/fw*` (no asume
`/dev/fw1`) y pasa a dvgrab la tarjeta correcta con `-card <número>`.

Si `/dev/fw0` o `/dev/fw1` no existe:

```sh
sudo modprobe firewire-ohci
```

Si tu usuario no puede abrir el dispositivo (permisos), ejecuta
`herramientas/configurar_firewire.sh` (ver más abajo).

### 4. Compilar y ejecutar

```sh
# Pruebas del núcleo de división (sin cámara)
make probar

# Sonda de línea de comandos (diagnóstico y captura de prueba)
make sonda

# Aplicación gráfica
make app

# Abrir la aplicación
./build/tapepreserve
```

### 5. Crear e instalar el paquete `.deb` (opcional)

```sh
make instalador
```

Genera:

```text
build/tapepreserve_0.4.0_amd64.deb
```

Instalar:

```sh
sudo apt install ./build/tapepreserve_0.4.0_amd64.deb
```

Después **TapePreserve** aparece en el menú de aplicaciones y también puedes
ejecutarlo con:

```sh
tapepreserve
```

El paquete instala:

- `/usr/bin/tapepreserve`
- `/usr/share/applications/tapepreserve.desktop`
- `/usr/share/icons/hicolor/scalable/apps/tapepreserve.svg`
- documentación y licencias en `/usr/share/doc/tapepreserve/`

Depende de `dvgrab`, `libgtk-3-0`, `libraw1394-11` y `libavc1394-0` (con
alternativas `t64` en Ubuntu 24.04 / Linux Mint 22) y recomienda `ffmpeg`.

---

## Permisos limitados para /dev/fw* (la app nunca corre como root)

La aplicación **no se ejecuta como root**, no usa setuid y no pide contraseña.
Solo necesita abrir el nodo FireWire (`/dev/fwN`).

El script `herramientas/configurar_firewire.sh` hace **solamente** esto:

1. Crea `/etc/udev/rules.d/60-tapepreserve-firewire.rules` con:

   ```text
   SUBSYSTEM=="firewire", GROUP="video", MODE="0660"
   ```

2. Añade tu usuario al grupo `video`.
3. Recarga las reglas de udev.

Se ejecuta solo cuando tú lo decides, con `sudo`, y pide confirmación:

```sh
sudo bash herramientas/configurar_firewire.sh
```

Después **cierra sesión y vuelve a entrar** (o reinicia) y comprueba con:

```sh
id
ls -l /dev/fw*
```

Si prefieres hacerlo a mano:

```sh
echo 'SUBSYSTEM=="firewire", GROUP="video", MODE="0660"' | sudo tee /etc/udev/rules.d/60-tapepreserve-firewire.rules
sudo usermod -aG video "$USER"
sudo udevadm control --reload-rules
sudo udevadm trigger --subsystem-match=firewire
```

---

## Uso de la aplicación

1. Conecta la cámara al FireWire, enciéndela y ponla en modo **VTR/PLAY** con una
   cinta grabada.
2. Cierra iMovie, Kdenlive, Shotcut, Kino, dvgrab u otro programa que use la cámara.
3. Abre TapePreserve (`./build/tapepreserve` o desde el menú de aplicaciones si
   instalaste el `.deb`).
4. En **CÁMARA** deben aparecer el modelo, el fabricante, el nodo FireWire real
   (`/dev/fwN`), el GUID, el formato detectado y el estado.
5. Elige la **etiqueta de la cinta**, la **carpeta de destino** (`Elegir…`) y el
   **formato** (`Automático → DV / Digital8 → HDV`).
6. Pulsa **● CAPTURAR CINTA**.
7. Al terminar la cinta, pulsa **■ DETENER CAPTURA**.
8. Espera a «Listo: captura y división terminadas.».

### Controles de cinta

- **En reposo:** `Rebobinar`, `Atrás`, `Parar`, `Pausa`, `Reproducir`,
  `Adelantar` (AV/C con libavc1394).
- **Durante la captura:** `Pausa/Reanudar` y `Detener captura`. Se envían a
  dvgrab las teclas documentadas `k` (pausa), `p` (play) y `q` (salir y cerrar
  el archivo). Rebobinar/adelantar se desactivan para no romper el flujo de la
  cinta.

### Comando exacto que ejecuta dvgrab

La aplicación ejecuta, sin shell intermedio:

```text
dvgrab -interactive -card <puerto> -guid <guid> -format raw|hdv -s 0 -F 0 <ruta_base>-
```

- `-card <puerto>`: índice de tarjeta raw1394 que corresponde a `/dev/fwN`.
- `-guid <guid>`: selecciona la cámara detectada.
- `-format raw`: DV/Digital8 (`.dv`); `-format hdv`: HDV (`.m2t`).
- `-s 0 -F 0`: sin límite de tamaño ni de fotogramas, para que la cinta completa
  quede en un solo maestro. No se usa `-autosplit`.
- dvgrab escribe `<ruta_base>-001.dv|.m2t`; al cerrar, la aplicación lo renombra
  a `<ruta_base>.dv|.m2t` sin modificar ningún byte.
- Antes de capturar se ejecutan `dvgrab -v` y `dvgrab --help` para registrar la
  versión instalada y comprobar que la versión de dvgrab anuncia las opciones
  usadas.

### Archivos generados

```text
<destino>/
└── <Etiqueta>_<AAAAMMDD-HHMMSS>/
    ├── maestro/
    │   └── MAESTRO_<Etiqueta>_<AAAAMMDD-HHMMSS>.dv | .m2t
    ├── escenas/
    │   ├── AAAA-MM-DD_HH-MM-SS.dv | .m2t
    │   └── ...
    ├── <Etiqueta>.cinta.json
    ├── informe_<Etiqueta>.txt
    ├── informe_<Etiqueta>.json
    └── captura.txt
```

- El **maestro** es la copia completa y sin modificar de la cinta.
- Las **escenas** son copias literales de rangos de bytes del maestro:
  - DV: límite de fotograma DV (120000 o 144000 bytes).
  - HDV: límite de GOP (inicio de PES de vídeo con `sequence_header` o
    `GOP header`), copiando paquetes TS completos. Si hace falta, se anteponen
    los paquetes PAT y PMT originales del maestro, sin modificar ningún byte.
- Las capturas existentes no se sobrescriben: si la carpeta ya existe se añade
  `_2`, `_3`, … y nunca se reemplaza un maestro existente.
- El informe final incluye tamaño, SHA-256, duración, formato, fecha/hora y
  timecode inicial/final, errores de dvgrab/CC, espacio libre antes y después,
  motivo de parada, lista de escenas con rangos exactos y SHA-256 de cada una.

### Vista previa

La vista previa es opcional y no bloquea la captura:

- La captura lee en **solo lectura** el archivo maestro que dvgrab va creando.
- Un proceso `ffmpeg` aparte decodifica DV/MPEG-TS y entrega fotogramas de
  560×315 a GTK.
- Si `ffmpeg` no está instalado, la aplicación lo indica y la captura sigue igual.
- La cola de vista previa es acotada (8 MB): si se llena, se descartan solo
  datos de vista previa.

---

## Sonda de línea de comandos

```sh
./build/sonda list
./build/sonda info
./build/sonda transporte play
./build/sonda capturar --segundos 60 --formato auto --etiqueta prueba --destino ~/PruebasCintas
```

Opciones de `capturar`:

- `--segundos N`: duración (60 por defecto).
- `--formato auto|dv|hdv`
- `--etiqueta X`: etiqueta de la cinta.
- `--destino RUTA`: carpeta base de salida.
- `--puerto N`: forzar tarjeta FireWire (0 = `/dev/fw0`, 1 = `/dev/fw1`, …).
- `--guid HEX`: elegir una cámara concreta.

La sonda avisa si hay menos de 15 GB libres y se niega a empezar si hay menos de
1 GB.

---

## Pruebas automáticas

```sh
make probar
```

`tests/prueba_nucleo.cpp` comprueba, sin cámara:

- DV NTSC de 225 fotogramas con 3 escenas (cambio de fecha/hora + timecode
  reiniciado, y reinicio solo de timecode).
- DV PAL de 60 fotogramas (144000 bytes por fotograma).
- HDV TS sintético de 10 GOPs y 2 escenas: detección de streams, corte en
  frontera de GOP, prefijo PAT/PMT literal, alineación a 188 bytes y copia byte
  a byte.
- Re-división sin modificar el maestro (SHA-256 antes y después) y lectura de
  `captura.txt`.
- Argumentos de dvgrab (`-interactive -card N -guid GUID -format raw|hdv -s 0 -F 0`)
  y lectura de sus líneas de estado/advertencias.

---

## Estado de verificación

Probado en el entorno de desarrollo (Windows, sin Linux ni FireWire):

- `tests/prueba_nucleo.cpp`: **TODO OK (0 fallos)**.
- `src/nucleo/motor_linux.cpp`, `dvgrab_util.cpp` y `src/linux/sonda_linux.cpp`:
  compilados con clang contra las cabeceras reales de libraw1394 y libavc1394
  para Linux glibc y musl, **sin errores**.
- `herramientas/crear_deb.sh` y `herramientas/configurar_firewire.sh`:
  sintaxis comprobada con `bash -n`.

**Pendiente de probar en tu Linux Mint:**

- `make app` con GTK 3 y arranque de la interfaz.
- Captura real con dvgrab y tu cámara en `/dev/fw1` (maestro, pausa, parada,
  vista previa).
- Creación e instalación del `.deb`.

Si `make app` o `make sonda` da un error en tu Mint, envía el texto completo del
error tal cual para corregirlo.

---

## Limitaciones conocidas

- La detección automática de formato consulta por AV/C el modo de señal de
  salida (opcode `0x78`, el mismo método que usa dvgrab). Algunas cámaras pueden
  reportar mal o no responder: elige `DV / Digital8` o `HDV` manualmente.
- En HDV, el stream de metadatos AUX que se interpreta es el de Sony. Cámaras
  HDV JVC/Canon que no incluyan ese flujo no darán fecha/timecode y no se
  cortarán automáticamente.
- La duración por escena HDV es estimada; los rangos de bytes del maestro son
  exactos.
- Si el disco de destino es FAT32 se avisa; usa ext4, btrfs, xfs, etc.

---

## Licencias

Ver `LICENCIAS.md`. Resumen:

- `tapecap` (orquestación de captura AV/C y detección de formato): **MIT**.
- `dvmeta` (portado de `iina-dv-timecode`): **MIT**.
- En Linux la captura se hace con **dvgrab** (GPL-2.0, proceso externo del
  sistema, no incluido en este repositorio) y se enlaza con **libraw1394**,
  **libavc1394** (LGPL) y **GTK 3** (LGPL).
