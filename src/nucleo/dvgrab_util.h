//
//  dvgrab_util.h — construcción de argumentos de dvgrab y lectura de su salida
//
#ifndef TP_DVGRAB_UTIL_H
#define TP_DVGRAB_UTIL_H

#include <cstdint>
#include <string>
#include <vector>

namespace tp {
namespace dvgrab {

struct Opciones
{
    int puerto = -1;        // índice de tarjeta raw1394 (0 = /dev/fw0, 1 = /dev/fw1, ...)
    uint64_t guid = 0;     // 0 = primera cámara del puerto
    bool hdv = false;       // false = raw DV (.dv), true = hdv (.m2t)
    std::string base;      // ruta base SIN extensión y SIN -001; dvgrab añade -NNN.ext
};

// Argumentos (sin el ejecutable) para:
//   dvgrab -interactive -card N [-guid HEX] -format raw|hdv -s 0 -F 0 <base>
std::vector<std::string> construirArgumentos(const Opciones &op);

struct Linea
{
    bool esAdvertenciaPerdidos = false;
    uint64_t perdidos = 0;
    bool esAdvertenciaDanados = false;
    uint64_t danados = 0;
    bool esError = false;
    bool esEstadoFinal = false;   // línea ""archivo": X MiB N frames timecode ... date ..."
    int frames = 0;
    std::string timecode;        // "HH:MM:SS:FF"
    std::string fecha;           // "AAAA-MM-DD HH:MM:SS"
    std::string texto;           // línea limpia (sin \r ni espacios extremos)
};

// Interpreta una línea de la salida de dvgrab. Reconocer las advertencias finales
// ("Warning: N dropped frames.", "Warning: N damaged frames."), errores y la
// línea de estado final. Nunca modifica nada.
Linea interpretarLinea(const std::string &linea);

} // namespace dvgrab
} // namespace tp

#endif
