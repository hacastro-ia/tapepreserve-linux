//
//  informe.h — manifiesto JSON, informe de texto y SHA-256
//
#ifndef TP_INFORME_H
#define TP_INFORME_H

#include <cstdint>
#include <string>

#include "nucleo/divisor.h"
#include "nucleo/sha256.h"

namespace tp {

std::string generarManifiestoJson(const ResultadoDivision &res, const OpcionesDivision &op);
std::string generarInformeTxt(const ResultadoDivision &res, const OpcionesDivision &op);

} // namespace tp

#endif
