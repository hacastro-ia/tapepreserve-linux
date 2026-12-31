//
//  informe.cpp — manifiesto JSON, informe de texto y SHA-256
//
#include "nucleo/informe.h"

#include <cerrno>
#include <cstdio>
#include <cstring>

namespace tp {
namespace {

static std::string numero(uint64_t v) { return std::to_string(v); }

static std::string decimal(double v, int dec = 3)
{
    char b[64];
    snprintf(b, sizeof(b), "%.*f", dec, v);
    // El separador decimal de snprintf depende del locale (en español es ',').
    // El JSON debe usar siempre '.', así que se normaliza aquí.
    for (char *p = b; *p; ++p)
        if (*p == ',') *p = '.';
    return b;
}

static std::string siNo(bool v) { return v ? "sí" : "no"; }

static const char *formatoSlug(Formato f)
{
    return f == FORMATO_DV ? "dv" : (f == FORMATO_HDV ? "hdv" : "auto");
}

static std::string ajustar(const std::string &s, size_t ancho)
{
    if (s.size() >= ancho) return s.substr(0, ancho);
    return s + std::string(ancho - s.size(), ' ');
}

static std::string prefijoDescripcion(const Escena &e)
{
    if (e.prefijo_bytes == 0) return "no";
    std::string s = std::to_string(e.prefijo_bytes) + " bytes (";
    if (e.prefijo_pat_offset > 0) s += "PAT@" + std::to_string(e.prefijo_pat_offset);
    if (e.prefijo_pmt_offset > 0)
    {
        if (e.prefijo_pat_offset > 0) s += ", ";
        s += "PMT@" + std::to_string(e.prefijo_pmt_offset);
    }
    s += ")";
    return s;
}

} // namespace

std::string generarManifiestoJson(const ResultadoDivision &res, const OpcionesDivision &op)
{
    const DatosMaestro &m = res.maestro;
    const DatosCaptura &c = res.captura;
    std::string j;
    j += "{\n";
    j += "  \"version\": 1,\n";
    j += "  \"generado\": \"" + escaparJson(fechaIsoLocal()) + "\",\n";
    j += "  \"sha256sums\": \"" + escaparJson(res.ruta_sha256sums) + "\",\n";
    j += "  \"etiqueta\": \"" + escaparJson(c.etiqueta) + "\",\n";
    j += "  \"formato\": \"" + std::string(formatoSlug(m.formato)) + "\",\n";
    j += "  \"opciones\": {\n";
    j += "    \"tolerancia_fecha_s\": " + decimal(op.tolerancia_fecha_s) + ",\n";
    j += "    \"tolerancia_tc_frames\": " + std::to_string(op.tolerancia_tc_frames) + ",\n";
    j += "    \"prefijar_pat_pmt\": " + std::string(op.prefijar_pat_pmt ? "true" : "false") + "\n";
    j += "  },\n";

    j += "  \"maestro\": {\n";
    j += "    \"ruta\": \"" + escaparJson(m.ruta) + "\",\n";
    j += "    \"archivo\": \"" + escaparJson(m.archivo) + "\",\n";
    j += "    \"formato\": \"" + escaparJson(nombreFormato(m.formato)) + "\",\n";
    j += "    \"extension\": \"" + std::string(extensionFormato(m.formato)) + "\",\n";
    j += "    \"bytes\": " + numero(m.bytes) + ",\n";
    j += "    \"sha256\": \"" + escaparJson(m.sha256) + "\",\n";
    j += "    \"duracion_s\": " + decimal(m.duracion_s) + ",\n";
    j += "    \"duracion_estimada\": " + std::string(m.duracion_estimada ? "true" : "false") + ",\n";
    j += "    \"fotogramas_dv\": " + numero(m.fotogramas) + ",\n";
    j += "    \"gops\": " + numero(m.gops) + ",\n";
    j += "    \"cuadros_hdv\": " + numero(m.cuadros) + ",\n";
    j += "    \"fps\": " + decimal(m.fps) + ",\n";
    j += "    \"ancho\": " + std::to_string(m.ancho) + ",\n";
    j += "    \"alto\": " + std::to_string(m.alto) + ",\n";
    j += "    \"frame_size_dv\": " + numero(m.frame_size_dv) + ",\n";
    j += "    \"fecha_inicio\": \"" + escaparJson(m.fecha_inicio) + "\",\n";
    j += "    \"fecha_fin\": \"" + escaparJson(m.fecha_fin) + "\",\n";
    j += "    \"timecode_inicio\": \"" + escaparJson(m.timecode_inicio) + "\",\n";
    j += "    \"timecode_fin\": \"" + escaparJson(m.timecode_fin) + "\",\n";
    j += "    \"hdv\": {\n";
    j += "      \"have_streams\": " + std::string(m.hdv_have_streams ? "true" : "false") + ",\n";
    j += "      \"have_video\": " + std::string(m.hdv_have_video ? "true" : "false") + ",\n";
    j += "      \"have_audio\": " + std::string(m.hdv_have_audio ? "true" : "false") + ",\n";
    j += "      \"have_aux\": " + std::string(m.hdv_have_aux ? "true" : "false") + ",\n";
    j += "      \"audio_stream_type\": " + std::to_string(m.hdv_audio_type) + ",\n";
    j += "      \"cc_errors\": " + numero(m.hdv_cc_errors) + ",\n";
    j += "      \"ts_paquetes\": " + numero(m.ts_paquetes) + ",\n";
    j += "      \"ts_sync_errors\": " + numero(m.ts_sync_errors) + ",\n";
    j += "      \"bytes_sobrantes\": " + numero(m.bytes_sobrantes) + "\n";
    j += "    }\n";
    j += "  },\n";

    j += "  \"captura\": {\n";
    j += "    \"etiqueta\": \"" + escaparJson(c.etiqueta) + "\",\n";
    j += "    \"dispositivo\": \"" + escaparJson(c.dispositivo) + "\",\n";
    j += "    \"guid\": \"" + escaparJson(c.guid) + "\",\n";
    j += "    \"inicio\": \"" + escaparJson(c.inicio) + "\",\n";
    j += "    \"fin\": \"" + escaparJson(c.fin) + "\",\n";
    j += "    \"motivo_parada\": \"" + escaparJson(c.motivo_parada) + "\",\n";
    j += "    \"bytes_escritos\": " + numero(c.bytes_escritos) + ",\n";
    j += "    \"dv_corruptos\": " + numero(c.dv_corruptos) + ",\n";
    j += "    \"dv_modo_incorrecto\": " + numero(c.dv_modo_incorrecto) + ",\n";
    j += "    \"hdv_cc_errores\": " + numero(c.hdv_cc_errores) + ",\n";
    j += "    \"hdv_paquetes_perdidos\": " + numero(c.hdv_paquetes_perdidos) + ",\n";
    j += "    \"version_dvgrab\": \"" + escaparJson(c.version_dvgrab) + "\",\n";
    j += "    \"dvgrab_perdidos\": " + numero(c.dvgrab_perdidos) + ",\n";
    j += "    \"dvgrab_danados\": " + numero(c.dvgrab_danados) + ",\n";
    j += "    \"libre_antes\": " + numero(c.libre_antes) + ",\n";
    j += "    \"tiene_libre_antes\": " + std::string(c.tiene_libre_antes ? "true" : "false") + ",\n";
    j += "    \"libre_despues\": " + numero(c.libre_despues) + ",\n";
    j += "    \"tiene_libre_despues\": " + std::string(c.tiene_libre_despues ? "true" : "false") + ",\n";
    j += "    \"es_redivision\": " + std::string(c.es_redivision ? "true" : "false") + "\n";
    j += "  },\n";

    j += "  \"escenas\": [\n";
    for (size_t i = 0; i < res.escenas.size(); i++)
    {
        const Escena &e = res.escenas[i];
        j += "    {\n";
        j += "      \"numero\": " + std::to_string(e.numero) + ",\n";
        j += "      \"archivo\": \"" + escaparJson(e.archivo) + "\",\n";
        j += "      \"ruta\": \"" + escaparJson(e.ruta) + "\",\n";
        j += "      \"offset_maestro\": " + numero(e.offset_maestro) + ",\n";
        j += "      \"bytes\": " + numero(e.bytes) + ",\n";
        j += "      \"bytes_archivo\": " + numero(e.bytes + e.prefijo_bytes) + ",\n";
        j += "      \"prefijo_pat_offset\": " + numero(e.prefijo_pat_offset) + ",\n";
        j += "      \"prefijo_pmt_offset\": " + numero(e.prefijo_pmt_offset) + ",\n";
        j += "      \"prefijo_bytes\": " + numero(e.prefijo_bytes) + ",\n";
        j += "      \"causa_corte\": \"" + escaparJson(e.causa_corte) + "\",\n";
        j += "      \"fecha_hora_grabacion\": \"" + escaparJson(e.fecha_hora_grabacion) + "\",\n";
        j += "      \"timecode_inicio\": \"" + escaparJson(e.timecode_inicio) + "\",\n";
        j += "      \"timecode_fin\": \"" + escaparJson(e.timecode_fin) + "\",\n";
        j += "      \"duracion_s\": " + decimal(e.duracion_s) + ",\n";
        j += "      \"duracion_estimada\": " + std::string(e.duracion_estimada ? "true" : "false") + ",\n";
        j += "      \"fotogramas\": " + numero(e.fotogramas) + ",\n";
        j += "      \"gops\": " + numero(e.gops) + ",\n";
        j += "      \"sha256\": \"" + escaparJson(e.sha256) + "\"\n";
        j += (i + 1 < res.escenas.size()) ? "    },\n" : "    }\n";
    }
    j += "  ],\n";

    j += "  \"avisos\": [\n";
    for (size_t i = 0; i < res.avisos.size(); i++)
    {
        j += "    \"" + escaparJson(res.avisos[i]) + "\"";
        j += (i + 1 < res.avisos.size()) ? ",\n" : "\n";
    }
    j += "  ]\n";
    j += "}\n";
    return j;
}

std::string generarInformeTxt(const ResultadoDivision &res, const OpcionesDivision &op)
{
    const DatosMaestro &m = res.maestro;
    const DatosCaptura &c = res.captura;
    std::string t;
    t += "======================================================================\n";
    t += "INFORME DE CINTA — TapePreserve\n";
    t += "======================================================================\n";
    t += "Generado:            " + fechaIsoLocal() + "\n";
    t += "Etiqueta:            " + c.etiqueta + "\n";
    t += "Formato del maestro: " + std::string(nombreFormato(m.formato)) + " (" + extensionFormato(m.formato) + ")\n";
    if (c.es_redivision) t += "Tipo de trabajo:     redivisión del maestro (sin recaptura)\n";
    t += "\n";

    t += "----------------------------------------------------------------------\n";
    t += "MAESTRO (copia completa de la cinta)\n";
    t += "----------------------------------------------------------------------\n";
    t += "Archivo:             " + m.ruta + "\n";
    t += "Tamaño:              " + numero(m.bytes) + " bytes (" + humanSize(m.bytes) + ")\n";
    t += "SHA-256:             " + m.sha256 + "\n";
    if (!res.ruta_sha256sums.empty())
        t += "SHA256SUMS.txt:      " + res.ruta_sha256sums + "\n";
    t += "Duración:            " + duracionHMS(m.duracion_s) + " (" + decimal(m.duracion_s) + " s)\n";
    if (m.formato == FORMATO_DV)
    {
        t += "Fotogramas DV:       " + numero(m.fotogramas) + "\n";
        t += "Tamaño de fotograma: " + numero(m.frame_size_dv) + " bytes\n";
    }
    else
    {
        t += "Cuadros codificados: " + numero(m.cuadros) + "\n";
        t += "GOPs:                 " + numero(m.gops) + "\n";
    }
    t += "Resolución / fps:   " + std::to_string(m.ancho) + "x" + std::to_string(m.alto) +
         " @ " + decimal(m.fps) + " fps\n";
    t += "Fecha/hora inicio:   " + (m.tiene_fecha_inicio ? m.fecha_inicio : "(no disponible)") + "\n";
    t += "Fecha/hora fin:      " + (m.tiene_fecha_fin ? m.fecha_fin : "(no disponible)") + "\n";
    t += "Timecode inicio:     " + (m.tiene_tc_inicio ? m.timecode_inicio : "(no disponible)") + "\n";
    t += "Timecode fin:        " + (m.tiene_tc_fin ? m.timecode_fin : "(no disponible)") + "\n";
    if (m.formato == FORMATO_HDV)
    {
        t += "Flujos HDV:          video=" + siNo(m.hdv_have_video) +
             "  audio=" + siNo(m.hdv_have_audio) +
             "  AUX timecode=" + siNo(m.hdv_have_aux) + "\n";
        t += "Paquetes TS:         " + numero(m.ts_paquetes) +
             "   errores de sincronismo=" + numero(m.ts_sync_errors) +
             "   bytes sobrantes=" + numero(m.bytes_sobrantes) + "\n";
    }
    t += "\n";

    t += "----------------------------------------------------------------------\n";
    t += "CAPTURA\n";
    t += "----------------------------------------------------------------------\n";
    t += "Dispositivo:         " + (c.dispositivo.empty() ? "(no registrado)" : c.dispositivo) + "\n";
    if (!c.guid.empty()) t += "GUID:                  " + c.guid + "\n";
    if (!c.version_dvgrab.empty()) t += "dvgrab:                " + c.version_dvgrab + "\n";
    t += "Inicio:               " + (c.inicio.empty() ? "(no registrado)" : c.inicio) + "\n";
    t += "Fin:                  " + (c.fin.empty() ? "(no registrado)" : c.fin) + "\n";
    t += "Motivo de parada:    " + (c.motivo_parada.empty() ? "(no registrado)" : c.motivo_parada) + "\n";
    t += "Bytes escritos:      " + numero(c.bytes_escritos) + "\n";
    t += "Espacio libre antes:  " + (c.tiene_libre_antes ? humanSize(c.libre_antes) : "(no registrado)") + "\n";
    t += "Espacio libre después: " + (c.tiene_libre_despues ? humanSize(c.libre_despues) : std::string("(no registrado)")) + "\n";
    t += "\n";
    t += "Errores / cuadros perdidos:\n";
    if (m.formato == FORMATO_DV)
    {
        t += "  DV corruptos o descartados:   " + numero(c.dv_corruptos) + "\n";
        t += "  DV con modo incorrecto:       " + numero(c.dv_modo_incorrecto) + "\n";
    }
    else
    {
        t += "  HDV errores de continuidad (CC): " + numero(m.hdv_cc_errors) + "\n";
        t += "  HDV errores de sincronismo TS:   " + numero(m.ts_sync_errors) + "\n";
    }
    t += "  dvgrab cuadros perdidos:        " + numero(c.dvgrab_perdidos) + "\n";
    t += "  dvgrab cuadros dañados:         " + numero(c.dvgrab_danados) + "\n";
    t += "\n";

    t += "----------------------------------------------------------------------\n";
    t += "ESCENAS (" + std::to_string(res.escenas.size()) + ")\n";
    t += "----------------------------------------------------------------------\n";
    for (size_t i = 0; i < res.escenas.size(); i++)
    {
        const Escena &e = res.escenas[i];
        t += "#" + std::to_string(e.numero) + "  " + e.archivo + "\n";
        t += "    Fecha/hora grabación: " + (e.fecha_hora_grabacion.empty() ? "(no disponible)" : e.fecha_hora_grabacion) + "\n";
        t += "    Timecode inicio/fin:  " + (e.timecode_inicio.empty() ? "--:--:--:--" : e.timecode_inicio) +
             " / " + (e.timecode_fin.empty() ? "--:--:--:--" : e.timecode_fin) + "\n";
        t += "    Duración:              " + decimal(e.duracion_s) + " s (" + duracionHMS(e.duracion_s) + ")" +
             (e.duracion_estimada ? "  [estimada]" : "") + "\n";
        if (m.formato == FORMATO_DV)
            t += "    Fotogramas:           " + numero(e.fotogramas) + "\n";
        else
            t += "    GOPs (aprox.):        " + numero(e.gops) + "\n";
        t += "    Tamaño:               " + numero(e.bytes + e.prefijo_bytes) + " bytes (" +
             humanSize(e.bytes + e.prefijo_bytes) + ")\n";
        if (e.prefijo_bytes > 0)
            t += "    Bytes del rango en maestro: " + numero(e.bytes) + "\n";
        t += "    Causa del corte:     " + causaCorteHumana(e.causa_corte) + "\n";
        t += "    Rango en el maestro: offset=" + numero(e.offset_maestro) + "  bytes=" + numero(e.bytes) + "\n";
        if (m.formato == FORMATO_HDV)
            t += "    Prefijo PAT/PMT:     " + prefijoDescripcion(e) + "\n";
        t += "    SHA-256:             " + e.sha256 + "\n";
        t += "    Ruta:                  " + e.ruta + "\n\n";
    }

    t += "----------------------------------------------------------------------\n";
    t += "PARÁMETROS DE DIVISIÓN\n";
    t += "----------------------------------------------------------------------\n";
    t += "  Tolerancia de fecha/hora: " + decimal(op.tolerancia_fecha_s, 1) + " s\n";
    t += "  Tolerancia de timecode:   " + std::to_string(op.tolerancia_tc_frames) + " fotograma(s)\n";
    t += "  Prefijar PAT/PMT en HDV:  " + siNo(op.prefijar_pat_pmt) + "\n";
    t += "\n";

    if (!res.avisos.empty())
    {
        t += "----------------------------------------------------------------------\n";
        t += "AVISOS\n";
        t += "----------------------------------------------------------------------\n";
        for (size_t i = 0; i < res.avisos.size(); i++)
            t += "  - " + res.avisos[i] + "\n";
        t += "\n";
    }

    t += "----------------------------------------------------------------------\n";
    t += "NOTAS\n";
    t += "----------------------------------------------------------------------\n";
    t += "  - El maestro es la copia completa de la cinta y no se modifica al dividir.\n";
    t += "  - Cada escena es una copia literal de un rango de bytes del maestro, sin\n";
    t += "    recodificar ni recomprimir.\n";
    t += "  - En DV/Digital8 el corte cae en un límite de fotograma DV.\n";
    t += "  - En HDV el corte cae en un inicio de GOP (inicio de PES de vídeo con\n";
    t += "    sequence_header o GOP header). Los paquetes PAT/PMT que se anteponen\n";
    t += "    son copias literales de paquetes del propio maestro, sin modificar.\n";
    t += "  - Para volver a dividir la cinta no hace falta recapturar: se lee el maestro.\n";
    t += "  - SHA256SUMS.txt contiene las sumas del maestro y de todas las escenas:\n";
    t += "    cd <carpeta> && sha256sum -c SHA256SUMS.txt\n";
    t += "  - Este informe se puede regenerar; el maestro y su SHA-256 son la referencia.\n";
    return t;
}

} // namespace tp
