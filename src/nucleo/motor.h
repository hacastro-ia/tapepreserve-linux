//
//  motor.h — motor de captura y control de cinta para TapePreserve
//
#ifndef TP_MOTOR_H
#define TP_MOTOR_H

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "nucleo/divisor.h"

namespace tp {

class VistaPrevia;

struct InfoDispositivo
{
    uint64_t guid = 0;
    std::string nombre;
    std::string fabricante;
    std::string formato_capacidad;    // "DV", "HDV / MPEG-TS", "desconocido"
    bool subunidad_cinta = false;
    bool conectada = false;
    bool soporta_fcp = false;
    unsigned plugs_entrada = 0;
    unsigned plugs_salida = 0;
    int puerto_firewire = -1;         // índice raw1394 / dvgrab -card (0 = /dev/fw0, 1 = /dev/fw1, ...)
    std::string ruta_dispositivo;     // Linux: /dev/fwN; macOS: vacío (FireWire integrado)

    // Consulta en vivo (abre la cámara brevemente)
    bool info_ok = false;
    Formato formato_actual = FORMATO_AUTO;
    std::string timecode;
    std::string estado_transporte;
    std::string detalle;
};

struct EstadoMotor
{
    std::string fase = "inactivo";    // inactivo | capturando | procesando | terminado | error
    bool capturando = false;
    bool procesando = false;
    bool terminado = false;
    bool con_error = false;
    bool pausado = false;

    std::string mensaje;
    std::string resumen;
    std::string motivo_parada;

    Formato formato = FORMATO_AUTO;
    std::string etiqueta;
    std::string dispositivo;
    std::string guid;

    std::string ruta_maestro;
    std::string ruta_maestro_parcial;
    std::string carpeta_cinta;
    std::string ruta_informe_txt;
    std::string ruta_informe_json;
    std::string ruta_manifiesto;
    std::string ruta_sha256sums;

    std::string timecode;
    std::string fecha_hora;
    double duracion_s = 0.0;
    double velocidad_mb_s = 0.0;

    uint64_t bytes = 0;
    uint64_t frames = 0;
    uint64_t pictures = 0;
    uint64_t dropped = 0;
    uint64_t wrong_mode = 0;
    uint64_t cc_errors = 0;

    uint64_t libre_bytes = 0;
    bool libre_ok = false;

    uint64_t preview_dropped = 0;
    bool preview_activa = false;

    int ancho = 0;
    int alto = 0;
    double fps = 0.0;
    bool hdv_video = false;
    bool hdv_audio = false;
    bool hdv_aux = false;
    int hdv_audio_type = 0;

    std::vector<Escena> escenas;
    std::string registro;             // registro acumulado de la última captura
};

struct OpcionesMotor
{
    uint64_t guid = 0;
    int puerto_firewire = -1;        // Linux: -1 = detectar en todos los /dev/fw*; >=0 = forzar tarjeta
    Formato formato = FORMATO_AUTO;
    std::string etiqueta = "Cinta";
    std::string destino;             // carpeta base donde se creará <etiqueta>_<fecha>/
    int duracion_max_s = 0;         // 0 = sin límite (hasta pulsar Detener)
    int eot_timeout_ms = 0;         // 0 = no parar por silencio
    bool control = true;
    bool vista_previa = true;
    std::string ruta_ffmpeg;        // vacío = buscar automáticamente
    OpcionesDivision division;
};

class Motor
{
public:
    Motor();
    ~Motor();

    std::vector<InfoDispositivo> listar_dispositivos();
    bool consultar_dispositivo(uint64_t guid, InfoDispositivo *out, std::string *error);
    bool comando_transporte(const std::string &comando, uint64_t guid, std::string *error);

    bool iniciar_captura(const OpcionesMotor &op, std::string *error);
    bool iniciar_redivision(const std::string &ruta_maestro, Formato formato,
                             const std::string &carpeta_cinta,
                             const OpcionesDivision &division, std::string *error);

    void detener_captura();
    void pausar();
    void reanudar();

    // Monitor en vivo (vista previa sin capturar): lanza un dvgrab pasivo
    // (-noavc) que envía el flujo a ffmpeg sin escribir ningún archivo.
    bool iniciar_monitor_en_vivo(uint64_t guid, Formato formato,
                                  const std::string &ruta_ffmpeg, std::string *error);
    void detener_monitor_en_vivo();
    bool monitor_activo() const { return monitor_activo_.load(); }

    EstadoMotor estado() const;
    bool ocupado() const { return ocupado_.load(); }

    void set_callback_vista(std::function<void(const unsigned char *, size_t)> cb);

    static std::string version() { return "0.2.0"; }

private:
    std::thread hilo_;
    std::atomic<bool> ocupado_{false};
    std::atomic<bool> pedir_parar_{false};
    std::atomic<bool> dispositivo_gone_{false};
    std::atomic<int> orden_{0};       // 0 nada, 1 pausa, 2 reanudar

    mutable std::mutex estado_mtx_;
    EstadoMotor estado_;
    std::mutex hw_mtx_;               // serializa apertura de cámara / consultas

    std::mutex cb_mtx_;
    std::function<void(const unsigned char *, size_t)> cb_vista_;

    // Estado del monitor en vivo (dvgrab pasivo -> ffmpeg, sin archivos).
    std::mutex monitor_mtx_;
    std::thread monitor_hilo_;
    std::atomic<bool> monitor_parar_{false};
    std::atomic<bool> monitor_activo_{false};
    int monitor_pid_ = -1;
    int monitor_fd_ = -1;
    int monitor_stdin_fd_ = -1;
    VistaPrevia *monitor_vista_ = nullptr;

    void log(const std::string &linea);
    void actualizar(const std::function<void(EstadoMotor &)> &fn);
    bool ejecutar_captura(const OpcionesMotor &op, std::string *error);
    bool ejecutar_redivision(const std::string &ruta_maestro, Formato formato,
                              const std::string &carpeta_cinta,
                              const OpcionesDivision &division, DatosCaptura captura);
};

} // namespace tp

#endif
