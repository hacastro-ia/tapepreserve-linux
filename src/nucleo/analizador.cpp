//
//  analizador.cpp — diagnóstico legible de un maestro DV/HDV
//
//  Lo usa "sonda analizar <archivo>" para ver qué metadatos y estructuras
//  contiene realmente un archivo capturado, sin modificarlo.
//
#include "nucleo/divisor.h"
#include "nucleo/sha256.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace tp {
namespace {

static std::string hexDump(const unsigned char *d, size_t n)
{
    static const char *h = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; i++)
    {
        if (i && (i % 16) == 0) s += ' ';
        s += h[d[i] >> 4];
        s += h[d[i] & 0x0F];
    }
    return s;
}

static int tsPayloadStart(const unsigned char *p)
{
    const int afc = (p[3] >> 4) & 0x03;
    if (afc == 1) return 4;
    if (afc == 3)
    {
        const int afl = p[4];
        if (5 + afl > 188) return -1;
        return 5 + afl;
    }
    return -1;
}

static int parsePat(const unsigned char *p, int ps)
{
    if (ps < 0 || ps >= 188) return -1;
    const int s = ps + 1 + p[ps];
    if (s + 8 > 188 || p[s] != 0x00) return -1;
    const int seclen = ((p[s + 1] & 0x0f) << 8) | p[s + 2];
    int fin = s + 3 + seclen - 4;
    if (fin > 188) fin = 188;
    for (int i = s + 8; i + 4 <= fin; i += 4)
    {
        const int prog = (p[i] << 8) | p[i + 1];
        const int pid = ((p[i + 2] & 0x1f) << 8) | p[i + 3];
        if (prog != 0) return pid;
    }
    return -1;
}

static bool parsePmt(const unsigned char *p, int ps,
                      std::vector<std::pair<int, int>> *streams,
                      int *videoPid, int *auxPid, int *audioPid, int *audioType)
{
    if (ps < 0 || ps >= 188) return false;
    const int s = ps + 1 + p[ps];
    if (s + 12 > 188 || p[s] != 0x02) return false;
    const int seclen = ((p[s + 1] & 0x0f) << 8) | p[s + 2];
    int fin = s + 3 + seclen - 4;
    if (fin > 188) fin = 188;
    const int infoLen = ((p[s + 10] & 0x0f) << 8) | p[s + 11];
    for (int i = s + 12 + infoLen; i + 5 <= fin; )
    {
        const int tipo = p[i];
        const int pid = ((p[i + 1] & 0x1f) << 8) | p[i + 2];
        const int esInfo = ((p[i + 3] & 0x0f) << 8) | p[i + 4];
        bool existe = false;
        for (size_t k = 0; k < streams->size(); k++)
            if ((*streams)[k].first == tipo && (*streams)[k].second == pid) existe = true;
        if (!existe) streams->push_back(std::make_pair(tipo, pid));
        if ((tipo == 0x01 || tipo == 0x02) && videoPid && *videoPid < 0) *videoPid = pid;
        if ((tipo == 0x03 || tipo == 0x04) && audioPid && *audioPid < 0)
        {
            *audioPid = pid;
            if (audioType) *audioType = tipo;
        }
        if ((tipo == 0xA1 || tipo == 0xA0) && auxPid)
        {
            if (*auxPid < 0 || (tipo == 0xA1 && *auxPid >= 0)) *auxPid = pid;
        }
        i += 5 + esInfo;
    }
    return true;
}

static bool scanAuxAnchor(const unsigned char *b, int len)
{
    for (int i = 0; i + 14 <= len; i++)
    {
        if (b[i] != 0x63) continue;
        if ((b[i + 5] & 0xfc) != 0xc0) continue;
        if (b[i + 10] != 0xff) continue;
        return true;
    }
    return false;
}

static std::string hexPid(int pid)
{
    if (pid < 0) return "(no encontrado)";
    char b[16];
    snprintf(b, sizeof(b), "0x%04X", pid & 0xFFFF);
    return b;
}

static std::string descStream(int tipo)
{
    switch (tipo)
    {
        case 0x01: return "vídeo MPEG-1";
        case 0x02: return "vídeo MPEG-2";
        case 0x03: return "audio MPEG-1";
        case 0x04: return "audio MPEG-2";
        case 0xA0: return "AUX Sony A0";
        case 0xA1: return "AUX Sony A1";
        default:   return "otro";
    }
}

} // namespace

bool analizar_maestro(const std::string &ruta, Formato formato, std::string *texto, std::string *error)
{
    if (!existeArchivo(ruta))
    {
        if (error) *error = "El archivo no existe: " + ruta;
        return false;
    }
    if (formato == FORMATO_AUTO) formato = formatoPorExtension(ruta);
    if (formato == FORMATO_AUTO)
    {
        if (error) *error = "No se pudo determinar el formato por la extensión (.dv / .m2t / .ts)";
        return false;
    }

    FILE *f = fopen(ruta.c_str(), "rb");
    if (!f)
    {
        if (error) *error = "No se pudo abrir el archivo";
        return false;
    }
    fseeko(f, 0, SEEK_END);
    const uint64_t fileSize = (uint64_t)ftello(f);
    fseeko(f, 0, SEEK_SET);

    std::string out;
    out += "======================================================================\n";
    out += "ANÁLISIS DE MAESTRO — TapePreserve\n";
    out += "======================================================================\n";
    out += "Archivo: " + ruta + "\n";
    out += "Tamaño:  " + std::to_string(fileSize) + " bytes (" + humanSize(fileSize) + ")\n";
    out += std::string("Formato: ") + nombreFormato(formato) + "\n\n";

    std::string sha;
    sha256Archivo(ruta, &sha);
    const std::string lineaSha = "SHA-256: " + sha + "\n\n";

    if (formato == FORMATO_DV)
    {
        unsigned char hdr[16];
        if (fileSize < 16 || fread(hdr, 1, sizeof(hdr), f) != sizeof(hdr) ||
            hdr[0] != 0x1f || hdr[1] != 0x07 || hdr[2] != 0x00)
        {
            fclose(f);
            if (error) *error = "No tiene cabecera DV/DIF válida (1F 07 00)";
            return false;
        }
        uint64_t frameSize = (hdr[3] & 0x80) ? 144000 : 120000;
        const uint64_t alt = (frameSize == 120000) ? 144000 : 120000;
        if (fileSize > frameSize)
        {
            unsigned char h2[3] = { 0, 0, 0 };
            bool ok2 = (fseeko(f, (off_t)frameSize, SEEK_SET) == 0 && fread(h2, 1, 3, f) == 3 &&
                        h2[0] == 0x1f && h2[1] == 0x07 && h2[2] == 0x00);
            if (!ok2 && fileSize % alt == 0)
            {
                unsigned char h3[3] = { 0, 0, 0 };
                bool ok3 = (fseeko(f, (off_t)alt, SEEK_SET) == 0 && fread(h3, 1, 3, f) == 3 &&
                            h3[0] == 0x1f && h3[1] == 0x07 && h3[2] == 0x00);
                if (ok3) frameSize = alt;
            }
        }
        const double fps = (frameSize == 144000) ? 25.0 : (30000.0 / 1001.0);
        const int fpsNominal = (frameSize == 144000) ? 25 : 30;
        const uint64_t totalFrames = fileSize / frameSize;
        fseeko(f, 0, SEEK_SET);
        std::vector<unsigned char> buf((size_t)frameSize);

        uint64_t conFecha = 0, conTc = 0, malasCabeceras = 0;
        bool havePrevFecha = false, havePrevTc = false, havePrimeraFecha = false, havePrimeraTc = false;
        tapecap::TapeMeta prevFecha, prevTc, primeraFecha, primeraTc, ultimaMeta;
        bool haveUltima = false;
        uint64_t framesDesdeMeta = 0;
        std::vector<std::string> cortes;

        for (uint64_t i = 0; i < totalFrames; i++)
        {
            if (fread(buf.data(), 1, (size_t)frameSize, f) != (size_t)frameSize) break;
            if (buf[0] != 0x1f || buf[1] != 0x07 || buf[2] != 0x00) malasCabeceras++;
            tapecap::TapeMeta m;
            if (tapecap::DvParseFrame(buf.data(), (size_t)frameSize, &m))
            {
                if (m.haveDate)
                {
                    conFecha++;
                    if (!havePrimeraFecha) { primeraFecha = m; havePrimeraFecha = true; }
                }
                if (m.haveTc)
                {
                    conTc++;
                    if (!havePrimeraTc) { primeraTc = m; havePrimeraTc = true; }
                }
                tapecap::TapeMeta anterior;
                if (havePrevFecha) { anterior.haveDate = true; anterior.year = prevFecha.year; anterior.month = prevFecha.month; anterior.day = prevFecha.day; anterior.hour = prevFecha.hour; anterior.minute = prevFecha.minute; anterior.second = prevFecha.second; }
                if (havePrevTc) { anterior.haveTc = true; anterior.tcH = prevTc.tcH; anterior.tcM = prevTc.tcM; anterior.tcS = prevTc.tcS; anterior.tcF = prevTc.tcF; }
                std::string causa;
                bool corte = false;
                if ((anterior.haveDate && m.haveDate) || (anterior.haveTc && m.haveTc))
                {
                    long long fe = (long long)std::max<uint64_t>(1, framesDesdeMeta);
                    corte = cortarPorMeta(anterior, m, 2.0, 2, fpsNominal, fe, (double)fe / fps, &causa);
                }
                if (corte)
                {
                    char b[256];
                    snprintf(b, sizeof(b), "    corte en fotograma %llu (offset %llu): %s | fecha=%s | tc=%s\n",
                             (unsigned long long)i, (unsigned long long)(i * frameSize), causa.c_str(),
                             metaFecha(m).c_str(), metaTimecode(m).c_str());
                    cortes.push_back(b);
                }
                if (m.haveDate) { prevFecha = m; havePrevFecha = true; }
                if (m.haveTc) { prevTc = m; havePrevTc = true; }
                ultimaMeta = m; haveUltima = true;
                framesDesdeMeta = 0;
            }
            framesDesdeMeta++;
        }
        fclose(f);

        out += "Tipo: DV (DIF bruto)\n";
        out += "Tamaño de fotograma detectado: " + std::to_string(frameSize) + " bytes\n";
        out += "Fotogramas completos: " + std::to_string(totalFrames) + "\n";
        out += "Cabeceras DV inválidas: " + std::to_string(malasCabeceras) + "\n";
        out += "Fotogramas con fecha/hora: " + std::to_string(conFecha) + "\n";
        out += "Fotogramas con timecode:   " + std::to_string(conTc) + "\n";
        out += "Primera fecha/hora: " + (havePrimeraFecha ? metaFecha(primeraFecha) : std::string("(ninguna)")) + "\n";
        out += "Primer timecode:    " + (havePrimeraTc ? metaTimecode(primeraTc) : std::string("(ninguno)")) + "\n";
        out += "Última fecha/hora:  " + (haveUltima && ultimaMeta.haveDate ? metaFecha(ultimaMeta) : std::string("(ninguna)")) + "\n";
        out += "Último timecode:    " + (haveUltima && ultimaMeta.haveTc ? metaTimecode(ultimaMeta) : std::string("(ninguno)")) + "\n";
        out += "Discontinuidades detectadas: " + std::to_string(cortes.size()) + "\n";
        for (size_t i = 0; i < cortes.size() && i < 40; i++) out += cortes[i];
        if (cortes.size() > 40) out += "    ... (" + std::to_string(cortes.size() - 40) + " más)\n";
        out += "\n" + lineaSha;
        if (texto) *texto = out;
        return true;
    }

    // ------------------------- HDV -------------------------
    tapecap::HdvTsParser parser;
    int pmtPid = -1, videoPid = -1, auxPid = -1, audioPid = -1, audioType = 0;
    std::vector<std::pair<int, int>> streams;
    uint64_t paquetes = 0, syncErr = 0, auxPaquetes = 0, auxConAncla = 0;
    uint64_t userData = 0;
    std::string primerAuxHex, primerUserDataHex;
    std::vector<unsigned char> bufUserData;
    bool capturandoUserData = false;

    uint32_t vidShift = 0xffffffffu;
    uint64_t cuadrosES = 0, cuadrosDesdeMeta = 0;
    uint64_t gopsES = 0, seqES = 0;

    tapecap::TapeMeta prevFecha, prevTc, ultimaMetaLeida;
    bool havePrevFecha = false, havePrevTc = false, haveLeida = false;
    tapecap::TapeMeta primeraMeta, primeraMetaFecha, primeraMetaTc;
    bool havePrimeraMeta = false, havePrimeraFecha = false, havePrimeraTc = false;
    std::vector<std::string> cortes;

    unsigned char pkt[188];
    uint64_t offset = 0;
    while (fread(pkt, 1, sizeof(pkt), f) == sizeof(pkt))
    {
        const uint64_t off = offset;
        offset += 188;
        paquetes++;
        if (pkt[0] != 0x47) { syncErr++; continue; }

        const int pid = ((pkt[1] & 0x1f) << 8) | pkt[2];
        const int pusi = (pkt[1] >> 6) & 1;
        const int ps = tsPayloadStart(pkt);

        if (ps >= 0 && pusi)
        {
            if (pid == 0)
            {
                int p = parsePat(pkt, ps);
                if (p >= 0) pmtPid = p;
            }
            else if (pmtPid >= 0 && pid == pmtPid)
            {
                parsePmt(pkt, ps, &streams, &videoPid, &auxPid, &audioPid, &audioType);
            }
        }

        if (auxPid >= 0 && pid == auxPid && pusi && ps >= 0)
        {
            auxPaquetes++;
            const unsigned char *body = pkt + ps;
            const int len = 188 - ps;
            if (scanAuxAnchor(body, len)) auxConAncla++;
            if (primerAuxHex.empty()) primerAuxHex = hexDump(body, (size_t)std::min(64, len));
        }

        if (videoPid >= 0 && pid == videoPid && ps >= 0)
        {
            for (int i = ps; i < 188; i++)
            {
                const unsigned char byte = pkt[i];
                vidShift = (vidShift << 8) | byte;
                if (vidShift == 0x000001b3u) seqES++;
                else if (vidShift == 0x000001b8u) gopsES++;
                else if (vidShift == 0x00000100u) { cuadrosES++; cuadrosDesdeMeta++; }
                if (vidShift == 0x000001b2u)
                {
                    userData++;
                    if (userData == 1) { bufUserData.clear(); capturandoUserData = true; }
                }
                else if (capturandoUserData && bufUserData.size() < 32)
                {
                    bufUserData.push_back(byte);
                    if (bufUserData.size() == 32)
                    {
                        primerUserDataHex = hexDump(bufUserData.data(), bufUserData.size());
                        capturandoUserData = false;
                    }
                }
            }
        }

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
                if (m.haveTc) { prevTc = m; havePrevTc = true; }
                haveLeida = true;
            }
            else
            {
                tapecap::TapeMeta anterior;
                if (havePrevFecha) { anterior.haveDate = true; anterior.year = prevFecha.year; anterior.month = prevFecha.month; anterior.day = prevFecha.day; anterior.hour = prevFecha.hour; anterior.minute = prevFecha.minute; anterior.second = prevFecha.second; }
                if (havePrevTc) { anterior.haveTc = true; anterior.tcH = prevTc.tcH; anterior.tcM = prevTc.tcM; anterior.tcS = prevTc.tcS; anterior.tcF = prevTc.tcF; }
                tapecap::HdvStats tmp = parser.Stats();
                const bool hayFps = (tmp.haveSeq && tmp.frameRate > 0);
                double fpsActual = hayFps ? tmp.frameRate : 25.0;
                int fpsNominal = fpsActual > 26.0 ? 30 : 25;
                long long fe = (long long)std::max<uint64_t>(1, cuadrosDesdeMeta);
                std::string causa;
                bool corte = false;
                if (hayFps)
                {
                    if ((anterior.haveDate && m.haveDate) || (anterior.haveTc && m.haveTc))
                        corte = cortarPorMeta(anterior, m, 2.0, 2, fpsNominal, fe, (double)fe / fpsActual, &causa);
                    if (!corte && m.sceneStart && !ultimaMetaLeida.sceneStart) { corte = true; causa = "inicio_escena"; }
                }
                if (corte)
                {
                    char b[320];
                    snprintf(b, sizeof(b), "    corte en offset %llu (paquete %llu): %s | fecha=%s | tc=%s | sceneStart=%d\n",
                             (unsigned long long)off, (unsigned long long)(off / 188), causa.c_str(),
                             metaFecha(m).c_str(), metaTimecode(m).c_str(), m.sceneStart ? 1 : 0);
                    cortes.push_back(b);
                }
                if (m.haveDate) { prevFecha = m; havePrevFecha = true; }
                if (m.haveTc) { prevTc = m; havePrevTc = true; }
            }
            ultimaMetaLeida = m;
            cuadrosDesdeMeta = 0;
        }
    }
    fclose(f);

    tapecap::HdvStats s = parser.Stats();
    out += "Tipo: HDV (MPEG-2 Transport Stream)\n";
    out += "Paquetes TS de 188 bytes: " + std::to_string(paquetes) + "\n";
    out += "Errores de sincronismo (falta 0x47): " + std::to_string(syncErr) + "\n";
    out += "PMT PID: " + hexPid(pmtPid) + "\n";
    out += "Flujos anunciados en el PMT:\n";
    if (streams.empty()) out += "    (ninguno)\n";
    for (size_t i = 0; i < streams.size(); i++)
    {
        char b[160];
        snprintf(b, sizeof(b), "    stream_type 0x%02X  PID 0x%04X  (%s)\n",
                 streams[i].first, streams[i].second, descStream(streams[i].first).c_str());
        out += b;
    }
    out += "PID de vídeo: " + hexPid(videoPid) + "\n";
    out += "PID AUX:      " + hexPid(auxPid) + "\n";
    out += "PES AUX recibidos: " + std::to_string(s.auxPackets) + "\n";
    out += "AUX Sony A1 decodificados (formato dvgrab 3.5): " + std::to_string(s.auxSonyA1) + "\n";
    out += "AUX decodificados con formato antiguo 0x63: " + std::to_string(s.auxLegacy) + "\n";
    out += "AUX con patrón 0x63/0xCx/0xFF: " + std::to_string(auxConAncla) + "\n";
    if (!primerAuxHex.empty()) out += "Primer AUX (64 bytes tras cabecera TS): " + primerAuxHex + "\n";
    out += "Secuencias (00 00 01 B3): " + std::to_string(seqES) + "\n";
    out += "GOPs (00 00 01 B8):       " + std::to_string(gopsES) + "\n";
    out += "Cuadros (00 00 01 00):   " + std::to_string(cuadrosES) + "\n";
    out += "user_data (00 00 01 B2): " + std::to_string(userData) + "\n";
    if (!primerUserDataHex.empty()) out += "Primer user_data (32 bytes): " + primerUserDataHex + "\n";
    if (s.haveSeq)
    {
        char b[160];
        snprintf(b, sizeof(b), "Vídeo: %dx%d @ %.2f fps, ~%.1f Mbit/s\n", s.width, s.height, s.frameRate, s.bitRate / 1e6);
        out += b;
    }
    if (s.haveGopTc)
    {
        char b[96];
        snprintf(b, sizeof(b), "Timecode del GOP header (MPEG-2): %02d:%02d:%02d:%02d\n",
                 s.gopTcH, s.gopTcM, s.gopTcS, s.gopTcF);
        out += b;
    }
    else
    {
        out += "Timecode del GOP header (MPEG-2): (no encontrado)\n";
    }
    out += "Primera fecha/hora: " + (havePrimeraFecha ? metaFecha(primeraMetaFecha) : std::string("(ninguna)")) + "\n";
    out += "Primer timecode:    " + (havePrimeraTc ? metaTimecode(primeraMetaTc) : std::string("(ninguno)")) + "\n";
    tapecap::TapeMeta ultima;
    if (parser.Latest(&ultima))
    {
        out += "Última fecha/hora:  " + (ultima.haveDate ? metaFecha(ultima) : std::string("(ninguna)")) + "\n";
        out += "Último timecode:    " + (ultima.haveTc ? metaTimecode(ultima) : std::string("(ninguno)")) + "\n";
        out += "Último sceneStart:  " + std::string(ultima.sceneStart ? "sí" : "no") + "\n";
    }
    out += "Discontinuidades detectadas: " + std::to_string(cortes.size()) + "\n";
    for (size_t i = 0; i < cortes.size() && i < 40; i++) out += cortes[i];
    if (cortes.size() > 40) out += "    ... (" + std::to_string(cortes.size() - 40) + " más)\n";
    out += "\n" + lineaSha;
    if (texto) *texto = out;
    (void)audioPid; (void)audioType;
    return true;
}

} // namespace tp
