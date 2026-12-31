//
//  sha256.h — SHA-256 propio y portátil (sin CommonCrypto)
//
#ifndef TP_SHA256_H
#define TP_SHA256_H

#include <cstddef>
#include <cstdint>
#include <string>

namespace tp {

class Sha256
{
public:
    Sha256();
    void add(const void *datos, size_t n);
    std::string hex();   // finaliza; llamar una sola vez

private:
    uint32_t h_[8];
    uint64_t total_;
    uint8_t buf_[64];
    size_t buflen_;
    void bloque(const uint8_t *p);
};

// SHA-256 de un archivo completo. Devuelve false si no se puede abrir/leer.
bool sha256Archivo(const std::string &ruta, std::string *hex, uint64_t *bytes = nullptr);

} // namespace tp

#endif
