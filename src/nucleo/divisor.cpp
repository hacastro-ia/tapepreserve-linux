//
//  divisor.cpp — división sin recodificar (DV por fotograma, HDV por GOP)
//
#include "nucleo/divisor.h"
#include "nucleo/informe.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <sys/types.h>
#include <unistd.h>

namespace tp {
namespace {

static const uint64_t kTS = 188;

// ---------------------------------------------------------------------------
// Estructuras internas de la división
// ---------------------------------------------------------------------------
struct EscenaBorrador
{
    uint64_t offset = 0;
    uint64_t bytes = 0;
    uint64_t pat_offset = 0;
    uint64_t pmt_offset = 0;
    std::string causa = "inicio";
    tapecap::TapeMeta meta;
    std::string tc_inicio;
    std::string tc_fin;
    uint64_t fotogramas = 0;
    uint64_t gops = 0;
};

struct CambioMeta
{
    uint64_t offset = 0;
    std::string causa;
    tapecap::TapeMeta meta;
};

static void copiarMetaFecha(const tapecap::TapeMeta &src, tapecap::TapeMeta *dst)
{
    dst->haveDate = true;
    dst->year = src.year; dst->month = src.month; dst->day = src.day;
    dst->hour = src.hour; dst->minute = src.minute; dst->second = src.second;
}

static void copiarMetaTc(const tapecap::TapeMeta &src, tapecap::TapeMeta *dst)
{
    dst->haveTc = true;
    dst->tcH = src.tcH; dst->tcM = src.tcM; dst->tcS = src.tcS; dst->tcF = src.tcF;
}

// ---------------------------------------------------------------------------
// Utilidades de archivo
// ---------------------------------------------------------------------------
static bool copiarRangoConHash(FILE *entrada, FILE *salida, uint64_t offset, uint64_t bytes,
                                Sha256 *sha, std::string *error)
{
    if (fseeko(entrada, (off_t)offset, SEEK_SET) != 0)
    {
        if (error) *error = "No se pudo posicionar el maestro en el byte " + std::to_string(offset);
        return false;
    }
    std::vector<unsigned char> buf(1024 * 1024);
    uint64_t restante = bytes;
    while (restante > 0)
    {
        size_t pedir = (size_t)std::min<uint64_t>(restante, buf.size());
        size_t n = fread(buf.data(), 1, pedir, entrada);
        if (n != pedir)
        {
            if (error) *error = "Lectura incompleta del maestro";
            return false;
        }
        if (fwrite(buf.data(), 1, n, salida) != n)
        {
            if (error) *error = "Error de escritura en la escena";
            return false;
        }
        if (sha) sha->add(buf.data(), n);
        restante -= n;
    }
    return true;
}

static bool copiarPaqueteConHash(FILE *entrada, FILE *salida, uint64_t offset,
                                  Sha256 *sha, std::string *error)
{
    unsigned char pkt[kTS];
    if (fseeko(entrada, (off_t)offset, SEEK_SET) != 0 || fread(pkt, 1, kTS, entrada) != kTS)
    {
        if (error) *error = "No se pudo leer el paquete TS completo en el byte " + std::to_string(offset);
        return false;
    }
    if (fwrite(pkt, 1, kTS, salida) != kTS)
    {
        if (error) *error = "Error de escritura del paquete TS";
        return false;
    }
    if (sha) sha->add(pkt, kTS);
    return true;
}

static std::string baseNombreEscena(const std::string &etiquetaSegura, int numero, const tapecap::TapeMeta &m)
{
    char fecha[64];
    if (m.haveDate)
    {
        snprintf(fecha, sizeof(fecha), "%04d-%02d-%02d_%02d-%02d-%02d",
                 m.year, m.month, m.day, m.hour, m.minute, m.second);
    }
    else if (m.haveTc)
    {
        snprintf(fecha, sizeof(fecha), "sin-fecha_TC-%02d-%02d-%02d-%02d",
                 m.tcH, m.tcM, m.tcS, m.tcF);
    }
    else
    {
        snprintf(fecha, sizeof(fecha), "sin-fecha");
    }
    char b[512];
    snprintf(b, sizeof(b), "%s_escena-%03d_%s", etiquetaSegura.c_str(), numero, fecha);
    return b;
}

static bool cerrarSalida(FILE *f)
{
    fflush(f);
    fsync(fileno(f));
    return fclose(f) == 0;
}

// ---------------------------------------------------------------------------
// DV / Digital8: escaneo fotograma a fotograma
// ---------------------------------------------------------------------------
static bool escanearDv(const std::string &ruta, const OpcionesDivision &op,
                        ResultadoDivision *res, std::vector<EscenaBorrador> *escenas,
                        std::string *error)
{
    FILE *f = fopen(ruta.c_str(), "rb");
    if (!f) { if (error) *error = "No se pudo abrir el maestro: " + std::string(strerror(errno)); return false; }

    if (fseeko(f, 0, SEEK_END) != 0)
    {
        fclose(f);
        if (error) *error = "No se pudo leer el tamaño del maestro";
        return false;
    }
    const uint64_t fileSize = (uint64_t)ftello(f);
    fseeko(f, 0, SEEK_SET);

    unsigned char hdr[16];
    if (fileSize < 16 || fread(hdr, 1, sizeof(hdr), f) != sizeof(hdr) ||
        hdr[0] != 0x1f || hdr[1] != 0x07 || hdr[2] != 0x00)
    {
        fclose(f);
        if (error) *error = "El archivo no parece un flujo DV/DIF válido (falta cabecera 1F 07 00)";
        return false;
    }

    uint64_t frameSize = (hdr[3] & 0x80) ? 144000ULL : 120000ULL;
    uint64_t altSize = (frameSize == 120000ULL) ? 144000ULL : 120000ULL;
    if (fileSize > frameSize)
    {
        unsigned char h2[3] = { 0, 0, 0 };
        bool ok2 = (fseeko(f, (off_t)frameSize, SEEK_SET) == 0 && fread(h2, 1, 3, f) == 3 &&
                    h2[0] == 0x1f && h2[1] == 0x07 && h2[2] == 0x00);
        if (!ok2 && fileSize % altSize == 0)
        {
            unsigned char h3[3] = { 0, 0, 0 };
            bool ok3 = (fseeko(f, (off_t)altSize, SEEK_SET) == 0 && fread(h3, 1, 3, f) == 3 &&
                        h3[0] == 0x1f && h3[1] == 0x07 && h3[2] == 0x00);
            if (ok3) frameSize = altSize;
        }
    }

    const bool pal = (frameSize == 144000ULL);
    const double fps = pal ? 25.0 : (30000.0 / 1001.0);
    const int fpsNominal = pal ? 25 : 30;
    const uint64_t totalFrames = fileSize / frameSize;
    const uint64_t resto = fileSize - totalFrames * frameSize;

    res->maestro.formato = FORMATO_DV;
    res->maestro.bytes = fileSize;
    res->maestro.frame_size_dv = frameSize;
    res->maestro.fps = fps;
    res->maestro.ancho = 720;
    res->maestro.alto = pal ? 576 : 480;
    res->maestro.fotogramas = totalFrames;
    res->maestro.duracion_s = (double)totalFrames / fps;
    res->maestro.duracion_estimada = false;

    if (totalFrames == 0)
    {
        fclose(f);
        if (error) *error = "El maestro no contiene ningún fotograma DV completo";
        return false;
    }
    if (resto > 0)
        res->avisos.push_back("El maestro tiene " + std::to_string(resto) + " bytes sobrantes al final; se incluyen en la última escena.");

    fseeko(f, 0, SEEK_SET);

    std::vector<unsigned char> buf((size_t)frameSize);
    Sha256 sha;

    bool havePrevFecha = false, havePrevTc = false;
    tapecap::TapeMeta prevFecha, prevTc;
    uint64_t framesDesdeMeta = 0;

    bool havePrimeraFecha = false, havePrimeraTc = false;
    bool haveUltimaFecha = false, haveUltimaTc = false;

    EscenaBorrador actual;
    actual.offset = 0;
    actual.causa = "inicio";
    uint64_t frameInicio = 0;

    for (uint64_t frame = 0; frame < totalFrames; frame++)
    {
        if (fread(buf.data(), 1, (size_t)frameSize, f) != (size_t)frameSize)
        {
            fclose(f);
            if (error) *error = "Lectura incompleta en el fotograma DV " + std::to_string(frame);
            return false;
        }
        sha.add(buf.data(), (size_t)frameSize);

        tapecap::TapeMeta m;
        bool hayMeta = tapecap::DvParseFrame(buf.data(), (size_t)frameSize, &m);

        if (hayMeta)
        {
            if (m.haveDate)
            {
                if (!havePrimeraFecha)
                {
                    res->maestro.tiene_fecha_inicio = true;
                    res->maestro.fecha_inicio = metaFecha(m);
                    havePrimeraFecha = true;
                }
                res->maestro.tiene_fecha_fin = true;
                res->maestro.fecha_fin = metaFecha(m);
                haveUltimaFecha = true;
            }
            if (m.haveTc)
            {
                if (!havePrimeraTc)
                {
                    res->maestro.tiene_tc_inicio = true;
                    res->maestro.timecode_inicio = metaTimecode(m);
                    havePrimeraTc = true;
                }
                res->maestro.tiene_tc_fin = true;
                res->maestro.timecode_fin = metaTimecode(m);
                haveUltimaTc = true;
            }

            tapecap::TapeMeta anterior;
            if (havePrevFecha) copiarMetaFecha(prevFecha, &anterior);
            if (havePrevTc)    copiarMetaTc(prevTc, &anterior);

            std::string causa;
            bool corte = false;
            if ((anterior.haveDate && m.haveDate) || (anterior.haveTc && m.haveTc))
            {
                long long fotEsperados = (long long)std::max<uint64_t>(1, framesDesdeMeta);
                double segEsperados = (double)fotEsperados / fps;
                corte = cortarPorMeta(anterior, m, op.tolerancia_fecha_s, op.tolerancia_tc_frames,
                                       fpsNominal, fotEsperados, segEsperados, &causa);
            }
            framesDesdeMeta = 0;

            if (corte && frame > 0)
            {
                actual.bytes = frame * frameSize - actual.offset;
                actual.fotogramas = frame - frameInicio;
                escenas->push_back(actual);

                actual = EscenaBorrador();
                actual.offset = frame * frameSize;
                actual.causa = causa;
                actual.meta = m;
                frameInicio = frame;
            }

            if (!actual.meta.haveDate && m.haveDate)
            {
                actual.meta.haveDate = true;
                actual.meta.year = m.year; actual.meta.month = m.month; actual.meta.day = m.day;
                actual.meta.hour = m.hour; actual.meta.minute = m.minute; actual.meta.second = m.second;
            }
            if (!actual.meta.haveTc && m.haveTc)
            {
                actual.meta.haveTc = true;
                actual.meta.tcH = m.tcH; actual.meta.tcM = m.tcM;
                actual.meta.tcS = m.tcS; actual.meta.tcF = m.tcF;
            }
            if (actual.tc_inicio.empty() && m.haveTc)
                actual.tc_inicio = metaTimecode(m);
            if (m.haveTc)
                actual.tc_fin = metaTimecode(m);

            if (m.haveDate) { prevFecha = m; havePrevFecha = true; }
            if (m.haveTc)   { prevTc = m; havePrevTc = true; }
        }
        framesDesdeMeta++;
    }

    actual.bytes = fileSize - actual.offset;
    actual.fotogramas = totalFrames - frameInicio;
    escenas->push_back(actual);

    // Resto al final (si existe) también forma parte del hash del maestro.
    if (resto > 0)
    {
        std::vector<unsigned char> cola((size_t)resto);
        if (fread(cola.data(), 1, (size_t)resto, f) == (size_t)resto)
            sha.add(cola.data(), (size_t)resto);
    }
    fclose(f);

    res->maestro.sha256 = sha.hex();
    (void)haveUltimaFecha;
    (void)haveUltimaTc;
    return true;
}

// ---------------------------------------------------------------------------
// HDV: escaneo de TS, PAT/PMT, PES de vídeo, GOP y metadatos AUX
// ---------------------------------------------------------------------------
static int tsPayloadStart(const unsigned char *p)
{
    int afc = (p[3] >> 4) & 0x03;
    if (afc == 1) return 4;
    if (afc == 3)
    {
        int afl = p[4];
        if (5 + afl > 188) return -1;
        return 5 + afl;
    }
    return -1;
}

static int parsePat(const unsigned char *p, int ps)
{
    if (ps < 0 || ps >= 188) return -1;
    int s = ps + 1 + p[ps];
    if (s + 8 > 188 || p[s] != 0x00) return -1;
    int seclen = ((p[s + 1] & 0x0f) << 8) | p[s + 2];
    int fin = s + 3 + seclen - 4;
    if (fin > 188) fin = 188;
    int i = s + 8;
    while (i + 4 <= fin)
    {
        int prog = (p[i] << 8) | p[i + 1];
        int pid = ((p[i + 2] & 0x1f) << 8) | p[i + 3];
        if (prog != 0) return pid;
        i += 4;
    }
    return -1;
}

static bool parsePmt(const unsigned char *p, int ps, int *videoPid, int *audioPid,
                      int *audioType, int *auxPid)
{
    if (ps < 0 || ps >= 188) return false;
    int s = ps + 1 + p[ps];
    if (s + 12 > 188 || p[s] != 0x02) return false;
    int seclen = ((p[s + 1] & 0x0f) << 8) | p[s + 2];
    int fin = s + 3 + seclen - 4;
    if (fin > 188) fin = 188;
    int infoLen = ((p[s + 10] & 0x0f) << 8) | p[s + 11];
    int i = s + 12 + infoLen;
    while (i + 5 <= fin)
    {
        int tipo = p[i];
        int pid = ((p[i + 1] & 0x1f) << 8) | p[i + 2];
        int esInfo = ((p[i + 3] & 0x0f) << 8) | p[i + 4];
        if (tipo == 0x01 || tipo == 0x02)
        {
            if (videoPid && *videoPid < 0) *videoPid = pid;
        }
        else if (tipo == 0x03 || tipo == 0x04)
        {
            if (audioPid && *audioPid < 0) { *audioPid = pid; if (audioType) *audioType = tipo; }
        }
        else if (tipo == 0xA1 || tipo == 0xA0)
        {
            if (auxPid && *auxPid < 0) *auxPid = pid;
        }
        i += 5 + esInfo;
    }
    return true;
}

static uint64_t ultimoOffsetMenorOIgual(const std::vector<uint64_t> &v, uint64_t x)
{
    auto it = std::upper_bound(v.begin(), v.end(), x);
    if (it == v.begin()) return 0;
    --it;
    return *it;
}

static bool escanearHdv(const std::string &ruta, const OpcionesDivision &op,
                         ResultadoDivision *res, std::vector<EscenaBorrador> *escenas,
                         std::string *error)
{
    FILE *f = fopen(ruta.c_str(), "rb");
    if (!f) { if (error) *error = "No se pudo abrir el maestro: " + std::string(strerror(errno)); return false; }

    if (fseeko(f, 0, SEEK_END) != 0)
    {
        fclose(f);
        if (error) *error = "No se pudo leer el tamaño del maestro";
        return false;
    }
    const uint64_t fileSize = (uint64_t)ftello(f);
    fseeko(f, 0, SEEK_SET);
    if (fileSize < kTS)
    {
        fclose(f);
        if (error) *error = "El maestro HDV está vacío o es demasiado pequeño";
        return false;
    }

    tapecap::HdvTsParser parser;
    int pmtPid = -1;
    int videoPid = -1;
    int audioPid = -1;
    int audioType = 0;
    int auxPid = -1;

    std::vector<uint64_t> patOffsets;
    std::vector<uint64_t> pmtOffsets;
    std::vector<uint64_t> seqCuts;
    std::vector<uint64_t> gopCuts;
    std::vector<CambioMeta> cambios;

    uint64_t ultimoPesInicio = 0;
    uint32_t vidShift = 0xffffffffu;
    uint64_t packets = 0;
    uint64_t syncErrors = 0;
    uint64_t cuadros = 0;          // picture_header en el ES de vídeo
    uint64_t cuadrosDesdeMeta = 0;

    tapecap::TapeMeta prevFecha, prevTc, ultimaMetaLeida;
    bool havePrevFecha = false, havePrevTc = false, haveLeida = false;
    tapecap::TapeMeta primeraMeta, primeraMetaFecha, primeraMetaTc;
    bool havePrimeraMeta = false, havePrimeraFecha = false, havePrimeraTc = false;

    Sha256 sha;
    unsigned char pkt[kTS];
    uint64_t offset = 0;

    while (fread(pkt, 1, kTS, f) == kTS)
    {
        const uint64_t off = offset;
        offset += kTS;
        packets++;
        sha.add(pkt, kTS);

        if (pkt[0] != 0x47) { syncErrors++; continue; }

        const int pid  = ((pkt[1] & 0x1f) << 8) | pkt[2];
        const int pusi = (pkt[1] >> 6) & 1;
        const int ps   = tsPayloadStart(pkt);

        // PAT / PMT
        if (ps >= 0 && pusi)
        {
            if (pid == 0)
            {
                int p = parsePat(pkt, ps);
                if (p >= 0) { pmtPid = p; patOffsets.push_back(off); }
            }
            else if (pmtPid >= 0 && pid == pmtPid)
            {
                int v = -1, a = -1, at = 0, x = -1;
                if (parsePmt(pkt, ps, &v, &a, &at, &x))
                {
                    if (videoPid < 0 && v >= 0) videoPid = v;
                    if (audioPid < 0 && a >= 0) { audioPid = a; audioType = at; }
                    if (auxPid < 0 && x >= 0) auxPid = x;
                    pmtOffsets.push_back(off);
                }
            }
        }

        // Vídeo: inicio de PES y búsqueda de start codes en el ES
        if (videoPid >= 0 && pid == videoPid && ps >= 0)
        {
            int esStart = ps;
            if (pusi)
            {
                ultimoPesInicio = off;
                vidShift = 0xffffffffu;   // no encadenar el ES a través de cabeceras PES
                if (ps + 9 <= 188 && pkt[ps] == 0 && pkt[ps + 1] == 0 && pkt[ps + 2] == 1)
                {
                    int hdrLen = pkt[ps + 8];
                    esStart = ps + 9 + hdrLen;
                    if (esStart < ps + 9 || esStart > 188) esStart = 188;
                }
                else
                {
                    esStart = 188;  // PES inicio mal formado: no se escanea su cabecera
                }
            }
            for (int i = esStart; i < 188; i++)
            {
                vidShift = (vidShift << 8) | pkt[i];
                if (vidShift == 0x000001b3u)      seqCuts.push_back(ultimoPesInicio);
                else if (vidShift == 0x000001b8u) gopCuts.push_back(ultimoPesInicio);
                else if (vidShift == 0x00000100u) { cuadros++; cuadrosDesdeMeta++; }
            }
        }

        // Metadatos y estadísticas del parser de tapecap
        parser.Feed(pkt);
        tapecap::TapeMeta m;
        if (parser.Latest(&m) && (!haveLeida || !mismaMeta(m, ultimaMetaLeida)))
        {
            if (!havePrimeraMeta) { primeraMeta = m; havePrimeraMeta = true; }
            if (m.haveDate && !havePrimeraFecha) { primeraMetaFecha = m; havePrimeraFecha = true; }

            if (m.haveTc && !havePrimeraTc) { primeraMetaTc = m; havePrimeraTc = true; }

            if (!haveLeida)
            {
                if (m.haveDate) { prevFecha = m; havePrevFecha = true; }
                if (m.haveTc)   { prevTc = m; havePrevTc = true; }
                ultimaMetaLeida = m;
                haveLeida = true;
            }
            else
            {
                tapecap::TapeMeta anterior;
                if (havePrevFecha) copiarMetaFecha(prevFecha, &anterior);
                if (havePrevTc)    copiarMetaTc(prevTc, &anterior);

                tapecap::HdvStats tmp = parser.Stats();
                const bool hayFps = (tmp.haveSeq && tmp.frameRate > 0);
                double fpsActual = hayFps ? tmp.frameRate : 25.0;
                int fpsNominal = fpsActual > 26.0 ? 30 : 25;
                long long fotEsperados = (long long)std::max<uint64_t>(1, cuadrosDesdeMeta);
                double segEsperados = (double)fotEsperados / fpsActual;

                std::string causa;
                bool corte = false;
                // Si aún no se ha visto el primer sequence_header no se conoce la
                // cadencia (25/30) y un AUX inicial podría dar un falso salto de
                // timecode: se espera a tener fps conocidos.
                if (hayFps)
                {
                    if ((anterior.haveDate && m.haveDate) || (anterior.haveTc && m.haveTc))
                    {
                        corte = cortarPorMeta(anterior, m, op.tolerancia_fecha_s, op.tolerancia_tc_frames,
                                               fpsNominal, fotEsperados, segEsperados, &causa);
                    }
                    // Marca de inicio de escena del AUX de Sony: flanco de subida.
                    if (!corte && m.sceneStart && !ultimaMetaLeida.sceneStart)
                    {
                        corte = true;
                        causa = "inicio_escena";
                    }
                }
                if (corte)
                {
                    CambioMeta cm;
                    cm.offset = off;
                    cm.causa = causa;
                    cm.meta = m;
                    cambios.push_back(cm);
                }
                if (m.haveDate) { prevFecha = m; havePrevFecha = true; }
                if (m.haveTc)   { prevTc = m; havePrevTc = true; }
                ultimaMetaLeida = m;
            }
            cuadrosDesdeMeta = 0;
        }
    }

    // Bytes sobrantes al final (si el tamaño no es múltiplo de 188)
    const uint64_t resto = fileSize % kTS;
    if (resto > 0)
    {
        unsigned char cola[kTS];
        if (fread(cola, 1, (size_t)resto, f) == (size_t)resto)
            sha.add(cola, (size_t)resto);
    }
    fclose(f);
    (void)audioPid; (void)audioType; (void)auxPid;

    // Estadísticas del maestro
    tapecap::HdvStats s = parser.Stats();
    res->maestro.formato = FORMATO_HDV;
    res->maestro.bytes = fileSize;
    res->maestro.sha256 = sha.hex();
    res->maestro.hdv_have_streams = s.haveStreams;
    res->maestro.hdv_have_video = s.haveVideo;
    res->maestro.hdv_have_audio = s.haveAudio;
    res->maestro.hdv_have_aux = s.haveAux;
    res->maestro.hdv_audio_type = s.audioStreamType;
    res->maestro.hdv_cc_errors = s.ccErrors;
    res->maestro.ts_paquetes = packets;
    res->maestro.ts_sync_errors = syncErrors;
    res->maestro.bytes_sobrantes = resto;
    res->maestro.gops = s.gops;
    res->maestro.cuadros = s.pictures;
    res->maestro.fps = s.frameRate;
    res->maestro.ancho = s.width;
    res->maestro.alto = s.height;
    res->maestro.duracion_s = (s.haveSeq && s.frameRate > 0) ? (double)s.pictures / s.frameRate : 0.0;
    res->maestro.duracion_estimada = !(s.haveSeq && s.frameRate > 0);

    if (havePrimeraFecha)
    {
        res->maestro.tiene_fecha_inicio = true;
        res->maestro.fecha_inicio = metaFecha(primeraMetaFecha);
    }
    if (havePrimeraTc)
    {
        res->maestro.tiene_tc_inicio = true;
        res->maestro.timecode_inicio = metaTimecode(primeraMetaTc);
    }
    // Última fecha/timecode: el parser devuelve el estado más reciente
    {
        tapecap::TapeMeta ultima;
        if (parser.Latest(&ultima))
        {
            if (ultima.haveDate) { res->maestro.tiene_fecha_fin = true; res->maestro.fecha_fin = metaFecha(ultima); }
            if (ultima.haveTc)   { res->maestro.tiene_tc_fin = true; res->maestro.timecode_fin = metaTimecode(ultima); }
        }
    }

    if (syncErrors > 0)
        res->avisos.push_back("Se encontraron " + std::to_string(syncErrors) + " paquetes TS sin byte de sincronismo 0x47.");
    if (resto > 0)
        res->avisos.push_back("El maestro HDV tiene " + std::to_string(resto) + " bytes sobrantes al final (no forman un paquete TS completo).");

    if (cuadros == 0)
    {
        if (error) *error = "El maestro HDV no contiene cuadros de vídeo MPEG-2 reconocibles";
        return false;
    }

    // Candidatos de corte: inicios de PES de vídeo que contienen un sequence_header
    // o un GOP header. Ambos son fronteras de GOP válidas; la unión cubre el caso de
    // flujos donde solo aparece uno de los dos tras el primer GOP.
    std::vector<uint64_t> cuts = seqCuts;
    cuts.insert(cuts.end(), gopCuts.begin(), gopCuts.end());
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    cuts.erase(std::remove(cuts.begin(), cuts.end(), (uint64_t)0), cuts.end());
    while (!cuts.empty() && cuts.back() >= fileSize) cuts.pop_back();

    if (cuts.empty())
        res->avisos.push_back("No se encontraron fronteras de GOP explícitas; la cinta queda como una sola escena.");

    // Puntos de inicio de escena: 0 + cada cambio de metadatos mapeado al siguiente GOP.
    struct Punto
    {
        uint64_t offset;
        std::string causa;
        tapecap::TapeMeta meta;
    };
    std::vector<Punto> puntos;
    Punto p0;
    p0.offset = 0;
    p0.causa = "inicio";
    if (havePrimeraMeta) p0.meta = primeraMeta;
    puntos.push_back(p0);

    for (size_t i = 0; i < cambios.size(); i++)
    {
        const CambioMeta &cm = cambios[i];
        if (cuts.empty())
        {
            res->avisos.push_back("Cambio de metadatos en el byte " + std::to_string(cm.offset) +
                                   " sin fronteras de GOP donde cortar; no se dividió ahí.");
            continue;
        }
        // Se corta en el último inicio de GOP <= al evento (el GOP que lo
        // contiene). Así la escena nueva empieza en una frontera de GOP con
        // sequence_header y nunca se corta a mitad de GOP.
        auto it = std::upper_bound(cuts.begin(), cuts.end(), cm.offset);
        uint64_t corte;
        if (it == cuts.begin())
        {
            corte = cuts.front();
            if (corte > cm.offset)
            {
                res->avisos.push_back("Cambio de metadatos en el byte " + std::to_string(cm.offset) +
                                       " anterior al primer GOP; se corta en el primer GOP (byte " +
                                       std::to_string(corte) + ").");
            }
        }
        else
        {
            --it;
            corte = *it;
        }
        if (corte <= puntos.back().offset)
        {
            // Dos cambios caen en el mismo GOP: se conserva el primero.
            continue;
        }
        Punto p;
        p.offset = corte;
        p.causa = cm.causa;
        p.meta = cm.meta;
        puntos.push_back(p);
    }

    // Si el primer cambio de metadatos está antes del primer corte y trae fecha,
    // sirve para nombrar la primera escena.
    if (!puntos.empty() && !puntos[0].meta.haveDate && !cambios.empty() &&
        !cuts.empty() && cambios[0].offset <= cuts[0])
    {
        puntos[0].meta = cambios[0].meta;
    }

    for (size_t i = 0; i < puntos.size(); i++)
    {
        EscenaBorrador b;
        b.offset = puntos[i].offset;
        uint64_t fin = (i + 1 < puntos.size()) ? puntos[i + 1].offset : fileSize;
        b.bytes = fin - b.offset;
        b.causa = puntos[i].causa;
        b.meta = puntos[i].meta;
        if (b.meta.haveTc) b.tc_inicio = metaTimecode(b.meta);
        // GOPs contenidos en [b.offset, fin): cada frontera de GOP dentro del rango.
        {
            auto a = std::lower_bound(cuts.begin(), cuts.end(), b.offset);
            auto z = std::lower_bound(cuts.begin(), cuts.end(), fin);
            b.gops = (uint64_t)(z - a);
            if (b.gops == 0) b.gops = 1;
        }
        if (i + 1 < puntos.size())
        {
            // Timecode final aproximado: metadato de la escena siguiente (si lo tiene)
            if (puntos[i + 1].meta.haveTc)
                b.tc_fin = metaTimecode(puntos[i + 1].meta);
        }
        else if (res->maestro.tiene_tc_fin)
        {
            b.tc_fin = res->maestro.timecode_fin;
        }
        // Prefijo PAT/PMT para que cada escena sea reproducible por sí sola.
        if (op.prefijar_pat_pmt && b.offset > 0)
        {
            b.pat_offset = ultimoOffsetMenorOIgual(patOffsets, b.offset);
            b.pmt_offset = ultimoOffsetMenorOIgual(pmtOffsets, b.offset);
        }
        escenas->push_back(b);
    }

    return true;
}

} // namespace

std::string causaCorteHumana(const std::string &slug)
{
    if (slug == "inicio") return "inicio de la cinta";
    if (slug == "cambio_fecha_hora") return "cambio de fecha/hora de grabación";
    if (slug == "salto_timecode") return "salto de timecode";
    if (slug == "cambio_fecha_hora_y_salto_timecode") return "cambio de fecha/hora y salto de timecode";
    if (slug == "inicio_escena") return "inicio de escena (marca del flujo)";
    if (slug == "sin_metadatos") return "sin metadatos";
    return slug;
}

// ---------------------------------------------------------------------------
// Escritura de escenas y finalización
// ---------------------------------------------------------------------------
static bool escribirEscenaDv(FILE *maestro, const std::string &ruta, const EscenaBorrador &b,
                              std::string *shaOut, std::string *error)
{
    FILE *out = fopen(ruta.c_str(), "wb");
    if (!out) { if (error) *error = "No se pudo crear la escena '" + ruta + "': " + strerror(errno); return false; }
    Sha256 sha;
    bool ok = copiarRangoConHash(maestro, out, b.offset, b.bytes, &sha, error);
    if (ok) { if (!cerrarSalida(out)) { ok = false; if (error) *error = "Error al cerrar la escena '" + ruta + "'"; } }
    else fclose(out);
    if (ok) *shaOut = sha.hex();
    return ok;
}

static bool escribirEscenaHdv(FILE *maestro, const std::string &ruta, const EscenaBorrador &b,
                               bool prefijar, uint64_t *prefijoBytes, std::string *shaOut,
                               std::string *error)
{
    FILE *out = fopen(ruta.c_str(), "wb");
    if (!out) { if (error) *error = "No se pudo crear la escena '" + ruta + "': " + strerror(errno); return false; }
    Sha256 sha;
    uint64_t pref = 0;
    bool ok = true;
    if (prefijar && b.offset > 0)
    {
        if (b.pat_offset > 0)
        {
            ok = copiarPaqueteConHash(maestro, out, b.pat_offset, &sha, error);
            if (ok) pref += kTS;
        }
        if (ok && b.pmt_offset > 0)
        {
            ok = copiarPaqueteConHash(maestro, out, b.pmt_offset, &sha, error);
            if (ok) pref += kTS;
        }
    }
    if (ok) ok = copiarRangoConHash(maestro, out, b.offset, b.bytes, &sha, error);
    if (ok) { if (!cerrarSalida(out)) { ok = false; if (error) *error = "Error al cerrar la escena '" + ruta + "'"; } }
    else fclose(out);
    if (ok) { *shaOut = sha.hex(); if (prefijoBytes) *prefijoBytes = pref; }
    return ok;
}

bool procesar_maestro(const std::string &ruta_maestro, Formato formato,
                       const std::string &carpeta_cinta,
                       const OpcionesDivision &opciones, DatosCaptura captura,
                       ResultadoDivision *resultado)
{
    if (!resultado) return false;
    *resultado = ResultadoDivision();
    ResultadoDivision &res = *resultado;

    if (!existeArchivo(ruta_maestro))
    {
        res.error = "El maestro no existe: " + ruta_maestro;
        return false;
    }
    if (formato == FORMATO_AUTO) formato = formatoPorExtension(ruta_maestro);
    if (formato == FORMATO_AUTO)
    {
        res.error = "No se pudo determinar el formato del maestro (use .dv o .m2t/.ts)";
        return false;
    }

    std::string err;
    std::string carpetaEscenas = carpeta_cinta + "/escenas";
    if (!crearDirectorios(carpetaEscenas, &err))
    {
        res.error = err;
        return false;
    }

    if (captura.etiqueta.empty()) captura.etiqueta = "Cinta";
    if (captura.es_redivision && captura.motivo_parada.empty())
        captura.motivo_parada = "redivisión desde el maestro (sin recaptura)";

    res.maestro.ruta = ruta_maestro;
    res.maestro.archivo = basenameDe(ruta_maestro);
    res.maestro.formato = formato;

    std::vector<EscenaBorrador> borradores;
    bool ok = false;
    if (formato == FORMATO_DV)
        ok = escanearDv(ruta_maestro, opciones, &res, &borradores, &err);
    else
        ok = escanearHdv(ruta_maestro, opciones, &res, &borradores, &err);

    if (!ok)
    {
        res.error = err;
        return false;
    }

    FILE *maestro = fopen(ruta_maestro.c_str(), "rb");
    if (!maestro)
    {
        res.error = "No se pudo reabrir el maestro: " + std::string(strerror(errno));
        return false;
    }

    const std::string etiquetaArchivo = sanitizarEtiqueta(captura.etiqueta);
    const std::string ext = (formato == FORMATO_DV) ? ".dv" : ".m2t";
    const uint64_t totalBytes = res.maestro.bytes;
    const double totalDur = res.maestro.duracion_s;

    for (size_t i = 0; i < borradores.size(); i++)
    {
        const EscenaBorrador &b = borradores[i];
        Escena e;
        e.numero = (int)i + 1;
        e.offset_maestro = b.offset;
        e.bytes = b.bytes;
        e.prefijo_pat_offset = b.pat_offset;
        e.prefijo_pmt_offset = b.pmt_offset;
        e.causa_corte = b.causa;
        if (b.meta.haveDate) e.fecha_hora_grabacion = metaFecha(b.meta);
        e.timecode_inicio = b.tc_inicio;
        e.timecode_fin = b.tc_fin;
        e.fotogramas = b.fotogramas;
        e.gops = b.gops;

        if (formato == FORMATO_DV)
        {
            e.duracion_s = (res.maestro.fps > 0) ? (double)b.fotogramas / res.maestro.fps : 0.0;
            e.duracion_estimada = false;
        }
        else
        {
            e.duracion_s = (totalBytes > 0) ? totalDur * (double)b.bytes / (double)totalBytes : 0.0;
            e.duracion_estimada = true;
        }

        e.archivo = baseNombreEscena(etiquetaArchivo, e.numero, b.meta) + ext;
        e.ruta = carpetaEscenas + "/" + e.archivo;

        bool escrito = false;
        if (formato == FORMATO_DV)
            escrito = escribirEscenaDv(maestro, e.ruta, b, &e.sha256, &err);
        else
            escrito = escribirEscenaHdv(maestro, e.ruta, b, opciones.prefijar_pat_pmt,
                                         &e.prefijo_bytes, &e.sha256, &err);
        if (!escrito)
        {
            fclose(maestro);
            res.error = err;
            return false;
        }
        res.escenas.push_back(e);
    }
    fclose(maestro);

    // Persistencia de los datos de captura (para redivisiones posteriores)
    std::string errCap;
    escribirCapturaTxt(carpeta_cinta, captura, res.maestro, &errCap);
    res.captura = captura;

    // Rutas de salida de informes (nombre de archivo saneado; la etiqueta visible se conserva)
    res.ruta_manifiesto   = carpeta_cinta + "/" + etiquetaArchivo + ".cinta.json";
    res.ruta_informe_txt  = carpeta_cinta + "/informe_" + etiquetaArchivo + ".txt";
    res.ruta_informe_json = carpeta_cinta + "/informe_" + etiquetaArchivo + ".json";
    res.ruta_sha256sums   = carpeta_cinta + "/SHA256SUMS.txt";

    // Sumas SHA-256 de todos los archivos de preservación (maestro + escenas),
    // en formato compatible con:  cd <carpeta_cinta> && sha256sum -c SHA256SUMS.txt
    {
        std::string sumas;
        std::string maestroRel = ruta_maestro;
        const std::string prefijoCarpeta = carpeta_cinta + "/";
        if (maestroRel.compare(0, prefijoCarpeta.size(), prefijoCarpeta) == 0)
            maestroRel = maestroRel.substr(prefijoCarpeta.size());
        sumas += res.maestro.sha256 + "  " + maestroRel + "\n";
        for (size_t i = 0; i < res.escenas.size(); i++)
        {
            const Escena &e = res.escenas[i];
            sumas += e.sha256 + "  escenas/" + e.archivo + "\n";
        }
        if (!escribirArchivoTexto(res.ruta_sha256sums, sumas, &err))
        {
            res.error = "No se pudo escribir SHA256SUMS.txt: " + err;
            return false;
        }
    }

    const std::string json = generarManifiestoJson(res, opciones);
    const std::string txt  = generarInformeTxt(res, opciones);
    if (!escribirArchivoTexto(res.ruta_manifiesto, json, &err) ||
        !escribirArchivoTexto(res.ruta_informe_json, json, &err) ||
        !escribirArchivoTexto(res.ruta_informe_txt, txt, &err))
    {
        res.error = "No se pudieron escribir los informes: " + err;
        return false;
    }

    res.ok = true;
    char resumen[1024];
    snprintf(resumen, sizeof(resumen),
             "Listo: %d escena(s), duración %s, formato %s, maestro %s. Informe: %s",
             (int)res.escenas.size(), duracionHMS(res.maestro.duracion_s).c_str(),
             nombreFormato(res.maestro.formato), humanSize(res.maestro.bytes).c_str(),
             res.ruta_informe_txt.c_str());
    res.resumen = resumen;
    return true;
}

// ---------------------------------------------------------------------------
// captura.txt
// ---------------------------------------------------------------------------
bool escribirCapturaTxt(const std::string &carpeta_cinta, const DatosCaptura &c,
                         const DatosMaestro &m, std::string *error)
{
    std::string s;
    s += "version=1\n";
    s += "etiqueta=" + escaparTxt(c.etiqueta) + "\n";
    s += "dispositivo=" + escaparTxt(c.dispositivo) + "\n";
    s += "guid=" + escaparTxt(c.guid) + "\n";
    s += "inicio=" + escaparTxt(c.inicio) + "\n";
    s += "fin=" + escaparTxt(c.fin) + "\n";
    s += "motivo_parada=" + escaparTxt(c.motivo_parada) + "\n";
    s += "bytes_escritos=" + std::to_string(c.bytes_escritos) + "\n";
    s += "dv_corruptos=" + std::to_string(c.dv_corruptos) + "\n";
    s += "dv_modo_incorrecto=" + std::to_string(c.dv_modo_incorrecto) + "\n";
    s += "hdv_cc_errores=" + std::to_string(c.hdv_cc_errores) + "\n";
    s += "hdv_paquetes_perdidos=" + std::to_string(c.hdv_paquetes_perdidos) + "\n";
    s += "version_dvgrab=" + escaparTxt(c.version_dvgrab) + "\n";
    s += "dvgrab_perdidos=" + std::to_string(c.dvgrab_perdidos) + "\n";
    s += "dvgrab_danados=" + std::to_string(c.dvgrab_danados) + "\n";
    s += "libre_antes=" + std::to_string(c.libre_antes) + "\n";
    s += "tiene_libre_antes=" + std::string(c.tiene_libre_antes ? "1" : "0") + "\n";
    s += "libre_despues=" + std::to_string(c.libre_despues) + "\n";
    s += "tiene_libre_despues=" + std::string(c.tiene_libre_despues ? "1" : "0") + "\n";
    s += "maestro_ruta=" + escaparTxt(m.ruta) + "\n";
    s += "maestro_formato=" + std::string(m.formato == FORMATO_HDV ? "hdv" : (m.formato == FORMATO_DV ? "dv" : "auto")) + "\n";
    s += "maestro_bytes=" + std::to_string(m.bytes) + "\n";
    s += "maestro_sha256=" + escaparTxt(m.sha256) + "\n";
    return escribirArchivoTexto(carpeta_cinta + "/captura.txt", s, error);
}

bool leerCapturaTxt(const std::string &carpeta_cinta, DatosCaptura *captura, DatosMaestro *maestro)
{
    std::string contenido;
    if (!leerArchivoTexto(carpeta_cinta + "/captura.txt", &contenido)) return false;
    size_t i = 0;
    while (i < contenido.size())
    {
        size_t nl = contenido.find('\n', i);
        std::string linea = contenido.substr(i, nl == std::string::npos ? std::string::npos : nl - i);
        if (!linea.empty() && linea.back() == '\r') linea.pop_back();
        size_t eq = linea.find('=');
        if (eq != std::string::npos)
        {
            std::string k = linea.substr(0, eq);
            std::string v = linea.substr(eq + 1);
            if (k == "etiqueta") captura->etiqueta = v;
            else if (k == "dispositivo") captura->dispositivo = v;
            else if (k == "guid") captura->guid = v;
            else if (k == "inicio") captura->inicio = v;
            else if (k == "fin") captura->fin = v;
            else if (k == "motivo_parada") captura->motivo_parada = v;
            else if (k == "bytes_escritos") captura->bytes_escritos = strtoull(v.c_str(), nullptr, 10);
            else if (k == "dv_corruptos") captura->dv_corruptos = strtoull(v.c_str(), nullptr, 10);
            else if (k == "dv_modo_incorrecto") captura->dv_modo_incorrecto = strtoull(v.c_str(), nullptr, 10);
            else if (k == "hdv_cc_errores") captura->hdv_cc_errores = strtoull(v.c_str(), nullptr, 10);
            else if (k == "hdv_paquetes_perdidos") captura->hdv_paquetes_perdidos = strtoull(v.c_str(), nullptr, 10);
            else if (k == "version_dvgrab") captura->version_dvgrab = v;
            else if (k == "dvgrab_perdidos") captura->dvgrab_perdidos = strtoull(v.c_str(), nullptr, 10);
            else if (k == "dvgrab_danados") captura->dvgrab_danados = strtoull(v.c_str(), nullptr, 10);
            else if (k == "libre_antes") captura->libre_antes = strtoull(v.c_str(), nullptr, 10);
            else if (k == "tiene_libre_antes") captura->tiene_libre_antes = (v == "1");
            else if (k == "libre_despues") captura->libre_despues = strtoull(v.c_str(), nullptr, 10);
            else if (k == "tiene_libre_despues") captura->tiene_libre_despues = (v == "1");
            else if (k == "maestro_ruta" && maestro) maestro->ruta = v;
            else if (k == "maestro_bytes" && maestro) maestro->bytes = strtoull(v.c_str(), nullptr, 10);
            else if (k == "maestro_sha256" && maestro) maestro->sha256 = v;
            else if (k == "maestro_formato" && maestro)
            {
                if (v == "hdv") maestro->formato = FORMATO_HDV;
                else if (v == "dv") maestro->formato = FORMATO_DV;
            }
        }
        if (nl == std::string::npos) break;
        i = nl + 1;
    }
    captura->es_redivision = true;
    return true;
}

} // namespace tp
