//
//  motor_linux.cpp — captura Linux usando dvgrab (raw/hdv), con descubrimiento
//  de la cámara en cualquier /dev/fw* y control de cinta por libavc1394.
//
//  Decisiones de esta etapa:
//    - La captura la hace SIEMPRE dvgrab: no se reimplementa con libiec61883.
//    - dvgrab corre en modo interactivo para poder pausar/reanudar/cerrar la
//      captura desde la aplicación con las teclas documentadas por dvgrab:
//        'c' iniciar captura, 'k' pausa, 'p' play, 'q' salir y cerrar archivo.
//    - Se pasa la tarjeta real (-card N) y el GUID de la cámara (-guid HEX);
//      nada de asumir /dev/fw1.
//    - -s 0 -F 0 y sin -autosplit: un solo archivo maestro. dvgrab lo llamará
//      <base>-001.dv|.m2t; al terminar se renombra a <base>.dv|.m2t sin tocar
//      un solo byte.
//    - La aplicación lee SOLO en modo lectura el archivo que dvgrab va creando
//      para mostrar timecode, fecha, duración, tamaño y errores en vivo, y para
//      alimentar la vista previa con ffmpeg. Nunca bloquea ni modifica a dvgrab.
//
#include "nucleo/motor.h"
#include "nucleo/dvgrab_util.h"
#include "nucleo/vista_previa.h"

#include <libraw1394/raw1394.h>
#include <libavc1394/avc1394.h>
#include <libavc1394/avc1394_vcr.h>
#include <libavc1394/rom1394.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <mutex>
#include <signal.h>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

namespace tp {
namespace {

static const uint32_t kCtlVcr = AVC1394_CTYPE_CONTROL |
                                 AVC1394_SUBUNIT_TYPE_TAPE_RECORDER |
                                 AVC1394_SUBUNIT_ID_0;
static const uint32_t kStatVcr = AVC1394_CTYPE_STATUS |
                                  AVC1394_SUBUNIT_TYPE_TAPE_RECORDER |
                                  AVC1394_SUBUNIT_ID_0;

struct NodoFW
{
    int puerto = -1;
    std::string rutaPuerto;     // /dev/fw0, /dev/fw1, ...
    int nodo = 0;               // nodo físico 0..63
    uint64_t guid = 0;
    std::string nombre;
    std::string fabricante;
    bool tiene_vcr = false;
};

struct LiveDatos
{
    tapecap::TapeMeta meta;
    bool hayMeta = false;
    tapecap::HdvStats stats;
    bool hayStats = false;
    uint64_t bytes = 0;
    uint64_t frames = 0;         // fotogramas DV o paquetes TS
    uint64_t pictures = 0;      // HDV: picture_header
    uint64_t ccErrors = 0;
    double fps = 0.0;
    int ancho = 0, alto = 0;
    bool hv = false, ha = false, hx = false;
    int hat = 0;
    size_t frameSize = 0;
};

static double nowMono()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static std::string guidHex(uint64_t guid)
{
    char b[32];
    snprintf(b, sizeof(b), "0x%016llX", (unsigned long long)guid);
    return b;
}

static std::string limpiarTexto(const std::string &s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) b--;
    return s.substr(a, b - a);
}

// Modo de simulación para pruebas sin hardware (CI / desarrollo):
// TAPEPRESERVE_SIMULAR=1, TAPEPRESERVE_SIM_FORMATO=dv|hdv y TAPEPRESERVE_DVGRAB=<fake>.
static bool simulacionActiva()
{
    const char *s = getenv("TAPEPRESERVE_SIMULAR");
    return s && *s && strcmp(s, "0") != 0;
}

// ---------------------------------------------------------------------------
// Puertos FireWire: lista todos los /dev/fwN que reporta libraw1394
// ---------------------------------------------------------------------------
static std::vector<std::pair<int, std::string>> listarPuertosFireWire()
{
    std::vector<std::pair<int, std::string>> res;
    raw1394handle_t h = raw1394_new_handle();
    if (!h) return res;
    struct raw1394_portinfo pinf[16];
    const int n = raw1394_get_port_info(h, pinf, 16);
    for (int i = 0; i < n && i < 16; i++)
        res.push_back(std::make_pair(i, std::string(pinf[i].name)));
    raw1394_destroy_handle(h);
    return res;
}

static std::vector<NodoFW> enumerarNodosEnPuerto(int puerto, const std::string &rutaPuerto)
{
    std::vector<NodoFW> res;
    raw1394handle_t h = raw1394_new_handle_on_port(puerto);
    if (!h) return res;

    const int n = raw1394_get_nodecount(h);
    const int local = (int)(raw1394_get_local_id(h) & 0x3f);
    for (int i = 0; i < n; i++)
    {
        if (i == local) continue;
        rom1394_directory dir;
        memset(&dir, 0, sizeof(dir));
        if (rom1394_get_directory(h, (nodeid_t)i, &dir) < 0)
        {
            rom1394_free_directory(&dir);
            continue;
        }
        if (rom1394_get_node_type(&dir) != ROM1394_NODE_TYPE_AVC)
        {
            rom1394_free_directory(&dir);
            continue;
        }
        NodoFW nodo;
        nodo.puerto = puerto;
        nodo.rutaPuerto = rutaPuerto;
        nodo.nodo = i;
        nodo.guid = (uint64_t)rom1394_get_guid(h, (nodeid_t)i);
        if (dir.label && dir.label[0])
            nodo.nombre = dir.label;
        else
        {
            char b[64];
            snprintf(b, sizeof(b), "Cámara AV/C (modelo 0x%06X)", (unsigned)(dir.model_id & 0xFFFFFF));
            nodo.nombre = b;
        }
        {
            char b[64];
            snprintf(b, sizeof(b), "Fabricante 0x%06X", (unsigned)(dir.vendor_id & 0xFFFFFF));
            nodo.fabricante = b;
        }
        nodo.tiene_vcr = (avc1394_check_subunit_type(h, (nodeid_t)i, AVC1394_SUBUNIT_TYPE_VCR) > 0);
        rom1394_free_directory(&dir);
        res.push_back(nodo);
    }
    raw1394_destroy_handle(h);
    return res;
}

// Si hay nodos con subunidad VCR se devuelven solo esos; si no, todos los AV/C.
static std::vector<NodoFW> enumerarTodosLosNodos(int puertoFiltro)
{
    std::vector<NodoFW> todos;
    if (simulacionActiva())
    {
        NodoFW n;
        n.puerto = 0;
        n.rutaPuerto = "/dev/fw0";
        n.nodo = 0;
        n.guid = 0x0000000000000001ULL;
        n.nombre = "Cámara simulada (TapePreserve)";
        n.fabricante = "Simulación";
        n.tiene_vcr = true;
        todos.push_back(n);
        return todos;
    }
    const std::vector<std::pair<int, std::string>> puertos = listarPuertosFireWire();
    for (size_t i = 0; i < puertos.size(); i++)
    {
        if (puertoFiltro >= 0 && puertos[i].first != puertoFiltro) continue;
        std::vector<NodoFW> ns = enumerarNodosEnPuerto(puertos[i].first, puertos[i].second);
        todos.insert(todos.end(), ns.begin(), ns.end());
    }
    bool hayVcr = false;
    for (size_t i = 0; i < todos.size(); i++) if (todos[i].tiene_vcr) hayVcr = true;
    if (hayVcr)
    {
        todos.erase(std::remove_if(todos.begin(), todos.end(),
                                    [](const NodoFW &x) { return !x.tiene_vcr; }),
                     todos.end());
    }
    return todos;
}

static int elegirNodo(const std::vector<NodoFW> &nodos, uint64_t guid)
{
    if (guid != 0)
    {
        for (size_t i = 0; i < nodos.size(); i++)
            if (nodos[i].guid == guid) return (int)i;
        return -1;
    }
    return nodos.empty() ? -1 : 0;
}

// ---------------------------------------------------------------------------
// AV/C (libavc1394) para detección y transporte en reposo
// ---------------------------------------------------------------------------
static bool detectarHdv(raw1394handle_t h, nodeid_t nodo, bool *consultado)
{
    if (consultado) *consultado = false;
    if (simulacionActiva())
    {
        if (consultado) *consultado = true;
        const char *f = getenv("TAPEPRESERVE_SIM_FORMATO");
        return f && strcmp(f, "hdv") == 0;
    }
    if (!h) return false;
    uint32_t cmd = kStatVcr | AVC1394_VCR_COMMAND_OUTPUT_SIGNAL_MODE | 0xFF;
    quadlet_t resp = avc1394_transaction(h, nodo, cmd, 2);
    if (resp == (quadlet_t)-1 || resp == 0) return false;
    if (consultado) *consultado = true;
    const unsigned op0 = AVC1394_GET_OPERAND0(resp);
    return (op0 == 0x10 || op0 == 0x90 || op0 == 0x1A || op0 == 0x9A);
}

static bool enviarControl(raw1394handle_t h, nodeid_t nodo, uint32_t comando, std::string *detalle)
{
    if (!h)
    {
        if (detalle) *detalle = "sin handle AV/C";
        return false;
    }
    quadlet_t resp = avc1394_transaction(h, nodo, comando, 2);
    if (resp == (quadlet_t)-1 || resp == 0)
    {
        if (detalle) *detalle = "sin respuesta AV/C";
        return false;
    }
    if (AVC1394_MASK_RESPONSE(resp) != AVC1394_RESPONSE_ACCEPTED)
    {
        if (detalle)
        {
            char b[96];
            snprintf(b, sizeof(b), "respuesta AV/C 0x%08X", (unsigned)resp);
            *detalle = b;
        }
        return false;
    }
    return true;
}

static bool enviarPausa(raw1394handle_t h, nodeid_t nodo, std::string *detalle)
{
    if (enviarControl(h, nodo,
        kCtlVcr | AVC1394_VCR_COMMAND_PLAY | AVC1394_VCR_OPERAND_PLAY_FORWARD_PAUSE, detalle))
        return true;
    return enviarControl(h, nodo, kCtlVcr | AVC1394_VCR_COMMAND_WIND | 0x62, detalle);
}

static std::string leerEstadoTransporte(raw1394handle_t h, nodeid_t nodo)
{
    if (simulacionActiva()) return "Detenida";
    if (!h) return "no reportado";
    quadlet_t resp = avc1394_vcr_status(h, nodo);
    if (resp == (quadlet_t)-1 || resp == 0) return "no reportado";
    const unsigned modo = (resp >> 16) & 0xFF;
    const unsigned sub = resp & 0xFF;
    switch (modo)
    {
        case 0xC1: return "Cargando";
        case 0xC2: return "Grabando";
        case 0xC3: return (sub == 0x7D) ? "En pausa" : "Reproduciendo";
        case 0xC4: return "Bobinando";
        default:    return "Detenida";
    }
}

// ---------------------------------------------------------------------------
// Ejecutables y ayuda
// ---------------------------------------------------------------------------
static std::string buscarEjecutable(const char *nombre, const char *envVar)
{
    if (envVar)
    {
        const char *e = getenv(envVar);
        if (e && *e && access(e, X_OK) == 0) return e;
    }
    const char *dirs[] = { "/usr/bin", "/usr/local/bin", "/bin", "/snap/bin", nullptr };
    for (int i = 0; dirs[i]; i++)
    {
        std::string r = std::string(dirs[i]) + "/" + nombre;
        if (access(r.c_str(), X_OK) == 0) return r;
    }
    const char *path = getenv("PATH");
    if (path)
    {
        std::string lista(path);
        size_t i = 0;
        while (i <= lista.size())
        {
            size_t d = lista.find(':', i);
            std::string dir = lista.substr(i, d == std::string::npos ? std::string::npos : d - i);
            if (!dir.empty())
            {
                std::string r = dir + "/" + nombre;
                if (access(r.c_str(), X_OK) == 0) return r;
            }
            if (d == std::string::npos) break;
            i = d + 1;
        }
    }
    return "";
}

static std::string capturarSalida(const std::string &exe, const std::vector<std::string> &args)
{
    int p[2];
    if (pipe(p) != 0) return "";
    std::vector<std::string> todos;
    todos.push_back(exe);
    todos.insert(todos.end(), args.begin(), args.end());
    std::vector<char *> av;
    for (size_t i = 0; i < todos.size(); i++) av.push_back(const_cast<char *>(todos[i].c_str()));
    av.push_back(nullptr);

    pid_t pid = fork();
    if (pid < 0) { close(p[0]); close(p[1]); return ""; }
    if (pid == 0)
    {
        dup2(p[1], STDOUT_FILENO);
        dup2(p[1], STDERR_FILENO);
        close(p[0]); close(p[1]);
        execv(exe.c_str(), av.data());
        _exit(127);
    }
    close(p[1]);
    std::string out;
    char buf[512];
    ssize_t n;
    while ((n = read(p[0], buf, sizeof(buf))) > 0) out.append(buf, (size_t)n);
    close(p[0]);
    int st = 0;
    waitpid(pid, &st, 0);
    return out;
}

// ---------------------------------------------------------------------------
// Lectura en solo lectura del maestro que dvgrab va creando
// ---------------------------------------------------------------------------
static std::vector<std::string> listarFragmentos(const std::string &carpeta, const std::string &nombreBase);

static int tsPayloadStartLocal(const unsigned char *p)
{
    const int afc = (p[3] >> 4) & 0x03;
    if (afc == 1) return 4;
    if (afc == 3)
    {
        const int l = p[4];
        if (5 + l > 188) return -1;
        return 5 + l;
    }
    return -1;
}

// Devuelve true si el paquete TS dado es el inicio de un PES de vídeo que
// contiene un sequence_header (00 00 01 B3) o un GOP header (00 00 01 B8).
// Se usa solo para agrupar la vista previa en GOPs completos.
static bool pesIniciaGop(const unsigned char *p, int videoPid)
{
    if (!p || p[0] != 0x47 || videoPid < 0) return false;
    const int pid = ((p[1] & 0x1f) << 8) | p[2];
    if (pid != videoPid) return false;
    if (((p[1] >> 6) & 1) == 0) return false;
    const int ps = tsPayloadStartLocal(p);
    if (ps < 0 || ps >= 188) return false;
    for (int i = ps; i + 3 < 188; i++)
    {
        if (p[i] == 0x00 && p[i + 1] == 0x00 && p[i + 2] == 0x01 &&
            (p[i + 3] == 0xb3 || p[i + 3] == 0xb8))
            return true;
    }
    return false;
}

// Alimenta la vista previa HDV/TS con un paquete completo. Si la cola no
// tiene hueco al empezar un GOP, se descarta ese GOP entero (nunca un paquete
// suelto a mitad de GOP). Se comparte entre la captura y el monitor en vivo.
static void alimentarVistaHdv(VistaPrevia *vista, const unsigned char *pkt, int videoPid,
                               bool *saltarGop, size_t *gopBytes, size_t *ultimoGopBytes)
{
    if (!vista || !pkt) return;
    if (pesIniciaGop(pkt, videoPid))
    {
        if (*gopBytes > 0) *ultimoGopBytes = *gopBytes;
        *gopBytes = 0;
        const size_t reserva = *ultimoGopBytes > 0
            ? *ultimoGopBytes + *ultimoGopBytes / 2 + 65536
            : (2u * 1024 * 1024);
        if (vista->espacioLibre() < reserva)
        {
            *saltarGop = true;
            vista->registrarDescarte();   // se descarta el GOP completo
        }
        else
        {
            *saltarGop = false;
        }
    }
    if (!*saltarGop)
    {
        if (vista->empujar(pkt, 188))
        {
            *gopBytes += 188;
        }
        else
        {
            // No cabía el resto del GOP: se descarta lo que queda de este GOP
            // y se reanudará en el siguiente inicio de GOP.
            *saltarGop = true;
            vista->registrarDescarte();
        }
    }
}

// Bucle de lectura del monitor en vivo: dvgrab pasivo escribe DV/HDV en stdout
// y se reenvía a ffmpeg (y a los metadatos en vivo de la interfaz) sin escribir
// ningún archivo.
static void bucleMonitorEnVivo(int fd, bool useHdv, VistaPrevia *vista,
                                std::atomic<bool> *parar,
                                const std::function<void(const tapecap::TapeMeta &, bool,
                                                          uint64_t, uint64_t, uint64_t, double)> &publicar)
{
    std::vector<unsigned char> pendiente;
    size_t frameSize = 0;
    bool formatoConocido = !useHdv;
    uint64_t bytes = 0, frames = 0, pictures = 0;
    tapecap::HdvTsParser parser;
    bool saltarGop = false;
    size_t gopBytes = 0, ultimoGopBytes = 0;
    tapecap::TapeMeta meta;
    bool hayMeta = false;
    double ultimaPublicacion = nowMono();
    unsigned char buf[65536];

    while (!parar->load())
    {
        const ssize_t n = read(fd, buf, sizeof(buf));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;   // EOF: dvgrab cerró la salida
        bytes += (uint64_t)n;
        pendiente.insert(pendiente.end(), buf, buf + n);

        if (!formatoConocido && pendiente.size() >= 4)
        {
            if (pendiente[0] == 0x1f && pendiente[1] == 0x07 && pendiente[2] == 0x00) useHdv = false;
            else if (pendiente[0] == 0x47) useHdv = true;
            formatoConocido = true;
        }

        if (useHdv)
        {
            size_t pos = 0;
            while (pendiente.size() - pos >= 188)
            {
                const unsigned char *pkt = pendiente.data() + pos;
                if (pkt[0] == 0x47)
                {
                    parser.Feed(pkt);
                    alimentarVistaHdv(vista, pkt, parser.VideoPid(),
                                       &saltarGop, &gopBytes, &ultimoGopBytes);
                    frames++;
                }
                pos += 188;
            }
            if (pos > 0) pendiente.erase(pendiente.begin(), pendiente.begin() + pos);
            const tapecap::HdvStats st = parser.Stats();
            pictures = st.pictures;
            tapecap::TapeMeta m;
            if (parser.Latest(&m)) { meta = m; hayMeta = true; }
            const double ahora = nowMono();
            if (ahora - ultimaPublicacion >= 0.2)
            {
                ultimaPublicacion = ahora;
                const double fps = (st.haveSeq && st.frameRate > 0) ? st.frameRate : 0.0;
                publicar(meta, hayMeta, bytes, frames, pictures, fps);
            }
        }
        else
        {
            if (frameSize == 0 && pendiente.size() >= 4)
            {
                if (pendiente[0] == 0x1f && pendiente[1] == 0x07 && pendiente[2] == 0x00)
                {
                    const size_t cand = (pendiente[3] & 0x80) ? 144000 : 120000;
                    const size_t alt = (cand == 120000) ? 144000 : 120000;
                    auto cabeceraValida = [&](size_t off) -> bool
                    {
                        return pendiente.size() >= off + 3 &&
                               pendiente[off] == 0x1f && pendiente[off + 1] == 0x07 && pendiente[off + 2] == 0x00;
                    };
                    if (pendiente.size() >= cand + 3)
                        frameSize = cabeceraValida(cand) ? cand : (cabeceraValida(alt) ? alt : cand);
                    else if (cabeceraValida(alt))
                        frameSize = alt;
                }
            }
            if (frameSize > 0)
            {
                size_t pos = 0;
                while (pendiente.size() - pos >= frameSize)
                {
                    const unsigned char *fr = pendiente.data() + pos;
                    if (vista && !vista->empujar(fr, frameSize)) vista->registrarDescarte();
                    tapecap::TapeMeta m;
                    if (tapecap::DvParseFrame(fr, frameSize, &m)) { meta = m; hayMeta = true; }
                    frames++;
                    pos += frameSize;
                }
                if (pos > 0) pendiente.erase(pendiente.begin(), pendiente.begin() + pos);
            }
            const double ahora = nowMono();
            if (ahora - ultimaPublicacion >= 0.2)
            {
                ultimaPublicacion = ahora;
                const double fps = (frameSize == 144000) ? 25.0 : (30000.0 / 1001.0);
                publicar(meta, hayMeta, bytes, frames, 0, fps);
            }
        }
    }
}

static void hiloLecturaArchivo(const std::string &carpetaMaestro, const std::string &nombreBase,
                                const std::string &rutaArchivo, bool useHdv, VistaPrevia *vista,
                                LiveDatos *live, std::mutex *liveMtx, std::atomic<bool> *parar)
{
    int fd = -1;
    uint64_t offset = 0;
    std::vector<unsigned char> pendiente;
    // Vista previa HDV: se alimenta de forma continua, pero si la cola no
    // tiene hueco al empezar un GOP se descarta ese GOP entero (nunca se corta
    // un GOP por la mitad).
    bool saltarGopVista = false;
    size_t gopBytesVista = 0;
    size_t ultimoGopBytesVista = 0;
    uint64_t frames = 0, pictures = 0;
    tapecap::HdvTsParser parser;
    size_t frameSize = 0;
    bool formatoConocido = false;
    tapecap::TapeMeta meta;
    bool hayMeta = false;
    tapecap::HdvStats stats;
    bool hayStats = false;

    while (true)
    {
        if (fd < 0)
        {
            std::string ruta = rutaArchivo;
            if (!existeArchivo(ruta))
            {
                std::vector<std::string> fs = listarFragmentos(carpetaMaestro, nombreBase);
                if (!fs.empty()) ruta = fs[0];
            }
            if (existeArchivo(ruta))
            {
                fd = open(ruta.c_str(), O_RDONLY);
                if (fd >= 0) { offset = 0; pendiente.clear(); }
            }
        }
        if (fd >= 0)
        {
            off_t tam = lseek(fd, 0, SEEK_END);
            if (tam > (off_t)offset)
            {
                lseek(fd, (off_t)offset, SEEK_SET);
                std::vector<unsigned char> buf(256 * 1024);
                while ((off_t)offset < tam)
                {
                    size_t pedir = (size_t)std::min<off_t>((off_t)buf.size(), tam - (off_t)offset);
                    ssize_t n = read(fd, buf.data(), pedir);
                    if (n > 0)
                    {
                        offset += (uint64_t)n;
                        pendiente.insert(pendiente.end(), buf.begin(), buf.begin() + n);
                    }
                    else if (n < 0 && errno == EINTR) continue;
                    else break;
                }
            }
        }

        // El formato real se decide con los primeros bytes recibidos (dvgrab puede
        // cambiar DV -> HDV si detecta HDV por AV/C).
        if (!formatoConocido && pendiente.size() >= 4)
        {
            if (pendiente[0] == 0x1f && pendiente[1] == 0x07 && pendiente[2] == 0x00) useHdv = false;
            else if (pendiente[0] == 0x47) useHdv = true;
            formatoConocido = true;
        }

        if (useHdv)
        {
            size_t pos = 0;
            while (pendiente.size() - pos >= 188)
            {
                const unsigned char *pkt = pendiente.data() + pos;
                if (pkt[0] == 0x47)
                {
                    parser.Feed(pkt);
                    alimentarVistaHdv(vista, pkt, parser.VideoPid(),
                                       &saltarGopVista, &gopBytesVista, &ultimoGopBytesVista);
                    frames++;
                }
                pos += 188;
            }
            if (pos > 0) pendiente.erase(pendiente.begin(), pendiente.begin() + pos);
            stats = parser.Stats();
            hayStats = true;
            pictures = stats.pictures;
            tapecap::TapeMeta m;
            if (parser.Latest(&m)) { meta = m; hayMeta = true; }
        }
        else
        {
            if (frameSize == 0 && pendiente.size() >= 4)
            {
                if (pendiente[0] == 0x1f && pendiente[1] == 0x07 && pendiente[2] == 0x00)
                {
                    // Tamaño según el bit DSF, verificado con la cabecera del siguiente fotograma.
                    const size_t cand = (pendiente[3] & 0x80) ? 144000 : 120000;
                    const size_t alt  = (cand == 120000) ? 144000 : 120000;
                    auto cabeceraValida = [&](size_t off) -> bool
                    {
                        return pendiente.size() >= off + 3 &&
                               pendiente[off] == 0x1f && pendiente[off + 1] == 0x07 && pendiente[off + 2] == 0x00;
                    };
                    if (pendiente.size() >= cand + 3)
                        frameSize = cabeceraValida(cand) ? cand : (cabeceraValida(alt) ? alt : cand);
                    else if (cabeceraValida(alt))
                        frameSize = alt;
                }
                else if (pendiente.size() >= 144000)
                {
                    frameSize = 120000;
                }
            }
            if (frameSize > 0)
            {
                size_t pos = 0;
                while (pendiente.size() - pos >= frameSize)
                {
                    const unsigned char *fr = pendiente.data() + pos;
                    if (vista && !vista->empujar(fr, frameSize))
                        vista->registrarDescarte();
                    tapecap::TapeMeta m;
                    if (tapecap::DvParseFrame(fr, frameSize, &m)) { meta = m; hayMeta = true; }
                    frames++;
                    pos += frameSize;
                }
                if (pos > 0) pendiente.erase(pendiente.begin(), pendiente.begin() + pos);
            }
        }

        {
            std::lock_guard<std::mutex> lk(*liveMtx);
            live->bytes = offset;
            live->frames = frames;
            live->pictures = pictures;
            live->frameSize = frameSize;
            if (hayMeta) { live->meta = meta; live->hayMeta = true; }
            if (hayStats)
            {
                live->stats = stats;
                live->hayStats = true;
                live->ccErrors = stats.ccErrors;
                live->fps = stats.frameRate;
                live->ancho = stats.width;
                live->alto = stats.height;
                live->hv = stats.haveVideo;
                live->ha = stats.haveAudio;
                live->hx = stats.haveAux;
                live->hat = stats.audioStreamType;
            }
        }

        if (parar->load())
        {
            // La última lectura ya se hizo al principio de esta iteración y el
            // proceso dvgrab ya ha terminado; no se espera más para no colgar
            // el join del hilo.
            break;
        }
        usleep(20000);
    }
    if (fd >= 0) close(fd);
}

// ---------------------------------------------------------------------------
// Búsqueda y unión de los archivos <base>-NNN.<ext> de dvgrab
// ---------------------------------------------------------------------------
static std::vector<std::string> listarFragmentos(const std::string &carpeta, const std::string &nombreBase)
{
    std::vector<std::string> r;
    DIR *d = opendir(carpeta.c_str());
    if (!d) return r;
    const std::string pref = nombreBase;
    struct dirent *ent;
    while ((ent = readdir(d)) != nullptr)
    {
        std::string n = ent->d_name;
        if (n.size() > pref.size() && n.compare(0, pref.size(), pref) == 0)
        {
            const char sig = n[pref.size()];
            // dvgrab usa <base>-001.ext; se acepta también <base>001.ext por si
            // alguna versión no inserta el guion.
            if (sig == '-' || (sig >= '0' && sig <= '9'))
                r.push_back(carpeta + "/" + n);
        }
    }
    closedir(d);
    std::sort(r.begin(), r.end());
    return r;
}

static bool concatenarArchivos(const std::vector<std::string> &partes, const std::string &destino,
                                std::string *error)
{
    FILE *out = fopen(destino.c_str(), "wb");
    if (!out)
    {
        if (error) *error = "No se pudo crear '" + destino + "': " + strerror(errno);
        return false;
    }
    std::vector<unsigned char> buf(1024 * 1024);
    for (size_t i = 0; i < partes.size(); i++)
    {
        FILE *in = fopen(partes[i].c_str(), "rb");
        if (!in)
        {
            if (error) *error = "No se pudo leer '" + partes[i] + "': " + strerror(errno);
            fclose(out);
            return false;
        }
        size_t n;
        while ((n = fread(buf.data(), 1, buf.size(), in)) > 0)
        {
            if (fwrite(buf.data(), 1, n, out) != n)
            {
                if (error) *error = "Error al escribir '" + destino + "'";
                fclose(in);
                fclose(out);
                return false;
            }
        }
        fclose(in);
    }
    fflush(out);
    fsync(fileno(out));
    fclose(out);
    return true;
}

static std::string unirArgumentos(const std::vector<std::string> &args)
{
    std::string s;
    for (size_t i = 0; i < args.size(); i++) { if (i) s += " "; s += args[i]; }
    return s;
}

} // namespace

// ---------------------------------------------------------------------------
// Motor
// ---------------------------------------------------------------------------
Motor::Motor()
{
    signal(SIGPIPE, SIG_IGN);   // escribir a la tubería de dvgrab si ya terminó no debe matar la app
}
Motor::~Motor()
{
    detener_monitor_en_vivo();
    pedir_parar_.store(true);
    if (hilo_.joinable()) hilo_.join();
}

bool Motor::iniciar_monitor_en_vivo(uint64_t guid, Formato formato,
                                     const std::string &ruta_ffmpeg, std::string *error)
{
    detener_monitor_en_vivo();
    if (ocupado_.load())
    {
        if (error) *error = "Hay una captura o un proceso en curso.";
        return false;
    }
    if (simulacionActiva())
    {
        if (error) *error = "Monitor en vivo no disponible en modo simulación.";
        return false;
    }
    const std::string dvgrabPath = buscarEjecutable("dvgrab", "TAPEPRESERVE_DVGRAB");
    if (dvgrabPath.empty())
    {
        if (error) *error = "No se encontró dvgrab.";
        return false;
    }
    std::function<void(const unsigned char *, size_t)> cb;
    {
        std::lock_guard<std::mutex> lk(cb_mtx_);
        cb = cb_vista_;
    }
    if (!cb)
    {
        if (error) *error = "No hay callback de vista previa configurado.";
        return false;
    }

    const std::vector<NodoFW> nodos = enumerarTodosLosNodos(-1);
    const int idx = elegirNodo(nodos, guid);
    if (idx < 0)
    {
        if (error) *error = "No se encontró ninguna cámara/grabadora AV/C por FireWire.";
        return false;
    }
    const NodoFW nodo = nodos[(size_t)idx];
    const bool useHdv = (formato == FORMATO_HDV);

    VistaPrevia *vista = new VistaPrevia();
    std::string ferr;
    if (!vista->iniciar(ruta_ffmpeg, useHdv, cb, &ferr))
    {
        delete vista;
        if (error) *error = ferr;
        return false;
    }

    int p[2] = { -1, -1 };
    int pin[2] = { -1, -1 };
    if (pipe(p) != 0)
    {
        delete vista;
        if (error) *error = "No se pudo crear la tubería del monitor.";
        return false;
    }
    if (pipe(pin) != 0)
    {
        close(p[0]); close(p[1]);
        delete vista;
        if (error) *error = "No se pudo crear la tubería de entrada del monitor.";
        return false;
    }
    const int fds[] = { p[0], p[1], pin[0], pin[1] };
    for (int k = 0; k < 4; k++)
    {
        const int fl = fcntl(fds[k], F_GETFD);
        if (fl >= 0) fcntl(fds[k], F_SETFD, fl | FD_CLOEXEC);
    }

    // dvgrab en modo interactivo SIN enviar la tecla 'c': establece la conexión
    // CMP correcta con el nodo real, pausa la cinta al arrancar y escribe los
    // fotogramas que reciba en stdout (sin crear archivos). -nostop evita que
    // al cerrar el monitor se detenga la cámara/cinta. Con esto se ve el directo
    // en modo cámara y la reproducción cuando se pulsa Reproducir en la app.
    std::vector<std::string> todos;
    todos.push_back(dvgrabPath);
    todos.push_back("-interactive");
    todos.push_back("-nostop");
    todos.push_back("-card");
    todos.push_back(std::to_string(nodo.puerto));
    todos.push_back("-guid");
    todos.push_back(guidHex(nodo.guid));
    todos.push_back("-format");
    todos.push_back(useHdv ? "hdv" : "raw");
    todos.push_back("-");
    std::vector<char *> argv;
    for (size_t i = 0; i < todos.size(); i++) argv.push_back(const_cast<char *>(todos[i].c_str()));
    argv.push_back(nullptr);

    const pid_t pid = fork();
    if (pid < 0)
    {
        close(p[0]); close(p[1]);
        close(pin[0]); close(pin[1]);
        delete vista;
        if (error) *error = "No se pudo crear el proceso dvgrab del monitor.";
        return false;
    }
    if (pid == 0)
    {
        dup2(pin[0], STDIN_FILENO);
        dup2(p[1], STDOUT_FILENO);
        const int dn = open("/dev/null", O_WRONLY);
        if (dn >= 0) dup2(dn, STDERR_FILENO);
        close(pin[0]); close(pin[1]);
        close(p[0]); close(p[1]);
        if (dn >= 0) close(dn);
        execv(dvgrabPath.c_str(), argv.data());
        _exit(127);
    }
    close(p[1]);
    close(pin[0]);

    monitor_pid_ = (int)pid;
    monitor_fd_ = p[0];
    monitor_stdin_fd_ = pin[1];
    monitor_vista_ = vista;
    monitor_parar_.store(false);
    monitor_activo_.store(true);
    log("Monitor en vivo: " + unirArgumentos(todos));

    monitor_hilo_ = std::thread([this, vista, fd = p[0], useHdv]()
    {
        auto publicar = [this, vista](const tapecap::TapeMeta &m, bool hayMeta,
                                       uint64_t bytes, uint64_t frames,
                                       uint64_t pictures, double fps)
        {
            actualizar([&](EstadoMotor &e)
            {
                e.bytes = bytes;
                e.frames = frames;
                e.pictures = pictures;
                if (hayMeta)
                {
                    e.timecode = metaTimecode(m);
                    e.fecha_hora = metaFecha(m);
                }
                if (fps > 0.0)
                {
                    if (pictures > 0) e.duracion_s = (double)pictures / fps;
                    else               e.duracion_s = (double)frames / fps;
                    e.fps = fps;
                }
                e.preview_activa = true;
                e.preview_dropped = vista->descartados();
            });
        };
        bucleMonitorEnVivo(fd, useHdv, vista, &monitor_parar_, publicar);
        monitor_activo_.store(false);
    });
    return true;
}

void Motor::detener_monitor_en_vivo()
{
    std::lock_guard<std::mutex> lk(monitor_mtx_);
    if (monitor_pid_ < 0 && !monitor_hilo_.joinable() && !monitor_vista_ && monitor_stdin_fd_ < 0)
        return;

    monitor_parar_.store(true);
    if (monitor_pid_ > 0)
    {
        const pid_t pid = (pid_t)monitor_pid_;
        kill(pid, SIGTERM);
        int estado = 0;
        bool recogido = false;
        for (int i = 0; i < 30 && !recogido; i++)
        {
            const pid_t r = waitpid(pid, &estado, WNOHANG);
            if (r == pid || (r < 0 && errno == ECHILD)) { recogido = true; break; }
            usleep(10000);
        }
        if (!recogido)
        {
            kill(pid, SIGKILL);
            while (true)
            {
                const pid_t r = waitpid(pid, &estado, 0);
                if (r == pid || (r < 0 && errno != EINTR)) break;
            }
        }
        monitor_pid_ = -1;
    }
    if (monitor_hilo_.joinable()) monitor_hilo_.join();
    if (monitor_fd_ >= 0) { close(monitor_fd_); monitor_fd_ = -1; }
    if (monitor_stdin_fd_ >= 0) { close(monitor_stdin_fd_); monitor_stdin_fd_ = -1; }
    if (monitor_vista_)
    {
        monitor_vista_->detener();
        delete monitor_vista_;
        monitor_vista_ = nullptr;
    }
    monitor_activo_.store(false);
}

void Motor::log(const std::string &linea)
{
    fprintf(stderr, "[TapePreserve] %s\n", linea.c_str());
    fflush(stderr);
    time_t t = time(nullptr);
    struct tm tmv;
    localtime_r(&t, &tmv);
    char h[16];
    snprintf(h, sizeof(h), "%02d:%02d:%02d", tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
    std::lock_guard<std::mutex> lk(estado_mtx_);
    estado_.registro += "[";
    estado_.registro += h;
    estado_.registro += "] ";
    estado_.registro += linea;
    estado_.registro += "\n";
}

void Motor::actualizar(const std::function<void(EstadoMotor &)> &fn)
{
    std::lock_guard<std::mutex> lk(estado_mtx_);
    fn(estado_);
}

EstadoMotor Motor::estado() const
{
    std::lock_guard<std::mutex> lk(estado_mtx_);
    return estado_;
}

void Motor::set_callback_vista(std::function<void(const unsigned char *, size_t)> cb)
{
    std::lock_guard<std::mutex> lk(cb_mtx_);
    cb_vista_ = cb;
}

void Motor::detener_captura() { pedir_parar_.store(true); }
void Motor::pausar() { if (ocupado_.load()) orden_.store(1); }
void Motor::reanudar() { if (ocupado_.load()) orden_.store(2); }

std::vector<InfoDispositivo> Motor::listar_dispositivos()
{
    std::vector<InfoDispositivo> res;
    std::lock_guard<std::mutex> hw(hw_mtx_);
    const std::vector<std::pair<int, std::string>> puertos = listarPuertosFireWire();
    for (size_t i = 0; i < puertos.size(); i++)
    {
        std::vector<NodoFW> nodos = enumerarNodosEnPuerto(puertos[i].first, puertos[i].second);
        for (size_t k = 0; k < nodos.size(); k++)
        {
            InfoDispositivo info;
            info.guid = nodos[k].guid;
            info.nombre = nodos[k].nombre;
            info.fabricante = nodos[k].fabricante;
            info.formato_capacidad = "DV/HDV";
            info.subunidad_cinta = nodos[k].tiene_vcr;
            info.conectada = true;
            info.soporta_fcp = true;
            info.puerto_firewire = nodos[k].puerto;
            info.ruta_dispositivo = nodos[k].rutaPuerto;
            res.push_back(info);
        }
    }
    return res;
}

bool Motor::consultar_dispositivo(uint64_t guid, InfoDispositivo *out, std::string *error)
{
    if (!out) return false;
    std::lock_guard<std::mutex> hw(hw_mtx_);
    if (ocupado_.load())
    {
        if (error) *error = "Hay una captura o un proceso en curso.";
        return false;
    }

    std::vector<NodoFW> nodos = enumerarTodosLosNodos(-1);
    const int idx = elegirNodo(nodos, guid);
    if (idx < 0)
    {
        if (error) *error = "No se encontró ninguna cámara/grabadora AV/C por FireWire. Comprueba /dev/fw*, firewire-ohci y el grupo video.";
        return false;
    }
    const NodoFW &nodo = nodos[(size_t)idx];

    out->guid = nodo.guid;
    out->nombre = nodo.nombre;
    out->fabricante = nodo.fabricante;
    out->formato_capacidad = "DV/HDV";
    out->subunidad_cinta = nodo.tiene_vcr;
    out->conectada = true;
    out->soporta_fcp = true;
    out->puerto_firewire = nodo.puerto;
    out->ruta_dispositivo = nodo.rutaPuerto;
    out->info_ok = true;
    out->timecode = "--:--:--:--";
    out->detalle.clear();

    if (simulacionActiva())
    {
        bool consultado = false;
        const bool esHdv = detectarHdv(nullptr, 0, &consultado);
        out->formato_actual = consultado ? (esHdv ? FORMATO_HDV : FORMATO_DV) : FORMATO_AUTO;
        out->estado_transporte = "Detenida";
        out->timecode = "00:00:00:00";
        out->info_ok = true;
        return true;
    }

    raw1394handle_t h = raw1394_new_handle_on_port(nodo.puerto);
    if (!h)
    {
        if (error) *error = "No se pudo abrir " + nodo.rutaPuerto + ".";
        return false;
    }
    bool consultado = false;
    bool esHdv = detectarHdv(h, (nodeid_t)nodo.nodo, &consultado);
    if (consultado)
        out->formato_actual = esHdv ? FORMATO_HDV : FORMATO_DV;
    else
        out->formato_actual = FORMATO_AUTO;
    out->estado_transporte = leerEstadoTransporte(h, (nodeid_t)nodo.nodo);
    {
        // Timecode actual de la cinta por AV/C (en reposo; durante la captura
        // la tira LCD lo toma del flujo capturado).
        char tc[32] = {0};
        if (avc1394_vcr_get_timecode2(h, (nodeid_t)nodo.nodo, tc) >= 0 && tc[0])
            out->timecode = tc;
    }
    raw1394_destroy_handle(h);
    if (!consultado)
        out->detalle = "La cámara no respondió a la consulta de formato; elige DV o HDV manualmente.";
    return true;
}

bool Motor::comando_transporte(const std::string &comando, uint64_t guid, std::string *error)
{
    std::lock_guard<std::mutex> hw(hw_mtx_);
    if (ocupado_.load())
    {
        if (error) *error = "Detén la captura antes de usar el transporte.";
        return false;
    }

    std::string cmd = comando;
    for (size_t i = 0; i < cmd.size(); i++)
        if (cmd[i] >= 'A' && cmd[i] <= 'Z') cmd[i] = (char)(cmd[i] - 'A' + 'a');

    if (simulacionActiva()) return true;

    std::vector<NodoFW> nodos = enumerarTodosLosNodos(-1);
    const int idx = elegirNodo(nodos, guid);
    if (idx < 0)
    {
        if (error) *error = "No se encontró ninguna cámara/grabadora AV/C por FireWire.";
        return false;
    }
    const NodoFW &nodo = nodos[(size_t)idx];
    raw1394handle_t h = raw1394_new_handle_on_port(nodo.puerto);
    if (!h)
    {
        if (error) *error = "No se pudo abrir " + nodo.rutaPuerto + ".";
        return false;
    }

    bool ok = false;
    std::string detalle;
    const nodeid_t nf = (nodeid_t)nodo.nodo;
    if (cmd == "play" || cmd == "reproducir")
        ok = enviarControl(h, nf, kCtlVcr | AVC1394_VCR_COMMAND_PLAY | AVC1394_VCR_OPERAND_PLAY_FORWARD, &detalle);
    else if (cmd == "atras" || cmd == "reversa" || cmd == "reverse")
        ok = enviarControl(h, nf, kCtlVcr | AVC1394_VCR_COMMAND_PLAY | AVC1394_VCR_OPERAND_PLAY_REVERSE, &detalle);
    else if (cmd == "stop" || cmd == "parar" || cmd == "detener")
        ok = enviarControl(h, nf, kCtlVcr | AVC1394_VCR_COMMAND_WIND | AVC1394_VCR_OPERAND_WIND_STOP, &detalle);
    else if (cmd == "pausa" || cmd == "pause")
        ok = enviarPausa(h, nf, &detalle);
    else if (cmd == "rebobinar" || cmd == "rew" || cmd == "rewind")
        ok = enviarControl(h, nf, kCtlVcr | AVC1394_VCR_COMMAND_WIND | AVC1394_VCR_OPERAND_WIND_REWIND, &detalle);
    else if (cmd == "adelantar" || cmd == "ff" || cmd == "fastforward")
        ok = enviarControl(h, nf, kCtlVcr | AVC1394_VCR_COMMAND_WIND | AVC1394_VCR_OPERAND_WIND_FAST_FORWARD, &detalle);
    else
    {
        detalle = "Comando de transporte desconocido: " + comando;
        ok = false;
    }

    raw1394_destroy_handle(h);
    if (!ok && error) *error = detalle;
    return ok;
}

bool Motor::iniciar_captura(const OpcionesMotor &op, std::string *error)
{
    if (op.destino.empty())
    {
        if (error) *error = "Selecciona primero una carpeta de destino.";
        return false;
    }
    // El monitor en vivo usa el dispositivo; se detiene antes de capturar.
    detener_monitor_en_vivo();
    bool esperado = false;
    if (!ocupado_.compare_exchange_strong(esperado, true))
    {
        if (error) *error = "Ya hay una captura o un proceso en curso.";
        return false;
    }
    pedir_parar_.store(false);
    dispositivo_gone_.store(false);
    orden_.store(0);
    if (hilo_.joinable()) hilo_.join();

    hilo_ = std::thread([this, op]()
    {
        std::string e;
        this->ejecutar_captura(op, &e);
        this->ocupado_.store(false);
    });
    return true;
}

bool Motor::ejecutar_captura(const OpcionesMotor &op, std::string *errorSalida)
{
    {
        std::lock_guard<std::mutex> lk(estado_mtx_);
        EstadoMotor e;
        e.fase = "capturando";
        e.capturando = true;
        e.etiqueta = op.etiqueta;
        estado_ = e;
    }
    log("Buscando cámara/grabadora FireWire y dvgrab…");

    auto fallar = [&](const std::string &msg) -> bool
    {
        {
            std::lock_guard<std::mutex> lk(estado_mtx_);
            estado_.fase = "error";
            estado_.capturando = false;
            estado_.procesando = false;
            estado_.terminado = true;
            estado_.con_error = true;
            estado_.mensaje = msg;
        }
        log("ERROR: " + msg);
        if (errorSalida) *errorSalida = msg;
        return false;
    };

    const std::string dvgrabPath = buscarEjecutable("dvgrab", "TAPEPRESERVE_DVGRAB");
    if (dvgrabPath.empty())
        return fallar("No se encontró dvgrab. Instálalo con: sudo apt install dvgrab");

    // Comprobación de la versión y de las opciones que se van a usar.
    const std::string version = limpiarTexto(capturarSalida(dvgrabPath, { "-v" }));
    const std::string ayuda = capturarSalida(dvgrabPath, { "--help" });
    log("dvgrab: " + (version.empty() ? std::string("(sin salida de dvgrab -v)") : version));
    if (ayuda.find("-interactive") == std::string::npos ||
        ayuda.find("-format") == std::string::npos ||
        ayuda.find("-size") == std::string::npos)
    {
        std::string muestra = ayuda.substr(0, 700);
        return fallar("La versión instalada de dvgrab no anuncia las opciones necesarias (-interactive, -format, -size). Salida de dvgrab --help: " + muestra);
    }
    const bool soportaCard = (ayuda.find("-card") != std::string::npos);
    const bool soportaGuid = (ayuda.find("-guid") != std::string::npos);

    // Buscar la cámara en cualquier /dev/fw* (puerto 0, 1, ...)
    std::vector<NodoFW> nodos = enumerarTodosLosNodos(op.puerto_firewire);
    const int idxNodo = elegirNodo(nodos, op.guid);
    if (idxNodo < 0)
        return fallar("No se encontró ninguna cámara/grabadora AV/C por FireWire. Revisa /dev/fw*, el módulo firewire-ohci y el grupo video.");
    const NodoFW nodo = nodos[(size_t)idxNodo];
    const std::string deviceLabel = nodo.nombre;
    const std::string guidStr = guidHex(nodo.guid);
    log("Cámara: " + deviceLabel + " (" + nodo.fabricante + ", " + nodo.rutaPuerto +
        ", puerto " + std::to_string(nodo.puerto) + ", GUID " + guidStr + ")");
    if (!soportaCard && nodo.puerto != 0)
        return fallar("dvgrab no soporta -card y la cámara está en " + nodo.rutaPuerto + ". Actualiza dvgrab.");

    // Formato
    Formato formato = op.formato;
    if (formato == FORMATO_AUTO)
    {
        bool consultado = false;
        bool esHdv = false;
        if (simulacionActiva())
        {
            esHdv = detectarHdv(nullptr, 0, &consultado);
        }
        else
        {
            raw1394handle_t h = raw1394_new_handle_on_port(nodo.puerto);
            if (h)
            {
                esHdv = detectarHdv(h, (nodeid_t)nodo.nodo, &consultado);
                raw1394_destroy_handle(h);
            }
        }
        if (consultado)
        {
            formato = esHdv ? FORMATO_HDV : FORMATO_DV;
            log(std::string("Formato detectado por AV/C: ") + (esHdv ? "HDV" : "DV/Digital8"));
        }
        else
        {
            formato = FORMATO_DV;
            log("Aviso: la cámara no respondió a la consulta de formato; se intenta DV. Si no llegan datos, elige HDV manualmente.");
        }
    }
    const bool useHdv = (formato == FORMATO_HDV);
    {
        std::lock_guard<std::mutex> lk(estado_mtx_);
        estado_.formato = formato;
        estado_.dispositivo = deviceLabel;
        estado_.guid = guidStr;
    }
    log(std::string("Formato a capturar: ") + (useHdv ? "HDV (MPEG-2 TS bruto → .m2t)" : "DV/Digital8 (DIF bruto → .dv)"));

    // Espacio libre antes de empezar
    unsigned long long libreAntes = 0;
    const bool hayLibreAntes = libreEnRuta(op.destino, &libreAntes, nullptr);
    if (hayLibreAntes)
    {
        log("Espacio libre en destino: " + humanSize(libreAntes));
        if (libreAntes < (unsigned long long)(1024ULL * 1024 * 1024))
            return fallar("No hay espacio suficiente en el destino (" + humanSize(libreAntes) +
                           " libres). Se necesita al menos 1 GB.");
        if (libreAntes < (unsigned long long)(15ULL * 1024 * 1024 * 1024))
            log("Aviso: quedan menos de 15 GB libres; una cinta completa puede no caber.");
    }

    // Carpeta única: nunca se sobrescribe una captura existente
    const std::string etiqueta = op.etiqueta.empty() ? std::string("Cinta") : op.etiqueta;
    const std::string etiquetaSegura = sanitizarEtiqueta(etiqueta);
    const std::string ts = fechaCompactaLocal();
    const std::string baseNombre = etiquetaSegura + "_" + ts;
    std::string carpeta = op.destino + "/" + baseNombre;
    for (int n = 2; existeDirectorio(carpeta) || existeArchivo(carpeta); n++)
        carpeta = op.destino + "/" + baseNombre + "_" + std::to_string(n);

    std::string errDir;
    if (!crearDirectorios(carpeta + "/maestro", &errDir) || !crearDirectorios(carpeta + "/escenas", &errDir))
        return fallar("No se pudo crear la carpeta de salida: " + errDir);

    const std::string ext = useHdv ? ".m2t" : ".dv";
    const std::string nombreMaestroBase = "MAESTRO_" + etiquetaSegura + "_" + ts;
    const std::string baseRuta = carpeta + "/maestro/" + nombreMaestroBase;
    std::string maestro = baseRuta + ext;
    if (existeArchivo(maestro))
        return fallar("Ya existe el maestro '" + maestro + "'; no se sobrescribe.");

    {
        std::lock_guard<std::mutex> lk(estado_mtx_);
        estado_.ruta_maestro = maestro;
        estado_.ruta_maestro_parcial = baseRuta + "-001" + ext;
        estado_.carpeta_cinta = carpeta;
    }

    // Vista previa opcional, alimentada desde el archivo en crecimiento
    VistaPrevia vista;
    std::function<void(const unsigned char *, size_t)> cbVista;
    {
        std::lock_guard<std::mutex> lk(cb_mtx_);
        cbVista = cb_vista_;
    }
    bool vistaActiva = false;
    if (op.vista_previa)
    {
        if (cbVista)
        {
            std::string ferr;
            vistaActiva = vista.iniciar(op.ruta_ffmpeg, useHdv, cbVista, &ferr);
            if (vistaActiva) log("Vista previa activa (se alimenta del maestro en crecimiento).");
            else              log("Vista previa no disponible: " + ferr);
        }
        else
        {
            log("Vista previa no configurada; se captura sin vista previa.");
        }
    }
    {
        std::lock_guard<std::mutex> lk(estado_mtx_);
        estado_.preview_activa = vistaActiva;
    }

    // Argumentos de dvgrab
    tp::dvgrab::Opciones dop;
    dop.puerto = soportaCard ? nodo.puerto : -1;
    dop.guid = soportaGuid ? nodo.guid : 0;
    dop.hdv = useHdv;
    dop.base = baseRuta;
    const std::vector<std::string> args = tp::dvgrab::construirArgumentos(dop);
    std::vector<std::string> todos;
    todos.push_back(dvgrabPath);
    todos.insert(todos.end(), args.begin(), args.end());
    std::vector<char *> argv;
    for (size_t i = 0; i < todos.size(); i++) argv.push_back(const_cast<char *>(todos[i].c_str()));
    argv.push_back(nullptr);
    log("Ejecutando: " + unirArgumentos(todos));

    int inPipe[2] = { -1, -1 };
    int outPipe[2] = { -1, -1 };
    if (pipe(inPipe) != 0 || pipe(outPipe) != 0)
    {
        if (inPipe[0] >= 0) { close(inPipe[0]); close(inPipe[1]); }
        if (outPipe[0] >= 0) { close(outPipe[0]); close(outPipe[1]); }
        vista.detener();
        return fallar("No se pudieron crear las tuberías para dvgrab.");
    }

    pid_t pid = fork();
    if (pid < 0)
    {
        close(inPipe[0]); close(inPipe[1]);
        close(outPipe[0]); close(outPipe[1]);
        vista.detener();
        return fallar("No se pudo crear el proceso dvgrab.");
    }
    if (pid == 0)
    {
        dup2(inPipe[0], STDIN_FILENO);
        dup2(outPipe[1], STDOUT_FILENO);
        dup2(outPipe[1], STDERR_FILENO);
        close(inPipe[0]); close(inPipe[1]);
        close(outPipe[0]); close(outPipe[1]);
        execv(dvgrabPath.c_str(), argv.data());
        _exit(127);
    }
    close(inPipe[0]);
    close(outPipe[1]);
    const int fdEscritura = inPipe[1];
    const int fdLectura = outPipe[0];

    std::atomic<bool> dvgrabListo{false};
    std::atomic<bool> capturaIniciada{false};
    std::atomic<uint64_t> dvgrabPerdidos{0};
    std::atomic<uint64_t> dvgrabDanados{0};
    std::mutex salidaMtx;
    std::string ultimoErrorDvgrab;

    // Hilo que lee la salida de dvgrab
    std::thread hiloSalida([&]()
    {
        char buf[1024];
        std::string acum;
        ssize_t n;
        while (true)
        {
            n = read(fdLectura, buf, sizeof(buf));
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;
            for (ssize_t i = 0; i < n; i++)
            {
                const char c = buf[i];
                if (c == '\n' || c == '\r')
                {
                    if (!acum.empty())
                    {
                        tp::dvgrab::Linea l = tp::dvgrab::interpretarLinea(acum);
                        acum.clear();
                        if (l.texto.empty()) continue;
                        if (l.esAdvertenciaPerdidos)
                        {
                            dvgrabPerdidos.fetch_add(l.perdidos);
                            log("dvgrab: " + l.texto);
                        }
                        else if (l.esAdvertenciaDanados)
                        {
                            dvgrabDanados.fetch_add(l.danados);
                            log("dvgrab: " + l.texto);
                        }
                        else if (l.esEstadoFinal)
                        {
                            log("dvgrab: " + l.texto);
                        }
                        else if (l.esError)
                        {
                            {
                                std::lock_guard<std::mutex> lk(salidaMtx);
                                ultimoErrorDvgrab = l.texto;
                            }
                            log("dvgrab: " + l.texto);
                        }
                        else if (l.texto.find("Going interactive") != std::string::npos)
                        {
                            dvgrabListo.store(true);
                            log("dvgrab listo (modo interactivo).");
                        }
                        else if (l.texto.find("Capture Started") != std::string::npos ||
                                 l.texto.find("Capture Stopped") != std::string::npos ||
                                 l.texto.find("frame dropped") != std::string::npos ||
                                 l.texto.find("damaged frame") != std::string::npos ||
                                 l.texto.find("buffer underrun") != std::string::npos ||
                                 l.texto.find("Warning:") != std::string::npos)
                        {
                            if (l.texto.find("Capture Started") != std::string::npos)
                                capturaIniciada.store(true);
                            log("dvgrab: " + l.texto);
                        }
                        else if (l.texto[0] == '"' && l.texto.find(" sec") != std::string::npos)
                        {
                            // Línea de estado interactivo de dvgrab (se repite 8 veces por segundo).
                        }
                        else
                        {
                            log("dvgrab: " + l.texto);
                        }
                    }
                }
                else if ((unsigned char)c >= 0x20 || c == '\t')
                {
                    acum += c;
                    if (acum.size() > 2000) acum.clear();
                }
            }
        }
    });

    // Hilo que lee el maestro en crecimiento
    LiveDatos live;
    std::mutex liveMtx;
    std::atomic<bool> tailParar{false};
    const std::string rutaArchivoEsperada = baseRuta + "-001" + ext;
    const std::string carpetaMaestro = carpeta + "/maestro";
    std::thread hiloArchivo(hiloLecturaArchivo, carpetaMaestro, nombreMaestroBase, rutaArchivoEsperada,
                             useHdv, vistaActiva ? &vista : nullptr, &live, &liveMtx, &tailParar);

    int estadoHijo = 0;
    bool hijoTerminado = false;

    // Esperar brevemente a que dvgrab entre en modo interactivo y mandar 'c' (capturar)
    for (int i = 0; i < 40 && !dvgrabListo.load(); i++)
    {
        if (waitpid(pid, &estadoHijo, WNOHANG) == pid) { hijoTerminado = true; break; }
        usleep(50 * 1000);
    }
    if (!hijoTerminado)
    {
        const char c = 'c';
        if (write(fdEscritura, &c, 1) == 1)
            log("Captura iniciada con dvgrab (tecla 'c').");
        else
            log("Aviso: no se pudo enviar la tecla 'c' a dvgrab.");
    }

    // El reloj de duración/velocidad empieza cuando dvgrab confirma
    // "Capture Started" (o cuando llegan los primeros bytes), no antes:
    // dvgrab puede tardar 1-2 s en "Waiting for HDV...".
    double inicioMono = 0.0;
    const std::string inicioIso = fechaIsoLocal();
    double ultimaActualizacion = -1.0;
    bool paradaEnviada = false, sigintEnviada = false, sigtermEnviada = false, sigkillEnviada = false;
    bool pausado = false;
    double paradaMono = 0.0;
    std::string motivoParada;
    uint64_t ultimoPreviewDescartado = 0;
    double ultimoLogPreview = -10.0;
    double ultimoIntentoVista = -10.0;

    while (!hijoTerminado)
    {
        if (waitpid(pid, &estadoHijo, WNOHANG) == pid) { hijoTerminado = true; break; }
        if (inicioMono == 0.0 && capturaIniciada.load()) inicioMono = nowMono();

        if (op.duracion_max_s > 0 && motivoParada.empty() && inicioMono > 0.0 &&
            (nowMono() - inicioMono) >= (double)op.duracion_max_s)
        {
            motivoParada = "duración máxima alcanzada";
            pedir_parar_.store(true);
        }

        if (pedir_parar_.load() && !paradaEnviada)
        {
            paradaEnviada = true;
            paradaMono = nowMono();
            if (motivoParada.empty()) motivoParada = "detenida por el usuario";
            uint64_t b = 0;
            {
                std::lock_guard<std::mutex> lk(liveMtx);
                b = live.bytes;
            }
            if (b > 0)
            {
                const char q = 'q';
                if (write(fdEscritura, &q, 1) == 1)
                    log("Pidiendo a dvgrab que cierre el archivo maestro (tecla 'q')…");
                else
                {
                    log("Aviso: no se pudo enviar la tecla 'q' a dvgrab; se envía SIGINT.");
                    kill(pid, SIGINT);
                    sigintEnviada = true;
                }
            }
            else
            {
                log("Deteniendo dvgrab antes de recibir datos…");
            }
            if (b == 0)
            {
                kill(pid, SIGINT);
                sigintEnviada = true;
            }
        }

        if (paradaEnviada)
        {
            const double espera = nowMono() - paradaMono;
            if (espera > 3.0 && !sigintEnviada)
            {
                kill(pid, SIGINT);
                sigintEnviada = true;
                log("dvgrab no cerró en 3 s; se envía SIGINT.");
            }
            if (espera > 6.0 && !sigtermEnviada)
            {
                kill(pid, SIGTERM);
                sigtermEnviada = true;
                log("dvgrab no cerró en 6 s; se envía SIGTERM.");
            }
            if (espera > 9.0 && !sigkillEnviada)
            {
                kill(pid, SIGKILL);
                sigkillEnviada = true;
                log("dvgrab no cerró en 9 s; se envía SIGKILL.");
            }
            if (espera > 12.0)
            {
                if (!sigkillEnviada)
                {
                    kill(pid, SIGKILL);
                    sigkillEnviada = true;
                    log("dvgrab no cerró en 12 s; se envía SIGKILL forzado.");
                }
                log("ERROR: dvgrab no terminó tras 12 s; se fuerza el cierre.");
                motivoParada = "tiempo de espera agotado al detener dvgrab";
                break;
            }
        }

        // Pausa / reanudar a través del propio dvgrab (teclas documentadas 'k' y 'p').
        const int ord = orden_.exchange(0);
        if (ord == 1)
        {
            const char k = 'k';
            if (write(fdEscritura, &k, 1) == 1)
            {
                pausado = true;
                log("Pausa enviada a dvgrab (tecla 'k').");
            }
            else
            {
                log("Aviso: no se pudo enviar la pausa a dvgrab.");
            }
        }
        else if (ord == 2)
        {
            const char pp = 'p';
            if (write(fdEscritura, &pp, 1) == 1)
            {
                pausado = false;
                log("Reproducción enviada a dvgrab (tecla 'p').");
            }
            else
            {
                log("Aviso: no se pudo enviar la reproducción a dvgrab.");
            }
        }

        const double ahora = nowMono();
        if (ahora - ultimaActualizacion >= 0.2)
        {
            ultimaActualizacion = ahora;
            LiveDatos ld;
            {
                std::lock_guard<std::mutex> lk(liveMtx);
                ld = live;
            }
            const uint64_t perd = dvgrabPerdidos.load();
            const uint64_t dan = dvgrabDanados.load();
            double dur = 0.0;
            if (useHdv)
            {
                if (ld.hayStats && ld.stats.haveSeq && ld.stats.frameRate > 0)
                    dur = (double)ld.stats.pictures / ld.stats.frameRate;
            }
            else
            {
                const double fps = (ld.frameSize == 144000) ? 25.0 : (30000.0 / 1001.0);
                dur = (double)ld.frames / fps;
            }
            unsigned long long libre = 0;
            const bool hayLibre = libreEnRuta(carpeta, &libre, nullptr);
            if (hayLibre && libre < (unsigned long long)(256ULL * 1024 * 1024))
            {
                motivoParada = "espacio en disco insuficiente";
                log("Aviso: queda menos de 256 MB libres; se detiene la captura de forma segura.");
                pedir_parar_.store(true);
            }

            // Si ffmpeg terminó inesperadamente, se reinicia sin tocar la captura.
            if (vistaActiva && !vista.activa() && (ahora - ultimoIntentoVista) > 2.0)
            {
                ultimoIntentoVista = ahora;
                log("La vista previa se detuvo; reiniciando ffmpeg…");
                std::string ferr;
                vistaActiva = vista.iniciar(op.ruta_ffmpeg, useHdv, cbVista, &ferr);
                ultimoPreviewDescartado = 0;
                if (vistaActiva) log("Vista previa reiniciada.");
                else              log("No se pudo reiniciar la vista previa: " + ferr);
            }
            {
                const uint64_t desc = vista.descartados();
                if (vistaActiva && desc > ultimoPreviewDescartado && (ahora - ultimoLogPreview) >= 2.0)
                {
                    log("Vista previa: " + std::to_string(desc - ultimoPreviewDescartado) +
                        " unidad(es) descartada(s) (la captura continúa).");
                    ultimoPreviewDescartado = desc;
                    ultimoLogPreview = ahora;
                }
            }

            if (inicioMono == 0.0 && ld.bytes > 0) inicioMono = ahora;
            const double transcurrido = (inicioMono > 0.0) ? (ahora - inicioMono) : 0.0;
            const uint64_t bytes = ld.bytes;
            actualizar([&](EstadoMotor &e)
            {
                e.bytes = bytes;
                e.frames = ld.frames;
                e.pictures = ld.pictures;
                e.dropped = perd + dan;
                e.wrong_mode = 0;
                e.cc_errors = ld.ccErrors;
                e.duracion_s = dur;
                e.velocidad_mb_s = transcurrido > 0.2 ? (double)bytes / transcurrido / 1e6 : 0.0;
                e.pausado = pausado;
                e.preview_activa = vistaActiva;
                e.preview_dropped = vista.descartados();
                e.fps = ld.fps;
                e.ancho = ld.ancho;
                e.alto = ld.alto;
                e.hdv_video = ld.hv;
                e.hdv_audio = ld.ha;
                e.hdv_aux = ld.hx;
                e.hdv_audio_type = ld.hat;
                if (ld.hayMeta)
                {
                    e.timecode = metaTimecode(ld.meta);
                    e.fecha_hora = metaFecha(ld.meta);
                }
                if (hayLibre) { e.libre_bytes = libre; e.libre_ok = true; }
            });
        }
        usleep(30000);
    }

    // Si se salió del bucle sin haber recogido a dvgrab (tiempo agotado),
    // se mata y se recoge aquí antes de cerrar tuberías y unir los hilos.
    if (!hijoTerminado)
    {
        if (!sigkillEnviada) kill(pid, SIGKILL);
        while (true)
        {
            const pid_t r = waitpid(pid, &estadoHijo, 0);
            if (r == pid || (r < 0 && errno != EINTR)) break;
        }
        hijoTerminado = true;
    }

    // Cerrar tuberías y esperar a los hilos
    const unsigned long long descartadosVista = vista.descartados();
    close(fdEscritura);
    tailParar.store(true);
    hiloArchivo.join();
    hiloSalida.join();
    close(fdLectura);
    vista.detener();
    vistaActiva = false;
    actualizar([](EstadoMotor &e) { e.preview_activa = false; });
    if (descartadosVista > 0)
        log("Vista previa: " + std::to_string(descartadosVista) + " unidad(es) descartada(s) en total.");

    const int codigoSalida = WIFEXITED(estadoHijo) ? WEXITSTATUS(estadoHijo) : -1;
    log("dvgrab terminó con código " + std::to_string(codigoSalida) + ".");

    std::string motivo;
    if (!motivoParada.empty()) motivo = motivoParada;
    else motivo = (codigoSalida == 0) ? "dvgrab terminó" : "dvgrab terminó con error";

    std::string errorDvgrab;
    {
        std::lock_guard<std::mutex> lk(salidaMtx);
        errorDvgrab = ultimoErrorDvgrab;
    }
    if (!errorDvgrab.empty() && codigoSalida != 0)
        motivo += " — " + errorDvgrab;

    // Localizar el/los archivo(s) que creó dvgrab: <base>-NNN.<ext>
    std::vector<std::string> fragmentos = listarFragmentos(carpeta + "/maestro", nombreMaestroBase);
    if (fragmentos.empty())
    {
        return fallar("dvgrab no creó ningún archivo de captura (" + motivo + "). " +
                       (errorDvgrab.empty() ? std::string() : ("dvgrab: " + errorDvgrab)));
    }

    // El formato real se toma del contenido del primer fragmento: dvgrab puede
    // cambiar DV -> HDV si su consulta AV/C detecta HDV.
    {
        unsigned char cab[3] = { 0, 0, 0 };
        FILE *ft = fopen(fragmentos[0].c_str(), "rb");
        if (ft)
        {
            if (fread(cab, 1, 3, ft) != 3)
            {
                cab[0] = 0; cab[1] = 0; cab[2] = 0;
            }
            fclose(ft);
        }
        if (cab[0] == 0x1f && cab[1] == 0x07 && cab[2] == 0x00 && formato != FORMATO_DV)
        {
            formato = FORMATO_DV;
            log("Aviso: dvgrab generó un flujo DV; se procesa como DV/Digital8.");
        }
        else if (cab[0] == 0x47 && formato != FORMATO_HDV)
        {
            formato = FORMATO_HDV;
            log("Aviso: dvgrab cambió el formato a HDV; se procesa como HDV (.m2t).");
        }
        const bool hdvReal = (formato == FORMATO_HDV);
        const std::string extFinal = hdvReal ? ".m2t" : ".dv";
        maestro = baseRuta + extFinal;
        if (existeArchivo(maestro))
            return fallar("Ya existe el maestro '" + maestro + "'; no se sobrescribe.");
        {
            std::lock_guard<std::mutex> lk(estado_mtx_);
            estado_.formato = formato;
            estado_.ruta_maestro = maestro;
        }
    }

    if (fragmentos.size() == 1)
    {
        if (rename(fragmentos[0].c_str(), maestro.c_str()) != 0)
            return fallar("No se pudo renombrar el archivo de dvgrab: " + std::string(strerror(errno)));
    }
    else
    {
        // No debería ocurrir con -s 0 -F 0 y sin -autosplit. Si ocurre, se unen
        // en orden sin modificar ningún byte y se conservan los fragmentos.
        log("Aviso: dvgrab creó " + std::to_string(fragmentos.size()) +
            " fragmentos; se unen en un solo maestro y se conservan los originales.");
        std::string errConcat;
        if (!concatenarArchivos(fragmentos, maestro, &errConcat))
            return fallar("No se pudieron unir los fragmentos de dvgrab: " + errConcat);
    }

    const uint64_t bytes = tamanoArchivo(maestro);
    const uint64_t perd = dvgrabPerdidos.load();
    const uint64_t dan = dvgrabDanados.load();
    LiveDatos liveFinal;
    {
        std::lock_guard<std::mutex> lk(liveMtx);
        liveFinal = live;
    }
    unsigned long long libreDespues = 0;
    const bool hayLibreDespues = libreEnRuta(carpeta, &libreDespues, nullptr);
    log("Captura terminada: " + humanSize(bytes) + " (" + std::to_string(bytes) + " bytes).");

    {
        std::lock_guard<std::mutex> lk(estado_mtx_);
        estado_.fase = "procesando";
        estado_.capturando = false;
        estado_.procesando = true;
        estado_.pausado = false;
        estado_.motivo_parada = motivo;
        estado_.bytes = bytes;
        estado_.ruta_maestro = maestro;
        estado_.ruta_maestro_parcial.clear();
        estado_.carpeta_cinta = carpeta;
        if (hayLibreDespues) { estado_.libre_bytes = libreDespues; estado_.libre_ok = true; }
    }
    log("Dividiendo en escenas sin recodificar (DV por fotograma / HDV por GOP)…");

    DatosCaptura dc;
    dc.etiqueta = etiqueta;
    dc.dispositivo = deviceLabel;
    dc.guid = guidStr;
    dc.inicio = inicioIso;
    dc.fin = fechaIsoLocal();
    dc.motivo_parada = motivo;
    dc.bytes_escritos = bytes;
    dc.dv_corruptos = 0;
    dc.dv_modo_incorrecto = 0;
    dc.hdv_cc_errores = useHdv ? liveFinal.ccErrors : 0;
    dc.hdv_paquetes_perdidos = 0;
    dc.dvgrab_perdidos = perd;
    dc.dvgrab_danados = dan;
    dc.version_dvgrab = version;
    dc.libre_antes = hayLibreAntes ? (uint64_t)libreAntes : 0;
    dc.tiene_libre_antes = hayLibreAntes;
    dc.libre_despues = hayLibreDespues ? (uint64_t)libreDespues : 0;
    dc.tiene_libre_despues = hayLibreDespues;
    dc.es_redivision = false;

    ResultadoDivision res;
    if (!procesar_maestro(maestro, formato, carpeta, op.division, dc, &res))
    {
        const std::string msg = "La captura se guardó, pero falló la división en escenas: " + res.error;
        {
            std::lock_guard<std::mutex> lk(estado_mtx_);
            estado_.fase = "error"; estado_.procesando = false; estado_.terminado = true;
            estado_.con_error = true; estado_.mensaje = msg;
        }
        log("ERROR: " + msg);
        if (errorSalida) *errorSalida = msg;
        return false;
    }

    {
        std::lock_guard<std::mutex> lk(estado_mtx_);
        estado_.fase = "terminado";
        estado_.capturando = false;
        estado_.procesando = false;
        estado_.terminado = true;
        estado_.con_error = false;
        estado_.mensaje = res.resumen;
        estado_.resumen = res.resumen;
        estado_.ruta_maestro = maestro;
        estado_.carpeta_cinta = carpeta;
        estado_.ruta_informe_txt = res.ruta_informe_txt;
        estado_.ruta_informe_json = res.ruta_informe_json;
        estado_.ruta_manifiesto = res.ruta_manifiesto;
        estado_.ruta_sha256sums = res.ruta_sha256sums;
        estado_.formato = res.maestro.formato;
        estado_.bytes = res.maestro.bytes;
        estado_.duracion_s = res.maestro.duracion_s;
        estado_.escenas = res.escenas;
        estado_.preview_activa = false;
    }
    log(res.resumen);
    for (size_t i = 0; i < res.avisos.size(); i++) log("Aviso: " + res.avisos[i]);
    return true;
}

bool Motor::iniciar_redivision(const std::string &ruta_maestro, Formato formato,
                                 const std::string &carpeta_cinta,
                                 const OpcionesDivision &division, std::string *error)
{
    if (!existeArchivo(ruta_maestro))
    {
        if (error) *error = "El maestro no existe: " + ruta_maestro;
        return false;
    }
    detener_monitor_en_vivo();
    bool esperado = false;
    if (!ocupado_.compare_exchange_strong(esperado, true))
    {
        if (error) *error = "Ya hay una captura o un proceso en curso.";
        return false;
    }
    if (hilo_.joinable()) hilo_.join();

    DatosCaptura cap;
    DatosMaestro md;
    leerCapturaTxt(carpeta_cinta, &cap, &md);
    if (cap.etiqueta.empty()) cap.etiqueta = sanitizarEtiqueta(basenameDe(carpeta_cinta));
    cap.es_redivision = true;
    if (cap.motivo_parada.empty()) cap.motivo_parada = "redivisión desde el maestro (sin recaptura)";

    {
        std::lock_guard<std::mutex> lk(estado_mtx_);
        EstadoMotor e;
        e.fase = "procesando";
        e.procesando = true;
        e.etiqueta = cap.etiqueta;
        e.ruta_maestro = ruta_maestro;
        e.carpeta_cinta = carpeta_cinta;
        e.formato = formato;
        estado_ = e;
    }
    log("Redivisión desde el maestro: " + ruta_maestro);
    log("Leyendo el maestro y detectando escenas (sin recapturar)…");

    hilo_ = std::thread([this, ruta_maestro, formato, carpeta_cinta, division, cap]()
    {
        ResultadoDivision res;
        if (!procesar_maestro(ruta_maestro, formato, carpeta_cinta, division, cap, &res))
        {
            const std::string msg = "Falló la redivisión: " + res.error;
            {
                std::lock_guard<std::mutex> lk(estado_mtx_);
                estado_.fase = "error"; estado_.procesando = false; estado_.terminado = true;
                estado_.con_error = true; estado_.mensaje = msg;
            }
            log("ERROR: " + msg);
        }
        else
        {
            {
                std::lock_guard<std::mutex> lk(estado_mtx_);
                estado_.fase = "terminado";
                estado_.procesando = false;
                estado_.terminado = true;
                estado_.con_error = false;
                estado_.mensaje = res.resumen;
                estado_.resumen = res.resumen;
                estado_.ruta_maestro = res.maestro.ruta;
                estado_.carpeta_cinta = carpeta_cinta;
                estado_.ruta_informe_txt = res.ruta_informe_txt;
                estado_.ruta_informe_json = res.ruta_informe_json;
                estado_.ruta_manifiesto = res.ruta_manifiesto;
                estado_.ruta_sha256sums = res.ruta_sha256sums;
                estado_.formato = res.maestro.formato;
                estado_.bytes = res.maestro.bytes;
                estado_.duracion_s = res.maestro.duracion_s;
                estado_.escenas = res.escenas;
            }
            log(res.resumen);
            for (size_t i = 0; i < res.avisos.size(); i++) log("Aviso: " + res.avisos[i]);
        }
        this->ocupado_.store(false);
    });
    return true;
}

} // namespace tp
