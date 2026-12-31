//
//  divisor.h — división del maestro en escenas sin recodificar e informe por cinta
//
#ifndef TP_DIVISOR_H
#define TP_DIVISOR_H

#include <cstdint>
#include <string>
#include <vector>

#include "comun.h"

namespace tp {

struct Escena
{
    int numero = 0;
    std::string archivo;                 // solo el nombre, p. ej. "Cinta_escena-001_2005-07-14_18-32-05.dv"
    std::string ruta;                    // ruta completa
    uint64_t offset_maestro = 0;        // inicio del rango contiguo en el maestro
    uint64_t bytes = 0;                 // tamaño del rango contiguo copiado del maestro
    uint64_t prefijo_pat_offset = 0;     // HDV: paquete PAT original copiado delante (0 = no)
    uint64_t prefijo_pmt_offset = 0;     // HDV: paquete PMT original copiado delante (0 = no)
    uint64_t prefijo_bytes = 0;         // bytes añadidos delante (0, 188 o 376)
    std::string causa_corte;            // inicio | cambio_fecha_hora | salto_timecode | cambio_fecha_hora_y_salto_timecode
    std::string fecha_hora_grabacion;    // "AAAA-MM-DD HH:MM:SS" o ""
    std::string timecode_inicio;        // "HH:MM:SS:FF" o ""
    std::string timecode_fin;           // "HH:MM:SS:FF" o ""
    double duracion_s = 0.0;
    bool duracion_estimada = false;
    uint64_t fotogramas = 0;            // DV: fotogramas exactos
    uint64_t gops = 0;                  // HDV: GOPs estimados
    std::string sha256;                 // SHA-256 del archivo final de la escena
};

struct DatosMaestro
{
    std::string ruta;
    std::string archivo;
    Formato formato = FORMATO_AUTO;
    uint64_t bytes = 0;
    std::string sha256;
    double duracion_s = 0.0;
    bool duracion_estimada = false;
    uint64_t fotogramas = 0;            // DV
    uint64_t gops = 0;                  // HDV
    uint64_t cuadros = 0;               // HDV: picture_header
    double fps = 0.0;
    int ancho = 0;
    int alto = 0;
    uint64_t frame_size_dv = 0;
    bool hdv_have_streams = false;
    bool hdv_have_video = false;
    bool hdv_have_audio = false;
    bool hdv_have_aux = false;
    int hdv_audio_type = 0;
    uint64_t hdv_cc_errors = 0;
    uint64_t ts_paquetes = 0;
    uint64_t ts_sync_errors = 0;
    uint64_t bytes_sobrantes = 0;
    bool tiene_fecha_inicio = false;
    bool tiene_fecha_fin = false;
    bool tiene_tc_inicio = false;
    bool tiene_tc_fin = false;
    std::string fecha_inicio;
    std::string fecha_fin;
    std::string timecode_inicio;
    std::string timecode_fin;
};

struct DatosCaptura
{
    std::string etiqueta;
    std::string dispositivo;
    std::string guid;
    std::string inicio;                  // ISO local de inicio de captura
    std::string fin;                    // ISO local de fin de captura
    std::string motivo_parada;
    uint64_t bytes_escritos = 0;
    uint64_t dv_corruptos = 0;
    uint64_t dv_modo_incorrecto = 0;
    uint64_t hdv_cc_errores = 0;
    uint64_t hdv_paquetes_perdidos = 0;   // reservado
    std::string version_dvgrab;           // Linux: salida de dvgrab -v
    uint64_t dvgrab_perdidos = 0;         // Linux: advertencia 'dropped frames' de dvgrab
    uint64_t dvgrab_danados = 0;          // Linux: advertencia 'damaged frames' de dvgrab
    uint64_t libre_antes = 0;
    uint64_t libre_despues = 0;
    bool tiene_libre_antes = false;
    bool tiene_libre_despues = false;
    bool es_redivision = false;
};

struct OpcionesDivision
{
    double tolerancia_fecha_s = 2.0;
    int tolerancia_tc_frames = 2;
    bool prefijar_pat_pmt = true;
};

struct ResultadoDivision
{
    bool ok = false;
    std::string error;
    std::string resumen;
    DatosMaestro maestro;
    DatosCaptura captura;
    std::vector<Escena> escenas;
    std::vector<std::string> avisos;
    std::string ruta_manifiesto;
    std::string ruta_informe_txt;
    std::string ruta_informe_json;
    std::string ruta_sha256sums;
};

// Lee un maestro (DV o HDV), detecta escenas por metadatos, escribe las escenas
// en <carpeta_cinta>/escenas sin recodificar, y genera manifiesto e informes.
// El maestro no se modifica.
bool procesar_maestro(const std::string &ruta_maestro, Formato formato,
                       const std::string &carpeta_cinta,
                       const OpcionesDivision &opciones, DatosCaptura captura,
                       ResultadoDivision *resultado);

std::string causaCorteHumana(const std::string &slug);

// Diagnóstico legible de un maestro (lo usa 'sonda analizar'). No modifica el archivo.
bool analizar_maestro(const std::string &ruta, Formato formato, std::string *texto, std::string *error);

// Persistencia de los datos de captura (errores, motivo, espacio libre) para
// que «Volver a dividir» pueda regenerar el informe sin recapturar.
bool escribirCapturaTxt(const std::string &carpeta_cinta, const DatosCaptura &captura,
                         const DatosMaestro &maestro, std::string *error);
bool leerCapturaTxt(const std::string &carpeta_cinta, DatosCaptura *captura,
                     DatosMaestro *maestro);

} // namespace tp

#endif
