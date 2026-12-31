# TapePreserve para Linux Mint

Aplicación de escritorio para **Linux Mint** que digitaliza cintas **MiniDV,
Digital8 y HDV** capturando por FireWire, **sin recomprimir ni transcodificar**:

- **MiniDV / Digital8** → flujo DV original en archivos `.dv`
- **HDV** → MPEG-2 Transport Stream original en archivos `.m2t`

La captura la hace **dvgrab** (`-format raw` para DV/Digital8 y `-format hdv`
para HDV). La detección de la cámara y del puerto FireWire se hace con
**libraw1394 / rom1394**, el transporte en reposo con **libavc1394** y la interfaz
gráfica con **GTK 3**.

Repositorio: **https://github.com/hacastro-ia/tapepreserve-linux**

---

## Instalación paso a paso

### 1. Clonar el repositorio

```sh
cd ~
git clone https://github.com/hacastro-ia/tapepreserve-linux.git
cd tapepreserve-linux
```

También puedes descargar el ZIP desde **Code → Download ZIP**.

### 2. Instalar dependencias en Linux Mint

```sh
sudo apt update
sudo apt install build-essential pkg-config \
                 libgtk-3-dev libraw1394-dev libavc1394-dev \
                 dvgrab ffmpeg git
```

- `dvgrab`: obligatorio, es quien captura.
- `libgtk-3-dev`: interfaz gráfica.
- `libraw1394-dev` y `libavc1394-dev`: detección de la cámara y control AV/C.
- `ffmpeg`: opcional, solo para la vista previa en vivo.

#### Si `apt` dice que no encontró `libgtk-3-dev` o `dvgrab`

`dvgrab` está en el componente **universe** de Ubuntu/Linux Mint. Comprueba tu
sistema y tus repositorios:

```sh
lsb_release -a
uname -r
apt-cache policy dvgrab libgtk-3-dev libraw1394-dev libavc1394-dev
grep -Rhv '^#' /etc/apt/sources.list /etc/apt/sources.list.d/*.list 2>/dev/null | grep -v '^$'
```

Si `apt-cache policy` no muestra ningún `Candidate` o las líneas de Ubuntu no
incluyen `universe`, actívalo y vuelve a actualizar:

```sh
sudo apt update
sudo apt install software-properties-common
sudo add-apt-repository universe
sudo add-apt-repository multiverse
sudo apt update
apt-cache policy dvgrab libgtk-3-dev
sudo apt install build-essential pkg-config libgtk-3-dev libraw1394-dev libavc1394-dev dvgrab ffmpeg git
```

También puedes activar los componentes de Ubuntu (`main`, `universe`, `multiverse`,
`restricted`) desde la aplicación **Fuentes de software** de Linux Mint.

Si `sudo apt update` muestra errores `404`, «Release file expired» o «no se pudo
encontrar el recurso», los repositorios de tu versión de Mint pueden estar
caducados. Envíame la salida completa de los comandos anteriores y te doy el
ajuste exacto.

### 3. Comprobar FireWire y permisos

```sh
ls -l /dev/fw*
lsmod | grep firewire
groups
dvgrab -v
dvgrab --help | head -40
```

La aplicación detecta la cámara en **cualquier** `/dev/fw*` (por ejemplo
`/dev/fw0` o `/dev/fw1`): nunca asume un número fijo. Al puerto encontrado le
corresponde la opción `-card <número>` que se pasa a dvgrab.

Si no existe ningún `/dev/fw*`:

```sh
sudo modprobe firewire-ohci
ls -l /dev/fw*
```

#### Permisos limitados (la aplicación nunca se ejecuta como root)

La aplicación no usa `root`, no tiene setuid y no pide contraseña. Solo necesita
poder abrir el nodo `/dev/fwN` del FireWire.

El script `herramientas/configurar_firewire.sh` hace **solamente** esto, y solo
cuando tú lo ejecutas con `sudo`:

1. Crea `/etc/udev/rules.d/60-tapepreserve-firewire.rules` con:

   ```text
   SUBSYSTEM=="firewire", GROUP="video", MODE="0660"
   ```

2. Añade tu usuario al grupo `video`.
3. Recarga las reglas de udev.

```sh
sudo bash herramientas/configurar_firewire.sh
```

Después **cierra sesión y vuelve a entrar** (o reinicia) y comprueba:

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

### 4. Compilar

```sh
cd ~/tapepreserve-linux

make probar     # pruebas del núcleo de división (sin cámara)
make sonda      # -> build/sonda        (diagnóstico y captura de prueba)
make app        # -> build/tapepreserve (aplicación GTK)
```

Abrir la aplicación:

```sh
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

Después **TapePreserve** aparece en el menú de aplicaciones y también se puede
ejecutar con:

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

## Uso de la aplicación

1. Conecta la cámara al FireWire, enciéndela y ponla en modo **VTR/PLAY** con una
   cinta grabada.
2. Cierra Kdenlive, Shotcut, Kino, dvgrab u otro programa que pueda estar usando
   la cámara.
3. Abre TapePreserve (`./build/tapepreserve` o desde el menú si instalaste el
   `.deb`).
4. En **CÁMARA** deben aparecer el modelo, el fabricante, el nodo FireWire real
   (`/dev/fwN`), el GUID, el formato detectado y el estado.
5. Elige la **etiqueta de la cinta**, la **carpeta de destino** (`Elegir…`) y el
   **formato** (`Automático → DV / Digital8 → HDV`).
6. Pulsa **● CAPTURAR CINTA**.
7. Al terminar la cinta, pulsa **■ DETENER CAPTURA**.
8. Espera a «Listo: captura y división terminadas.».

> **Importante:** la vista previa y los datos en vivo de la tira LCD (timecode,
> fecha/hora de grabación, duración, tamaño, errores) aparecen **al empezar la
> captura** con `● CAPTURAR CINTA`. Los botones de transporte en reposo mueven la
> cinta, pero no inician la captura ni la vista previa. La vista previa tampoco se
> muestra si `ffmpeg` no está instalado.

### Controles de cinta

- **En reposo:** `Rebobinar`, `Atrás`, `Parar`, `Pausa`, `Reproducir`,
  `Adelantar` (AV/C con libavc1394).
- **Durante la captura:** `Pausa/Reanudar` y `Detener captura`. Se envían a dvgrab
  las teclas documentadas `k` (pausa), `p` (play) y `q` (salir y cerrar el
  archivo). Los botones de rebobinar/adelantar/etc. se desactivan mientras se
  captura para no romper el flujo de la cinta.

### Comando exacto que ejecuta dvgrab

Sin pasar por un shell:

```text
dvgrab -interactive -card <puerto> -guid <guid> -format raw|hdv -s 0 -F 0 <ruta_base>-
```

- `-card <puerto>`: índice de tarjeta raw1394 que corresponde a `/dev/fwN` (0, 1,
  …).
- `-guid <guid>`: selecciona la cámara detectada.
- `-format raw`: DV/Digital8 (`.dv`); `-format hdv`: HDV (`.m2t`).
- `-s 0 -F 0`: sin límite de tamaño ni de fotogramas, para que la cinta completa
  quede en un solo maestro. No se usa `-autosplit`.
- La base termina en `-` porque dvgrab añade el número y la extensión: el archivo
  que crea es `<ruta_base>-001.dv` o `<ruta_base>-001.m2t`. Al cerrar, la
  aplicación lo renombra a `<ruta_base>.dv` o `<ruta_base>.m2t` sin modificar
  ningún byte.
- Antes de capturar se ejecutan `dvgrab -v` y `dvgrab --help` para registrar la
  versión instalada y comprobar que esta versión de dvgrab anuncia las opciones
  usadas (`-card`, `-guid`, `-format`, `-interactive`, `-size`).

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
- Las **escenas** son copias literales de rangos de bytes del maestro, sin
  recodificar:
  - DV: límite de fotograma DV (120000 o 144000 bytes).
  - HDV: límite de GOP (inicio de PES de vídeo con `sequence_header` o
    `GOP header`), copiando paquetes TS completos. Si hace falta, se anteponen
    los paquetes PAT y PMT originales del maestro, sin modificar ningún byte.
- Las capturas existentes no se sobrescriben: si la carpeta ya existe se añade
  `_2`, `_3`, … y nunca se reemplaza un maestro existente.
- El informe final incluye tamaño, SHA-256, duración, formato, fecha/hora y
  timecode inicial/final, errores de dvgrab/CC, espacio libre antes y después,
  motivo de parada, lista de escenas con rangos exactos y SHA-256 de cada una.
- **Volver a dividir** vuelve a generar las escenas desde el maestro sin capturar.

### Aviso de espacio libre

- En la interfaz, si quedan menos de **1 GB** libres no se inicia la captura y se
  avisa con un diálogo.
- Entre 1 GB y 15 GB se avisa en el **REGISTRO** («quedan menos de 15 GB…») pero
  no se bloquea la interfaz.
- Durante la captura, si quedan menos de **256 MB** se detiene de forma segura.
- Un minuto de DV ocupa ≈ 216 MB (≈ 13 GB/h) y uno de HDV a 25 Mbit/s ≈ 187 MB
  (≈ 11,25 GB/h).

### Vista previa

- Se lee en **solo lectura** el maestro que dvgrab va creando.
- Un proceso `ffmpeg` aparte decodifica DV/MPEG-TS y entrega fotogramas de
  560×315 a GTK, limitados a 15 fps.
- Si `ffmpeg` no está instalado, la aplicación lo indica y la captura sigue igual.
- La cola de vista previa es acotada (8 MB): si se llena, se descartan datos solo
  de la vista previa, nunca la captura.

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

La sonda usa el mismo motor (dvgrab) que la interfaz.

---

## Pruebas automáticas

### Núcleo (sin cámara)

```sh
make probar
```

`tests/prueba_nucleo.cpp` comprueba:

- DV NTSC de 225 fotogramas con 3 escenas (cambio de fecha/hora + timecode
  reiniciado, y reinicio solo de timecode).
- DV PAL de 60 fotogramas (144000 bytes por fotograma).
- HDV TS sintético de 10 GOPs y 2 escenas: detección de streams, corte en
  frontera de GOP, prefijo PAT/PMT literal, alineación a 188 bytes y copia byte a
  byte.
- Re-división sin modificar el maestro (SHA-256 antes y después) y lectura de
  `captura.txt`.
- Argumentos de dvgrab (`-interactive -card N -guid GUID -format raw|hdv -s 0 -F 0`)
  y lectura de sus líneas de estado/advertencias.

### Simulación de captura con cámara y dvgrab simulados (sin FireWire)

```sh
make sonda
bash tests/simulacion/probar_simulacion.sh
```

Levanta el motor Linux completo con `TAPEPRESERVE_SIMULAR=1` y un
`tests/simulacion/fake_dvgrab.py` que escribe un flujo DV de 90 fotogramas (2
escenas) y un flujo HDV de 10 GOPs (2 escenas). Comprueba que se crean el maestro
`.dv`/`.m2t` y las 2 escenas en cada caso.

### Simulación de la interfaz GTK bajo Xvfb

Requiere `xvfb` y `xdotool`:

```sh
sudo apt install xvfb xdotool
make app
bash tests/simulacion/probar_gtk_simulacion.sh
```

Abre la aplicación simulada, pulsa el botón `CAPTURAR CINTA` con `xdotool`,
espera, vuelve a pulsar para detener y comprueba que la aplicación sigue viva,
que dvgrab simuló la captura y que se generaron 2 escenas y el informe.

---

## Estado de verificación

Probado en **GitHub Actions sobre Ubuntu real (Linux, GCC, GTK 3)** con la
simulación de cámara/dvgrab:

- `make probar`: **TODO OK (0 fallo(s))**.
- `make sonda app`: compila y enlaza con GCC + GTK 3 reales.
- `tests/simulacion/probar_simulacion.sh`: **SIMULACIÓN OK** — maestro `.dv` con
  2 escenas y maestro `.m2t` con 2 escenas.
- `tests/simulacion/probar_gtk_simulacion.sh`: **GTK SIMULACIÓN OK** — la app
  inicia la captura simulada, la detiene, genera 2 escenas y el informe, y
  permanece viva.
- `make instalador`: genera `build/tapepreserve_0.4.0_amd64.deb`.
- Arranque de la interfaz GTK bajo `Xvfb`: permanece abierta.

**Pendiente de probar en tu Linux Mint con hardware real:**

- Compilar y ejecutar en tu versión exacta de Mint (`make app`).
- Capturar con tu cámara **Sony HVR-Z1J HDV-VCR** conectada al nodo real
  (`/dev/fw1` u otro).
- Verificar en vivo timecode, fecha/hora, duración, tamaño, vista previa y
  división de escenas con cintas reales.
- Instalar el `.deb` y abrir la aplicación desde el menú.

Si algo falla en tu Mint, envía el texto completo de los comandos y de la
terminal; la aplicación imprime el registro con el prefijo `[TapePreserve]`.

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
