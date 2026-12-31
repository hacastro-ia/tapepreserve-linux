//
//  dvgrab_util.cpp
//
#include "nucleo/dvgrab_util.h"

#include <cstdio>
#include <cstring>

namespace tp {
namespace dvgrab {

std::vector<std::string> construirArgumentos(const Opciones &op)
{
    std::vector<std::string> args;
    args.push_back("-interactive");   // permite controlar la cinta con stdin ('c', 'k', 'p', 'q', ...)
    if (op.puerto >= 0)
    {
        args.push_back("-card");
        args.push_back(std::to_string(op.puerto));
    }
    if (op.guid != 0)
    {
        char b[32];
        snprintf(b, sizeof(b), "%llx", (unsigned long long)op.guid);
        args.push_back("-guid");
        args.push_back(b);
    }
    args.push_back("-format");
    args.push_back(op.hdv ? "hdv" : "raw");
    args.push_back("-s");             // tamaño máximo de archivo: 0 = sin límite
    args.push_back("0");
    args.push_back("-F");             // fotogramas máximos por archivo: 0 = sin límite
    args.push_back("0");
    // dvgrab escribe <base>NNN.ext; se termina la base en '-' para obtener
    // <base>-001.dv|.m2t de forma predecible (como en los ejemplos de dvgrab).
    if (!op.base.empty() && op.base.back() == '-')
        args.push_back(op.base);
    else
        args.push_back(op.base + "-");
    return args;
}

static std::string limpiarLinea(const std::string &linea)
{
    size_t a = 0, b = linea.size();
    while (a < b && (linea[a] == ' ' || linea[a] == '\t' || linea[a] == '\r' || linea[a] == '\n')) a++;
    while (b > a && (linea[b - 1] == ' ' || linea[b - 1] == '\t' || linea[b - 1] == '\r' || linea[b - 1] == '\n')) b--;
    return linea.substr(a, b - a);
}

Linea interpretarLinea(const std::string &linea)
{
    Linea l;
    l.texto = limpiarLinea(linea);
    if (l.texto.empty()) return l;

    int n = 0;
    if (l.texto.find("dropped frames") != std::string::npos &&
        sscanf(l.texto.c_str(), "Warning: %d dropped frames.", &n) == 1)
    {
        l.esAdvertenciaPerdidos = true;
        l.perdidos = (n > 0) ? (uint64_t)n : 0;
        return l;
    }
    if (l.texto.find("damaged frames") != std::string::npos &&
        sscanf(l.texto.c_str(), "Warning: %d damaged frames.", &n) == 1)
    {
        l.esAdvertenciaDanados = true;
        l.danados = (n > 0) ? (uint64_t)n : 0;
        return l;
    }

    if (l.texto.compare(0, 6, "Error:") == 0 ||
        l.texto.find("no DV") != std::string::npos ||
        l.texto.find("no HDV") != std::string::npos ||
        l.texto.find("no camera exists") != std::string::npos)
    {
        l.esError = true;
    }

    // Línea de estado que imprime dvgrab al cerrar un archivo:
    // "archivo":   12.34 MiB   300 frames timecode 00:00:05.00 date 2005.07.14 18:32:05
    float mb = 0.0f;
    int fr = 0, th = 0, tm = 0, ts = 0, tf = 0, y = 0, mo = 0, d = 0, hh = 0, mi = 0, ss = 0;
    if (sscanf(l.texto.c_str(),
               "\"%*[^\"]\": %f MiB %d frames timecode %d:%d:%d.%d date %d.%d.%d %d:%d:%d",
               &mb, &fr, &th, &tm, &ts, &tf, &y, &mo, &d, &hh, &mi, &ss) == 12)
    {
        l.esEstadoFinal = true;
        l.frames = fr;
        char b[32];
        snprintf(b, sizeof(b), "%02d:%02d:%02d:%02d", th, tm, ts, tf);
        l.timecode = b;
        snprintf(b, sizeof(b), "%04d-%02d-%02d %02d:%02d:%02d", y, mo, d, hh, mi, ss);
        l.fecha = b;
    }
    return l;
}

} // namespace dvgrab
} // namespace tp
