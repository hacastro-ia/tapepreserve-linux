//
//  vista_previa.h — vista previa en vivo sin bloquear la captura
//
#ifndef TP_VISTA_PREVIA_H
#define TP_VISTA_PREVIA_H

#include <atomic>
#include <functional>
#include <string>

namespace tp {

// Decodifica el flujo capturado en un proceso ffmpeg aparte. La captura llama a
// empujar() sin bloquear; si la cola está llena, se descartan datos SOLO de la
// vista previa. La vista previa nunca toca el maestro ni las escenas.
class VistaPrevia
{
public:
#if defined(__APPLE__)
    static const int kAncho = 640;
    static const int kAlto  = 360;
#else
    static const int kAncho = 560;   // Linux: un poco más pequeño para equipos antiguos
    static const int kAlto  = 315;
#endif

    VistaPrevia();
    ~VistaPrevia();

    // Lanza ffmpeg y los hilos de bombeo. Si falla, devuelve false y la captura
    // debe seguir sin vista previa.
    bool iniciar(const std::string &ruta_ffmpeg, bool hdv,
                  std::function<void(const unsigned char *, size_t)> onFrame,
                  std::string *error);

    void detener();
    bool activa() const;

    // Se llama desde el hilo lector del maestro. Nunca bloquea a dvgrab: si no
    // hay hueco suficiente devuelve false y el llamador decide descartar la
    // unidad completa (fotograma DV o GOP HDV).
    bool empujar(const unsigned char *datos, size_t n);
    size_t espacioLibre() const;
    void registrarDescarte();
    unsigned long long descartados() const;

    // Busca un ffmpeg ejecutable: ruta preferida, variable TAPEPRESERVE_FFMPEG,
    // rutas habituales de macOS y PATH.
    static std::string buscarFfmpeg(const std::string &preferida = "");

private:
    struct Impl;
    Impl *impl_;
};

} // namespace tp

#endif
