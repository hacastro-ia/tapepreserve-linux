//
//  comun.h — tipos y utilidades compartidas del núcleo de TapePreserve
//
#ifndef TP_COMUN_H
#define TP_COMUN_H

#include <cstdint>
#include <string>
#include <vector>

#include "dvmeta.h"

namespace tp {

enum Formato
{
    FORMATO_AUTO = 0,
    FORMATO_DV   = 1,
    FORMATO_HDV  = 2
};

const char *nombreFormato(Formato f);          // "Automático", "DV/Digital8", "HDV"
const char *extensionFormato(Formato f);       // "", ".dv", ".m2t"
Formato formatoPorExtension(const std::string &ruta);

std::string fechaIsoLocal();                  // "AAAA-MM-DD HH:MM:SS"
std::string fechaCompactaLocal();             // "AAAAMMDD-HHMMSS"
std::string sanitizarEtiqueta(const std::string &etiqueta);
std::string humanSize(unsigned long long bytes);
std::string duracionHMS(double segundos);
std::string dirnameDe(const std::string &ruta);
std::string basenameDe(const std::string &ruta);
bool existeArchivo(const std::string &ruta);
bool existeDirectorio(const std::string &ruta);
uint64_t tamanoArchivo(const std::string &ruta);
bool libreEnRuta(const std::string &ruta, unsigned long long *libre, std::string *tipoFs = nullptr);
bool crearDirectorios(const std::string &ruta, std::string *error);
bool escribirArchivoTexto(const std::string &ruta, const std::string &contenido, std::string *error);
bool leerArchivoTexto(const std::string &ruta, std::string *contenido);
std::string ahoraMonoTexto();                 // solo para registros

// Metadatos DV/HDV
std::string metaFecha(const tapecap::TapeMeta &m);       // "AAAA-MM-DD HH:MM:SS" o ""
std::string metaTimecode(const tapecap::TapeMeta &m);    // "HH:MM:SS:FF" o ""
bool metaTieneAlgo(const tapecap::TapeMeta &m);
long long metaSegundos(const tapecap::TapeMeta &m);
long long metaTcFrames(const tapecap::TapeMeta &m, int fpsNominal);
bool mismaMeta(const tapecap::TapeMeta &a, const tapecap::TapeMeta &b);
bool cortarPorMeta(const tapecap::TapeMeta &anterior, const tapecap::TapeMeta &actual,
                    double toleranciaFechaSeg, int toleranciaTcFrames, int fpsNominal,
                    long long fotogramasEsperados, double segundosEsperados,
                    std::string *causa);

std::string escaparJson(const std::string &s);
std::string escaparTxt(const std::string &s);

} // namespace tp

#endif
