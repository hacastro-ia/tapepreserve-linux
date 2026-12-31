//
//  comun.cpp — utilidades compartidas
//
#include "nucleo/comun.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#if defined(__linux__)
#include <sys/statfs.h>
#else
#include <sys/mount.h>
#endif
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

namespace tp {

const char *nombreFormato(Formato f)
{
    switch (f)
    {
        case FORMATO_DV:  return "DV/Digital8";
        case FORMATO_HDV: return "HDV";
        default:           return "Automático";
    }
}

const char *extensionFormato(Formato f)
{
    switch (f)
    {
        case FORMATO_DV:  return ".dv";
        case FORMATO_HDV: return ".m2t";
        default:           return "";
    }
}

Formato formatoPorExtension(const std::string &ruta)
{
    std::string r = ruta;
    for (size_t i = 0; i < r.size(); i++)
    {
        if (r[i] >= 'A' && r[i] <= 'Z') r[i] = (char)(r[i] - 'A' + 'a');
    }
    if (r.size() >= 3 && r.compare(r.size() - 3, 3, ".dv") == 0) return FORMATO_DV;
    if (r.size() >= 4 && r.compare(r.size() - 4, 4, ".m2t") == 0) return FORMATO_HDV;
    if (r.size() >= 3 && r.compare(r.size() - 3, 3, ".ts") == 0) return FORMATO_HDV;
    return FORMATO_AUTO;
}

static std::string formatearFecha(const char *fmt)
{
    time_t ahora = time(nullptr);
    struct tm tmv;
    localtime_r(&ahora, &tmv);
    char buf[64];
    strftime(buf, sizeof(buf), fmt, &tmv);
    return buf;
}

std::string fechaIsoLocal() { return formatearFecha("%Y-%m-%d %H:%M:%S"); }
std::string fechaCompactaLocal() { return formatearFecha("%Y%m%d-%H%M%S"); }

std::string sanitizarEtiqueta(const std::string &etiqueta)
{
    std::string salida;
    const size_t n = etiqueta.size();
    for (size_t i = 0; i < n; )
    {
        unsigned char c = (unsigned char)etiqueta[i];
        if (c >= 0x80)
        {
            // Transliteración de los acentos más habituales del español (UTF-8 de 2 bytes).
            const char *rep = nullptr;
            if (i + 1 < n)
            {
                unsigned char d = (unsigned char)etiqueta[i + 1];
                if (c == 0xC3)
                {
                    switch (d)
                    {
                        case 0xA1: case 0xA0: case 0xA4: rep = "a"; break; // á à ä
                        case 0x81: case 0x80: case 0x84: rep = "A"; break; // Á À Ä
                        case 0xA9: case 0xA8: case 0xAB: rep = "e"; break; // é è ë
                        case 0x89: case 0x88: case 0x8B: rep = "E"; break; // É È Ë
                        case 0xAD: case 0xAC: case 0xAF: rep = "i"; break; // í ì ï
                        case 0x8D: case 0x8C: case 0x8F: rep = "I"; break; // Í Ì Ï
                        case 0xB3: case 0xB2: case 0xB6: rep = "o"; break; // ó ò ö
                        case 0x93: case 0x92: case 0x96: rep = "O"; break; // Ó Ò Ö
                        case 0xBA: case 0xB9: case 0xBC: rep = "u"; break; // ú ù ü
                        case 0x9A: case 0x99: case 0x9C: rep = "U"; break; // Ú Ù Ü
                        case 0xB1: rep = "n"; break;                       // ñ
                        case 0x91: rep = "N"; break;                       // Ñ
                        default: break;
                    }
                }
            }
            if (rep) salida += rep;
            i += 2;
            continue;
        }
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_')
        {
            salida += (char)c;
        }
        else if (c == ' ' || c == '-' || c == '.')
        {
            if (!salida.empty() && salida.back() != '-') salida += '-';
        }
        i++;
    }
    while (!salida.empty() && salida.back() == '-') salida.pop_back();
    if (salida.empty()) salida = "Cinta";
    if (salida.size() > 40) salida = salida.substr(0, 40);
    return salida;
}

std::string humanSize(unsigned long long bytes)
{
    char b[48];
    double mb = bytes / 1e6;
    if (mb >= 1000.0) snprintf(b, sizeof(b), "%.2f GB", mb / 1000.0);
    else if (mb >= 1.0) snprintf(b, sizeof(b), "%.1f MB", mb);
    else snprintf(b, sizeof(b), "%.0f KB", bytes / 1e3);
    return b;
}

std::string duracionHMS(double segundos)
{
    if (segundos < 0) segundos = 0;
    long total = (long)(segundos + 0.5);
    char b[32];
    snprintf(b, sizeof(b), "%02ld:%02ld:%02ld", total / 3600, (total / 60) % 60, total % 60);
    return b;
}

std::string dirnameDe(const std::string &ruta)
{
    size_t p = ruta.find_last_of('/');
    if (p == std::string::npos) return ".";
    if (p == 0) return "/";
    return ruta.substr(0, p);
}

std::string basenameDe(const std::string &ruta)
{
    size_t p = ruta.find_last_of('/');
    if (p == std::string::npos) return ruta;
    return ruta.substr(p + 1);
}

bool existeArchivo(const std::string &ruta)
{
    struct stat st;
    return stat(ruta.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

bool existeDirectorio(const std::string &ruta)
{
    struct stat st;
    return stat(ruta.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

uint64_t tamanoArchivo(const std::string &ruta)
{
    struct stat st;
    if (stat(ruta.c_str(), &st) != 0) return 0;
    return (uint64_t)st.st_size;
}

bool libreEnRuta(const std::string &ruta, unsigned long long *libre, std::string *tipoFs)
{
    std::string p = ruta;
    while (!p.empty() && !existeDirectorio(p))
    {
        std::string d = dirnameDe(p);
        if (d == p) break;
        p = d;
    }
    if (p.empty()) p = ".";
    struct statfs s;
    if (statfs(p.c_str(), &s) != 0) return false;
    *libre = (unsigned long long)s.f_bavail * (unsigned long long)s.f_bsize;
    if (tipoFs)
    {
#ifdef __APPLE__
        *tipoFs = s.f_fstypename;
#else
        const unsigned long t = (unsigned long)s.f_type;
        if (t == 0x4d44UL)        *tipoFs = "msdos";
        else if (t == 0xEF53UL)   *tipoFs = "ext";
        else if (t == 0x58465342UL) *tipoFs = "xfs";
        else if (t == 0x9123683EUL) *tipoFs = "btrfs";
        else if (t == 0x01021994UL) *tipoFs = "tmpfs";
        else                       *tipoFs = "linux";
#endif
    }
    return true;
}

bool crearDirectorios(const std::string &ruta, std::string *error)
{
    if (ruta.empty())
    {
        if (error) *error = "Ruta de carpeta vacía";
        return false;
    }
    std::string actual;
    size_t i = 0;
    if (ruta[0] == '/')
    {
        actual = "/";
        i = 1;
    }
    while (i <= ruta.size())
    {
        size_t slash = ruta.find('/', i);
        std::string parte = ruta.substr(i, slash == std::string::npos ? std::string::npos : slash - i);
        if (!parte.empty())
        {
            if (!actual.empty() && actual.back() != '/') actual += "/";
            actual += parte;
            struct stat st;
            if (stat(actual.c_str(), &st) == 0)
            {
                if (!S_ISDIR(st.st_mode))
                {
                    if (error) *error = "No es una carpeta: " + actual;
                    return false;
                }
            }
            else
            {
                if (mkdir(actual.c_str(), 0755) != 0 && errno != EEXIST)
                {
                    if (error) *error = "No se pudo crear la carpeta '" + actual + "': " + strerror(errno);
                    return false;
                }
            }
        }
        if (slash == std::string::npos) break;
        i = slash + 1;
    }
    return true;
}

bool escribirArchivoTexto(const std::string &ruta, const std::string &contenido, std::string *error)
{
    FILE *f = fopen(ruta.c_str(), "wb");
    if (!f)
    {
        if (error) *error = "No se pudo crear '" + ruta + "': " + strerror(errno);
        return false;
    }
    size_t escrito = fwrite(contenido.data(), 1, contenido.size(), f);
    fflush(f);
    fsync(fileno(f));
    fclose(f);
    if (escrito != contenido.size())
    {
        if (error) *error = "No se pudo escribir completo el archivo '" + ruta + "'";
        return false;
    }
    return true;
}

bool leerArchivoTexto(const std::string &ruta, std::string *contenido)
{
    FILE *f = fopen(ruta.c_str(), "rb");
    if (!f) return false;
    std::string datos;
    char buf[8192];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) datos.append(buf, n);
    fclose(f);
    *contenido = datos;
    return true;
}

static long long diasDesdeCivil(int y, unsigned m, unsigned d)
{
    y -= (m <= 2) ? 1 : 0;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (long long)era * 146097LL + (long long)doe - 719468LL;
}

std::string metaFecha(const tapecap::TapeMeta &m)
{
    if (!m.haveDate) return "";
    char b[32];
    snprintf(b, sizeof(b), "%04d-%02d-%02d %02d:%02d:%02d",
             m.year, m.month, m.day, m.hour, m.minute, m.second);
    return b;
}

std::string metaTimecode(const tapecap::TapeMeta &m)
{
    if (!m.haveTc) return "";
    char b[24];
    snprintf(b, sizeof(b), "%02d:%02d:%02d:%02d", m.tcH, m.tcM, m.tcS, m.tcF);
    return b;
}

bool metaTieneAlgo(const tapecap::TapeMeta &m)
{
    return m.haveDate || m.haveTc;
}

long long metaSegundos(const tapecap::TapeMeta &m)
{
    long long dias = diasDesdeCivil(m.year, (unsigned)m.month, (unsigned)m.day);
    return ((dias * 24 + m.hour) * 60 + m.minute) * 60 + m.second;
}

long long metaTcFrames(const tapecap::TapeMeta &m, int fpsNominal)
{
    if (fpsNominal <= 0) fpsNominal = 25;
    long long segundos = (long long)m.tcH * 3600 + (long long)m.tcM * 60 + m.tcS;
    return segundos * fpsNominal + m.tcF;
}

bool mismaMeta(const tapecap::TapeMeta &a, const tapecap::TapeMeta &b)
{
    if (a.haveDate != b.haveDate || a.haveTc != b.haveTc || a.sceneStart != b.sceneStart) return false;
    if (a.haveDate &&
        (a.year != b.year || a.month != b.month || a.day != b.day ||
         a.hour != b.hour || a.minute != b.minute || a.second != b.second))
        return false;
    if (a.haveTc &&
        (a.tcH != b.tcH || a.tcM != b.tcM || a.tcS != b.tcS || a.tcF != b.tcF))
        return false;
    return true;
}

bool cortarPorMeta(const tapecap::TapeMeta &anterior, const tapecap::TapeMeta &actual,
                    double toleranciaFechaSeg, int toleranciaTcFrames, int fpsNominal,
                    long long fotogramasEsperados, double segundosEsperados,
                    std::string *causa)
{
    bool cambioFecha = false;
    bool cambioTc = false;
    if (fotogramasEsperados < 1) fotogramasEsperados = 1;

    if (anterior.haveDate && actual.haveDate)
    {
        long long diff = metaSegundos(actual) - metaSegundos(anterior);
        // Se descuenta lo que debería haber avanzado el reloj según los fotogramas vistos.
        if (diff < 0 || ((double)diff - segundosEsperados) > toleranciaFechaSeg)
            cambioFecha = true;
    }
    if (anterior.haveTc && actual.haveTc)
    {
        long long diff = metaTcFrames(actual, fpsNominal) - metaTcFrames(anterior, fpsNominal);
        // diff == 0 se ignora: los paquetes de metadatos pueden repetir el mismo valor
        // entre fotogramas y no queremos falsos cortes.
        if (diff < 0 || diff > fotogramasEsperados + toleranciaTcFrames)
            cambioTc = true;
    }

    if (causa)
    {
        if (cambioFecha && cambioTc) *causa = "cambio_fecha_hora_y_salto_timecode";
        else if (cambioFecha)        *causa = "cambio_fecha_hora";
        else if (cambioTc)           *causa = "salto_timecode";
        else                          *causa = "";
    }
    return cambioFecha || cambioTc;
}

std::string escaparJson(const std::string &s)
{
    std::string out;
    out.reserve(s.size() + 8);
    for (size_t i = 0; i < s.size(); i++)
    {
        unsigned char c = (unsigned char)s[i];
        switch (c)
        {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20)
                {
                    char b[8];
                    snprintf(b, sizeof(b), "\\u%04x", c);
                    out += b;
                }
                else
                {
                    out += (char)c;
                }
        }
    }
    return out;
}

std::string escaparTxt(const std::string &s)
{
    std::string out;
    for (size_t i = 0; i < s.size(); i++)
    {
        if (s[i] == '\n' || s[i] == '\r' || s[i] == '\t') out += ' ';
        else out += s[i];
    }
    return out;
}

} // namespace tp
