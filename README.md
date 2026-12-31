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
5. La **vista previa en vivo** funciona como un segundo monitor incluso sin
   capturar: en modo cámara muestra el directo y en modo VTR muestra la imagen al
   pulsar **Reproducir** (o rebobinar/adelantar), sin crear archivos. Al empezar
   una captura el monitor se detiene y la vista previa pasa a alimentarse del
   maestro en crecimiento; al terminar la captura el monitor se reanuda solo.
6. Elige la **etiqueta de la cinta**, la **carpeta de destino** (`Elegir…`) y el
   **formato** (`Automático → DV / Digital8 → HDV`).
7. Pulsa **● CAPTURAR CINTA**.
8. Al terminar la cinta, pulsa **■ DETENER CAPTURA**.
9. Espera a «Listo: captura y división terminadas.».

> **Importante:** los datos en vivo de la tira LCD (timecode, fecha/hora de
> grabación, duración, tamaño, errores) se actualizan tanto durante el monitor en
> vivo como durante la captura. El monitor usa dvgrab en modo interactivo sin
> enviar `c` y con `-nostop`, escribiendo en stdout para ffmpeg (no crea archivos y
> no mueve la cinta al arrancar: al arrancar pausa la cinta). La vista previa no se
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
    │   ├── <Etiqueta>_escena-001_AAAA-MM-DD_HH-MM-SS.dv | .m2t
    │   ├── <Etiqueta>_escena-002_sin-fecha_TC-HH-MM-SS-FF.dv | .m2t
    │   └── ...
    ├── <Etiqueta>.cinta.json
    ├── informe_<Etiqueta>.txt
    ├── informe_<Etiqueta>.json
    ├── SHA256SUMS.txt
    └── captura.txt
```

- El **maestro** es la copia completa y sin modificar de la cinta.
- Las **escenas** son copias literales de rangos de bytes del maestro, sin
  recodificar, nombradas con la etiqueta de la cinta, el número de escena y la
  fecha/hora de grabación (si no hay fecha se usa `sin-fecha`, y si hay
  timecode se añade `_TC-HH-MM-SS-FF`):
  - DV: límite de fotograma DV (120000 o 144000 bytes).
  - HDV: límite de GOP (inicio de PES de vídeo con `sequence_header` o
    `GOP header`), copiando paquetes TS completos. Si hace falta, se anteponen
    los paquetes PAT y PMT originales del maestro, sin modificar ningún byte.
    Los cortes se colocan en el último inicio de GOP anterior o igual al evento
    detectado (nunca a mitad de GOP).
- **Metadatos**: en HDV Sony se decodifica el flujo privado AUX A1 con el
  mismo formato que `dvgrab 3.5` (`SonyA1`, campos BCD a offsets fijos desde
  el payload PES); se conserva el formato antiguo basado en `0x63` como
  respaldo. En DV se leen los packs VAUX de fecha/hora (`0x62`/`0x63`) y el
  timecode del Subcode (`0x13`).
- Las capturas existentes no se sobrescriben: si la carpeta ya existe se añade
  `_2`, `_3`, … y nunca se reemplaza un maestro existente.
- El informe final incluye tamaño, SHA-256, duración, formato, fecha/hora y
  timecode inicial/final, errores de dvgrab/CC, espacio libre antes y después,
  motivo de parada, lista de escenas con rangos exactos y SHA-256 de cada una.
- `SHA256SUMS.txt` contiene las sumas del maestro y de todas las escenas en
  formato compatible con `sha256sum -c SHA256SUMS.txt` desde la carpeta de la
  cinta.
- **Volver a dividir** vuelve a generar las escenas desde el maestro sin capturar
  y sin modificar el maestro.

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
- Un proceso `ffmpeg` aparte decodifica DV/MPEG-TS y entrega fotogramas RGB de
  560×315 a GTK a la cadencia nativa del flujo (25 o 29,97 fps, `-pix_fmt
  rgb24`). En HDV se usa un solo escalado (1440×1080 → 560×315, aspecto 16:9);
  en DV se respeta el SAR y se encaja con bandas negras.
- La alimentación HDV es continua (paquetes TS completos según van llegando, sin
  esperar al final del GOP): así la imagen no llega a ráfagas. Si al empezar un
  GOP la cola no tiene hueco para un GOP completo, se descarta ese GOP entero,
  nunca un paquete TS suelto a mitad de GOP. En DV se empujan fotogramas
  completos.
- Si `ffmpeg` no está instalado, la aplicación lo indica y la captura sigue igual.
- La cola de vista previa es acotada (4 MB): si se llena, se descartan datos solo
  de la vista previa, nunca la captura. Si ffmpeg termina inesperadamente se
  registra y se reinicia sin afectar a la captura.
- La interfaz guarda siempre el último fotograma recibido y lo pinta en el
  bucle GTK, de modo que no se queda con un fotograma viejo si llegan varios
  seguidos.
- Al detener la captura se envía `SIGTERM` a ffmpeg y, si no termina en 200 ms,
  `SIGKILL`, esperando y recogiendo el proceso (sin zombis).
- **Monitor en vivo sin captura:** mientras no hay captura ni redivisión, la
  aplicación mantiene un `dvgrab -interactive -nostop -card N -guid GUID -format
  raw|hdv -` pasivo que escribe el flujo en stdout (sin archivos) y lo reenvía a
  ffmpeg. También actualiza el timecode y la fecha/hora de la tira LCD. Se detiene
  al iniciar una captura y se vuelve a lanzar al terminar. En modo monitor el
  campo TAMAÑO de la LCD muestra `EN VIVO` (no se escribe nada en disco); durante
  la captura muestra el tamaño legible y los bytes exactos en dos líneas.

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
- HDV con el **payload AUX real de una Sony HVR-Z1J** (bytes reales del flujo):
  fecha `2006-01-01 06:22:41`, timecode `00:06:25:18`, `sceneStart`, y corte
  por cambio de grabación en un inicio de GOP.
- HDV con cambio solo de fecha y timecode continuo, y HDV con marca de inicio de
  escena (`sceneStart`).
- Nombres de escena con etiqueta + número + fecha, y respaldos
  `sin-fecha_TC-...` / `sin-fecha`.
- Re-división sin modificar el maestro (SHA-256 antes y después), lectura de
  `captura.txt` y contenido de `SHA256SUMS.txt`.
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

Probado en este entorno (Linux Mint 22.3 x86_64, GCC, GTK 3, dvgrab 3.5):

- `make probar`: **TODO OK (0 fallo(s))**.
- `make sonda app`: compila y enlaza sin errores.
- `tests/simulacion/probar_simulacion.sh`: **SIMULACIÓN OK** — maestro `.dv` con
  2 escenas y maestro `.m2t` con 2 escenas usando el layout AUX real de dvgrab.
- Maestros reales de **Sony HVR-Z1J HDV-VCR** en `~/TapePreserve` leídos en
  solo lectura: `./build/sonda analizar` muestra fecha/hora y timecode reales
  (`2006-01-01 06:22:41`, timecode `00:06:25:18`, etc.), y la división de una
  copia del maestro de 56 s (`MAESTRO_Cinta_20261231-044124.m2t`) produce
  **5 escenas** con cortes en inicios de GOP, sin cambios en el SHA-256 del
  maestro y con `sha256sum -c SHA256SUMS.txt` correcto.
- **Captura real con la Sony HVR-Z1J HDV-VCR** detectada en `/dev/fw1` (el
  motor la selecciona y pasa `-card 0 -guid 8004601048313ea -format hdv`):
  - `./build/sonda capturar --segundos 15 --formato auto --etiqueta diagnostico
    --destino ~/PruebasCintas`: maestro HDV de 42.734.092 bytes, primera fecha
    `2006-01-01 06:35:50`, primer timecode `00:07:27:24`, 132 paquetes AUX
    Sony A1 decodificados, 1 discontinuidad y **2 escenas**; informe, manifiesto
    y `SHA256SUMS.txt` verificados con `sha256sum -c`.
  - `./build/sonda capturar --segundos 5`: captura de 5,038 s (la duración se
    cuenta desde que dvgrab confirma `Capture Started`).
  - Interfaz GTK real con la cámara: captura, pausa, reanudar y detener; la app
    sigue viva, el LCD muestra timecode/fecha/duración/tamaño/libre/errores en
    vivo y se generan las 2 escenas, el informe, el manifiesto y
    `SHA256SUMS.txt` (JSON válido, escenas literales y `sha256sum -c` correcto).
  - Medición del motor y la vista previa con la cámara real: 177 fotogramas en
    6,1 s (~29 fps), `560×315` RGB24, 0 descartes, 0 procesos ffmpeg/dvgrab
    restantes y 0 zombis al terminar.
  - Monitor en vivo sin capturar con la cámara real: al pulsar Reproducir la
    vista previa muestra la imagen y el LCD actualiza timecode/fecha; al pulsar
    CAPTURAR CINTA se detiene el monitor y captura dvgrab; al terminar se relanza
    el monitor automáticamente. Cierre ordenado sin procesos sobrantes.
- Vista previa medida con la interfaz real: antes se actualizaba a ráfagas
  (38 imágenes distintas en 100 muestras a 10 fps); tras el cambio, 100 de 100
  muestras distintas (actualización continua, sin saltos de varios fotogramas).
- `tests/simulacion/probar_gtk_simulacion.sh`: **GTK SIMULACIÓN OK** con
  `xvfb` y `xdotool` (inicio con clic, detención, 2 escenas, informe y
  aplicación viva).
- `make instalador` e instalación con
  `sudo apt install ./build/tapepreserve_0.4.0_amd64.deb`: paquete `0.4.0`
  instalado y el binario `/usr/bin/tapepreserve` arranca como usuario normal.
- Regla udev `/etc/udev/rules.d/60-tapepreserve-firewire.rules` creada y usuario
  añadido al grupo `video`; `/dev/fw*` queda `root:video 0660`.

**Pendiente en la sesión gráfica del usuario:**

- Cerrar sesión y volver a entrar para que el grupo `video` se aplique a la
  sesión gráfica (en la sesión actual se probó con `sg video`).

Si algo falla en tu Mint, envía el texto completo de los comandos y de la
terminal; la aplicación imprime el registro con el prefijo `[TapePreserve]`.

---

## Limitaciones conocidas

- La detección automática de formato consulta por AV/C el modo de señal de
  salida (opcode `0x78`, el mismo método que usa dvgrab). Algunas cámaras pueden
  reportar mal o no responder: elige `DV / Digital8` o `HDV` manualmente.
- En HDV Sony se interpreta el flujo AUX A1: primero el formato real de
  dvgrab 3.5 (`SonyA1`, verificado en la HVR-Z1J) y como respaldo el formato
  antiguo basado en `0x63`. Cámaras HDV JVC/Canon que no incluyan ese flujo AUX
  solo tendrán el timecode del GOP header si el PMT no anuncia AUX.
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
