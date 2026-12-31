// Prueba del núcleo de división con flujos DV y HDV sintéticos.
#include "nucleo/divisor.h"
#include "nucleo/informe.h"
#include "nucleo/dvgrab_util.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static int fallos = 0;
static void check(bool cond, const std::string &msg)
{
    printf("%s: %s\n", cond ? "OK" : "FALLO", msg.c_str());
    if (!cond) fallos++;
}

static int bcd(int v) { return ((v / 10) << 4) | (v % 10); }

// Escritura de bits MSB-first compatible con GETBITS de dvgrab (SonyA1).
static void ponerBits(std::vector<unsigned char> &p, int offset, int bits, unsigned value)
{
    for (int k = 0; k < bits; k++)
    {
        if (((value >> (bits - 1 - k)) & 1u) == 0) continue;
        const int pos = offset + k;
        p[(size_t)(pos / 8)] |= (unsigned char)(0x80u >> (pos % 8));
    }
}

// Payload AUX real (121 bytes, con cabecera PES 00 00 01 BF 00 73) extraído de
// un maestro real de Sony HVR-Z1J (06:22:41 / TC 00:06:25:18 / sceneStart F).
static const unsigned char kAuxRealSonyHvrZ1j[121] = {
    0x00, 0x00, 0x01, 0xbf, 0x00, 0x73, 0x44, 0x39, 0x58, 0xc4, 0x01, 0x03, 0x03, 0x58, 0x5b, 0x01,
    0xd4, 0x9e, 0x12, 0x02, 0x00, 0x44, 0x16, 0xa0, 0x05, 0x38, 0x04, 0x34, 0x24, 0xf4, 0x00, 0xc0,
    0x01, 0x46, 0x04, 0x7b, 0x07, 0x98, 0xa5, 0x86, 0xc0, 0xff, 0xc1, 0xe1, 0x06, 0xff, 0xc1, 0xa2,
    0xc6, 0x30, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0x01, 0x00, 0x00, 0x00, 0x00, 0x4a, 0x0f, 0x70, 0xdc, 0x01, 0x1f, 0xff, 0x71, 0xff, 0x7f,
    0xff, 0xff, 0x7f, 0xff, 0xff, 0x1e, 0x80, 0x4b, 0x0f, 0x70, 0xdc, 0x01, 0x1f, 0xff, 0x71, 0xff,
    0x7f, 0xff, 0xff, 0x7f, 0xff, 0xff, 0x1e, 0x80, 0x49, 0x0f, 0x70, 0xdc, 0x01, 0x1f, 0xff, 0x71,
    0xff, 0x7f, 0xff, 0xff, 0x7f, 0xff, 0xff, 0x1e, 0x80
};

// Payload AUX real 0,2 s después: 2006-01-01 06:23:58 / TC 00:06:27:24 /
// sceneStart T (cambio de grabación con el timecode aún continuo).
static const unsigned char kAuxRealSonyHvrZ1jEscena[121] = {
    0x00, 0x00, 0x01, 0xbf, 0x00, 0x73, 0x44, 0x39, 0xec, 0xc6, 0x01, 0x03, 0x01, 0x83, 0x5b, 0x06,
    0x0a, 0xa5, 0x15, 0x02, 0x00, 0x44, 0x16, 0xa0, 0x05, 0x38, 0x04, 0x34, 0x24, 0xf4, 0x00, 0xc0,
    0x01, 0x46, 0x04, 0x7b, 0x07, 0xa4, 0xa7, 0x86, 0xc0, 0xff, 0xc1, 0xe1, 0x06, 0xff, 0xd8, 0xa3,
    0xc6, 0x10, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0x01, 0x00, 0x00, 0x00, 0x00, 0x4a, 0x0f, 0x70, 0xd8, 0x01, 0x1f, 0xff, 0x71, 0xff, 0x7f,
    0xff, 0xff, 0x7f, 0xff, 0xff, 0x06, 0x81, 0x4b, 0x0f, 0x70, 0xd8, 0x01, 0x1f, 0xff, 0x71, 0xff,
    0x7f, 0xff, 0xff, 0x7f, 0xff, 0xff, 0x06, 0x81, 0x49, 0x0f, 0x70, 0xd8, 0x01, 0x1f, 0xff, 0x71,
    0xff, 0x7f, 0xff, 0xff, 0x7f, 0xff, 0xff, 0x06, 0x81
};

static void ponerMetaDv(std::vector<unsigned char> &f, int y, int mo, int d, int h, int mi, int s,
                         int tch, int tcm, int tcs, int tcf)
{
    // secuencia 0
    size_t b1 = 1 * 80;
    size_t p = b1 + 6;
    f[p] = 0x13; f[p + 1] = (unsigned char)bcd(tcf); f[p + 2] = (unsigned char)bcd(tcs);
    f[p + 3] = (unsigned char)bcd(tcm); f[p + 4] = (unsigned char)bcd(tch);
    size_t b3 = 3 * 80;
    size_t q = b3 + 3;
    f[q] = 0x62; f[q + 2] = (unsigned char)bcd(d); f[q + 3] = (unsigned char)bcd(mo);
    f[q + 4] = (unsigned char)bcd(y % 100);
    size_t r = b3 + 8;
    f[r] = 0x63; f[r + 2] = (unsigned char)bcd(s); f[r + 3] = (unsigned char)bcd(mi);
    f[r + 4] = (unsigned char)bcd(h);
}

static std::vector<unsigned char> frameDv(bool pal, int y, int mo, int d, int h, int mi, int s,
                                          int tch, int tcm, int tcs, int tcf)
{
    std::vector<unsigned char> f(pal ? 144000 : 120000, 0);
    f[0] = 0x1f; f[1] = 0x07; f[2] = 0x00; f[3] = pal ? 0x80 : 0x00;
    ponerMetaDv(f, y, mo, d, h, mi, s, tch, tcm, tcs, tcf);
    return f;
}

static bool escribirTodo(const std::string &ruta, const std::vector<unsigned char> &datos)
{
    FILE *f = fopen(ruta.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(datos.data(), 1, datos.size(), f) == datos.size();
    fclose(f);
    return ok;
}

static std::vector<unsigned char> leerTodo(const std::string &ruta)
{
    std::vector<unsigned char> d;
    FILE *f = fopen(ruta.c_str(), "rb");
    if (!f) return d;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    d.resize((size_t)n);
    if (n > 0 && fread(d.data(), 1, (size_t)n, f) != (size_t)n) d.clear();
    fclose(f);
    return d;
}

// --- Generador HDV TS ---
struct GenTs
{
    std::vector<unsigned char> datos;
    int ccPat = 0, ccPmt = 0, ccVideo = 0, ccAux = 0;

    static void cabecera(unsigned char *p, int pid, bool pusi, int cc)
    {
        p[0] = 0x47;
        p[1] = (unsigned char)((pusi ? 0x40 : 0x00) | ((pid >> 8) & 0x1f));
        p[2] = (unsigned char)(pid & 0xff);
        p[3] = (unsigned char)(0x10 | (cc & 0x0f));
    }
    void agregar(const std::vector<unsigned char> &payload, int pid, bool pusi, int *cc)
    {
        std::vector<unsigned char> pkt(188, 0xff);
        cabecera(pkt.data(), pid, pusi, *cc);
        (*cc) = (*cc + 1) & 0x0f;
        size_t n = payload.size() > 184 ? 184 : payload.size();
        memcpy(pkt.data() + 4, payload.data(), n);
        datos.insert(datos.end(), pkt.begin(), pkt.end());
    }
    void pat()
    {
        std::vector<unsigned char> p;
        p.push_back(0x00); // pointer
        unsigned char sec[] = { 0x00, 0xB0, 0x0D, 0x00, 0x01, 0xC1, 0x00, 0x00,
                                 0x00, 0x01, 0xE1, 0x00, 0x00, 0x00, 0x00, 0x00 };
        p.insert(p.end(), sec, sec + sizeof(sec));
        agregar(p, 0, true, &ccPat);
    }
    void pmt()
    {
        std::vector<unsigned char> p;
        p.push_back(0x00);
        unsigned char sec[] = { 0x02, 0xB0, 0x1C, 0x00, 0x01, 0xC1, 0x00, 0x00,
                                 0xE1, 0x01, 0xF0, 0x00,
                                 0x02, 0xE1, 0x01, 0xF0, 0x00,
                                 0x03, 0xE1, 0x02, 0xF0, 0x00,
                                 0xA1, 0xE1, 0x03, 0xF0, 0x00,
                                 0x00, 0x00, 0x00, 0x00 };
        p.insert(p.end(), sec, sec + sizeof(sec));
        agregar(p, 0x100, true, &ccPmt);
    }
    void videoGop()
    {
        std::vector<unsigned char> p;
        // PES
        p.push_back(0x00); p.push_back(0x00); p.push_back(0x01); p.push_back(0xE0);
        p.push_back(0x00); p.push_back(0x00);
        p.push_back(0x80); p.push_back(0x00); p.push_back(0x00);
        // sequence header: 1440x1080, frc=3 (25), bitrate 25 Mbps (62500)
        unsigned char seq[] = { 0x00, 0x00, 0x01, 0xB3, 0x5A, 0x04, 0x38, 0x03, 0x3D, 0x09, 0x00 };
        p.insert(p.end(), seq, seq + sizeof(seq));
        // GOP header
        unsigned char gop[] = { 0x00, 0x00, 0x01, 0xB8, 0x00, 0x08, 0x00, 0x00 };
        p.insert(p.end(), gop, gop + sizeof(gop));
        // 2 picture headers
        for (int k = 0; k < 2; k++)
        {
            unsigned char pic[] = { 0x00, 0x00, 0x01, 0x00, 0x00, 0x0F };
            p.insert(p.end(), pic, pic + sizeof(pic));
            // relleno de datos del cuadro
            for (int z = 0; z < 100; z++) p.push_back((unsigned char)(0x10 + k + z));
        }
        agregar(p, 0x101, true, &ccVideo);
    }
    // Payload AUX con el formato real de dvgrab 3.5 (SonyA1): cabecera PES
    // 00 00 01 BF 00 73 + campos BCD a posiciones fijas de bits.
    void aux(int y, int mo, int d, int h, int mi, int s, int tch, int tcm, int tcs, int tcf, bool marcarInicio = false)
    {
        std::vector<unsigned char> payload(121, 0);
        payload[0] = 0x00; payload[1] = 0x00; payload[2] = 0x01; payload[3] = 0xbf;
        payload[4] = 0x00; payload[5] = 0x73;
        ponerBits(payload, 298, 6, (unsigned)bcd(tcf));
        ponerBits(payload, 305, 7, (unsigned)bcd(tcs));
        ponerBits(payload, 313, 7, (unsigned)bcd(tcm));
        ponerBits(payload, 322, 6, (unsigned)bcd(tch));
        ponerBits(payload, 338, 6, (unsigned)bcd(d));
        ponerBits(payload, 347, 5, (unsigned)bcd(mo));
        ponerBits(payload, 352, 8, (unsigned)bcd(y % 100));
        ponerBits(payload, 369, 7, (unsigned)bcd(s));
        ponerBits(payload, 377, 7, (unsigned)bcd(mi));
        ponerBits(payload, 386, 6, (unsigned)bcd(h));
        ponerBits(payload, 394, 1, marcarInicio ? 0u : 1u);   // 0 = inicio de escena
        agregar(payload, 0x103, true, &ccAux);
    }

    void auxRaw(const std::vector<unsigned char> &payload)
    {
        agregar(payload, 0x103, true, &ccAux);
    }
};

static void probarDv(const std::string &base)
{
    printf("\n=== PRUEBA DV (NTSC, 225 fotogramas, 3 escenas) ===\n");
    std::string carpeta = base + "/dv";
    tp::crearDirectorios(carpeta + "/maestro", nullptr);
    std::string maestro = carpeta + "/maestro/MAESTRO_prueba.dv";
    FILE *f = fopen(maestro.c_str(), "wb");
    for (int i = 0; i < 225; i++)
    {
        int escena = (i < 75) ? 0 : (i < 150 ? 1 : 2);
        int local = (escena == 0) ? i : (i - 75 * escena);
        int y = 2005, mo = 7, d = 14;
        int h, mi, s;
        if (escena == 0) { int t = 18 * 3600 + 32 * 60 + 5 + i / 30; h = t / 3600; mi = (t / 60) % 60; s = t % 60; }
        else if (escena == 1) { int t = 18 * 3600 + 45 * 60 + 10 + local / 30; h = t / 3600; mi = (t / 60) % 60; s = t % 60; }
        else { int t = 18 * 3600 + 45 * 60 + 12 + local / 30; h = t / 3600; mi = (t / 60) % 60; s = t % 60; }
        int tc = local; // reinicia en cada escena
        std::vector<unsigned char> fr = frameDv(false, y, mo, d, h, mi, s, 0, 0, tc / 30, tc % 30);
        if (fwrite(fr.data(), 1, fr.size(), f) != fr.size()) { printf("FALLO: escritura del DV sintético\n"); fallos++; }
    }
    fclose(f);

    tp::DatosCaptura cap;
    cap.etiqueta = "PruebaDV";
    cap.dispositivo = "Sintética";
    cap.inicio = "2026-12-31 10:00:00";
    cap.fin = "2026-12-31 10:05:00";
    cap.motivo_parada = "prueba";
    cap.es_redivision = false;

    tp::OpcionesDivision op;
    tp::ResultadoDivision res;
    bool ok = tp::procesar_maestro(maestro, tp::FORMATO_DV, carpeta, op, cap, &res);
    check(ok, "procesar_maestro DV devuelve true" + (ok ? std::string() : (": " + res.error)));
    if (!ok) return;
    check(res.maestro.fotogramas == 225, "225 fotogramas: " + std::to_string(res.maestro.fotogramas));
    check(res.escenas.size() == 3, "3 escenas: " + std::to_string(res.escenas.size()));
    if (res.escenas.size() == 3)
    {
        check(res.escenas[0].archivo == "PruebaDV_escena-001_2005-07-14_18-32-05.dv", "escena 1 nombre: " + res.escenas[0].archivo);
        check(res.escenas[1].archivo == "PruebaDV_escena-002_2005-07-14_18-45-10.dv", "escena 2 nombre: " + res.escenas[1].archivo);
        check(res.escenas[2].archivo == "PruebaDV_escena-003_2005-07-14_18-45-12.dv", "escena 3 nombre: " + res.escenas[2].archivo);
        check(res.escenas[0].bytes == 75ULL * 120000ULL, "escena 1 tamaño");
        check(res.escenas[1].bytes == 75ULL * 120000ULL, "escena 2 tamaño");
        check(res.escenas[2].bytes == 75ULL * 120000ULL, "escena 3 tamaño");
        check(res.escenas[1].causa_corte == "cambio_fecha_hora_y_salto_timecode", "escena 2 causa: " + res.escenas[1].causa_corte);
        check(res.escenas[2].causa_corte == "salto_timecode", "escena 3 causa: " + res.escenas[2].causa_corte);
        check(res.escenas[0].duracion_s > 2.4 && res.escenas[0].duracion_s < 2.6, "escena 1 duración ~2.5 s");
        // Verificar contenido literal
        std::vector<unsigned char> master = leerTodo(maestro);
        for (size_t k = 0; k < res.escenas.size(); k++)
        {
            std::vector<unsigned char> sc = leerTodo(res.escenas[k].ruta);
            bool igual = sc.size() == res.escenas[k].bytes &&
                          memcmp(sc.data(), master.data() + res.escenas[k].offset_maestro, sc.size()) == 0;
            check(igual, "escena " + std::to_string(k + 1) + " es copia literal del maestro");
        }
    }
    // Re-división: el maestro no debe cambiar ni un byte
    std::string shaAntes, shaDespues;
    tp::sha256Archivo(maestro, &shaAntes);
    tp::ResultadoDivision res2;
    bool ok2 = tp::procesar_maestro(maestro, tp::FORMATO_DV, carpeta, op, cap, &res2);
    tp::sha256Archivo(maestro, &shaDespues);
    check(ok2 && res2.escenas.size() == 3, "redivisión DV");
    check(shaAntes == shaDespues, "el maestro no cambió tras volver a dividir");
    check(res2.maestro.sha256 == shaAntes, "el SHA-256 del maestro coincide con el archivo");
}

static void probarDvPal(const std::string &base)
{
    printf("\n=== PRUEBA DV PAL (60 fotogramas, 1 escena) ===\n");
    std::string carpeta = base + "/dvpal";
    tp::crearDirectorios(carpeta + "/maestro", nullptr);
    std::string maestro = carpeta + "/maestro/MAESTRO_pal.dv";
    FILE *f = fopen(maestro.c_str(), "wb");
    for (int i = 0; i < 60; i++)
    {
        std::vector<unsigned char> fr = frameDv(true, 2010, 10, 29, 14, 9, 26 + i / 25, 0, 0, (i / 25) % 60, i % 25);
        if (fwrite(fr.data(), 1, fr.size(), f) != fr.size()) { printf("FALLO: escritura del DV PAL sintético\n"); fallos++; }
    }
    fclose(f);
    tp::DatosCaptura cap; cap.etiqueta = "PruebaPAL";
    tp::OpcionesDivision op; tp::ResultadoDivision res;
    bool ok = tp::procesar_maestro(maestro, tp::FORMATO_DV, carpeta, op, cap, &res);
    check(ok, "procesar_maestro DV PAL");
    if (!ok) return;
    check(res.maestro.frame_size_dv == 144000, "tamaño de fotograma 144000: " + std::to_string(res.maestro.frame_size_dv));
    check(res.escenas.size() == 1, "1 escena: " + std::to_string(res.escenas.size()));
    if (!res.escenas.empty())
        check(res.escenas[0].archivo == "PruebaPAL_escena-001_2010-10-29_14-09-26.dv", "nombre escena PAL: " + res.escenas[0].archivo);
}

static void probarHdvMarcaEscena(const std::string &base)
{
    printf("\n=== PRUEBA HDV: marca de inicio de escena (mismos metadatos) ===\n");
    std::string carpeta = base + "/hdv_marca";
    tp::crearDirectorios(carpeta + "/maestro", nullptr);
    std::string maestro = carpeta + "/maestro/MAESTRO_marca.m2t";
    GenTs g;
    for (int gop = 0; gop < 4; gop++)
    {
        g.pat(); g.pmt();
        int tc = gop * 2;
        g.aux(2010, 10, 29, 14, 9, 26, 0, 0, tc / 25, tc % 25, gop == 2);
        g.videoGop();
    }
    escribirTodo(maestro, g.datos);
    tp::DatosCaptura cap; cap.etiqueta = "MarcaEscena";
    tp::OpcionesDivision op; tp::ResultadoDivision res;
    bool ok = tp::procesar_maestro(maestro, tp::FORMATO_HDV, carpeta, op, cap, &res);
    check(ok, "procesar_maestro HDV con marca de escena");
    if (!ok) return;
    check(res.escenas.size() == 2, "2 escenas por marca de inicio (mismos metadatos): " + std::to_string(res.escenas.size()));
    if (res.escenas.size() == 2)
        check(res.escenas[1].causa_corte == "inicio_escena", "escena 2 causa inicio_escena: " + res.escenas[1].causa_corte);
}

static void probarHdv(const std::string &base)
{
    printf("\n=== PRUEBA HDV (10 GOPs, 2 escenas) ===\n");
    std::string carpeta = base + "/hdv";
    tp::crearDirectorios(carpeta + "/maestro", nullptr);
    std::string maestro = carpeta + "/maestro/MAESTRO_hdv.m2t";
    GenTs g;
    for (int gop = 0; gop < 10; gop++)
    {
        g.pat();
        g.pmt();
        int local = (gop < 5) ? gop : (gop - 5);
        int tc = local * 2;
        int y, mo, d, h, mi, s;
        if (gop < 5)
        {
            y = 2010; mo = 10; d = 29;
            int t = 14 * 3600 + 9 * 60 + 26 + (local * 2) / 25;
            h = t / 3600; mi = (t / 60) % 60; s = t % 60;
        }
        else
        {
            y = 2010; mo = 10; d = 29;
            int t = 14 * 3600 + 20 * 60 + 0 + (local * 2) / 25;
            h = t / 3600; mi = (t / 60) % 60; s = t % 60;
        }
        g.aux(y, mo, d, h, mi, s, 0, 0, tc / 25, tc % 25);
        g.videoGop();
    }
    escribirTodo(maestro, g.datos);

    tp::DatosCaptura cap;
    cap.etiqueta = "PruebaHDV";
    cap.dispositivo = "Sintética";
    cap.inicio = "2026-12-31 11:00:00";
    cap.fin = "2026-12-31 11:02:00";
    cap.motivo_parada = "prueba";
    cap.hdv_cc_errores = 0;

    tp::OpcionesDivision op;
    tp::ResultadoDivision res;
    bool ok = tp::procesar_maestro(maestro, tp::FORMATO_HDV, carpeta, op, cap, &res);
    check(ok, "procesar_maestro HDV devuelve true" + (ok ? std::string() : (": " + res.error)));
    if (!ok) return;
    check(res.maestro.cuadros == 20, "20 cuadros HDV: " + std::to_string(res.maestro.cuadros));
    check(res.maestro.gops == 10, "10 GOPs: " + std::to_string(res.maestro.gops));
    check(res.maestro.ancho == 1440 && res.maestro.alto == 1080, "1440x1080");
    check(res.maestro.hdv_have_video && res.maestro.hdv_have_audio && res.maestro.hdv_have_aux, "streams video+audio+aux");
    check(res.escenas.size() == 2, "2 escenas HDV: " + std::to_string(res.escenas.size()));
    if (res.escenas.size() == 2)
    {
        check(res.escenas[0].archivo == "PruebaHDV_escena-001_2010-10-29_14-09-26.m2t", "escena HDV 1 nombre: " + res.escenas[0].archivo);
        check(res.escenas[1].archivo == "PruebaHDV_escena-002_2010-10-29_14-20-00.m2t", "escena HDV 2 nombre: " + res.escenas[1].archivo);
        check(res.escenas[1].prefijo_bytes == 376, "escena HDV 2 tiene prefijo PAT+PMT (376): " + std::to_string(res.escenas[1].prefijo_bytes));
        std::vector<unsigned char> master = leerTodo(maestro);
        std::vector<unsigned char> sc1 = leerTodo(res.escenas[0].ruta);
        std::vector<unsigned char> sc2 = leerTodo(res.escenas[1].ruta);
        bool ok1 = sc1.size() == res.escenas[0].bytes && memcmp(sc1.data(), master.data(), sc1.size()) == 0;
        check(ok1, "escena HDV 1 es copia literal [0, corte)");
        bool ok2 = sc2.size() == res.escenas[1].bytes + 376 &&
                   memcmp(sc2.data() + 376, master.data() + res.escenas[1].offset_maestro, res.escenas[1].bytes) == 0;
        check(ok2, "escena HDV 2 es PAT+PMT + copia literal del rango del GOP");
        bool tsOk = true;
        for (size_t i = 0; i < sc2.size(); i += 188) if (sc2[i] != 0x47) tsOk = false;
        check(tsOk, "escena HDV 2 alineada a paquetes TS (0x47 cada 188)");
        check(res.escenas[1].offset_maestro % 188 == 0, "corte HDV en frontera de paquete TS");
        printf("offset escena 2 = %llu, bytes = %llu, prefijo = %llu\n",
               (unsigned long long)res.escenas[1].offset_maestro,
               (unsigned long long)res.escenas[1].bytes,
               (unsigned long long)res.escenas[1].prefijo_bytes);
    }
    // Leer captura.txt como lo hará «Volver a dividir» tras reiniciar la app
    tp::DatosCaptura capLeida;
    tp::DatosMaestro mdLeida;
    bool leido = tp::leerCapturaTxt(carpeta, &capLeida, &mdLeida);
    check(leido, "leerCapturaTxt");
    check(leido && capLeida.etiqueta == "PruebaHDV", "captura.txt: etiqueta");
    check(leido && mdLeida.sha256 == res.maestro.sha256, "captura.txt: sha256 del maestro");
    check(leido && mdLeida.formato == tp::FORMATO_HDV, "captura.txt: formato HDV");

    // SHA256SUMS.txt con maestro y escenas
    {
        std::string sumas;
        const bool haySumas = tp::leerArchivoTexto(res.ruta_sha256sums, &sumas);
        check(haySumas, "SHA256SUMS.txt existe");
        check(haySumas && sumas.find(res.maestro.sha256 + "  maestro/MAESTRO_hdv.m2t") != std::string::npos,
              "SHA256SUMS.txt contiene la línea del maestro");
        check(haySumas && sumas.find(res.escenas[0].sha256 + "  escenas/" + res.escenas[0].archivo) != std::string::npos,
              "SHA256SUMS.txt contiene la línea de la escena 1");
        check(haySumas && sumas.find(res.escenas[1].sha256 + "  escenas/" + res.escenas[1].archivo) != std::string::npos,
              "SHA256SUMS.txt contiene la línea de la escena 2");
    }
    {
        std::string manif;
        tp::leerArchivoTexto(res.ruta_manifiesto, &manif);
        check(manif.find("\"tolerancia_fecha_s\": 2.000") != std::string::npos &&
              manif.find("2,000") == std::string::npos,
              "JSON usa punto decimal aunque el locale sea español");
    }
    printf("Manifiesto: %s\nInforme: %s\n", res.ruta_manifiesto.c_str(), res.ruta_informe_txt.c_str());
}

static void probarHdvRealSonyA1(const std::string &base)
{
    printf("\n=== PRUEBA HDV: AUX real Sony HVR-Z1J (formato dvgrab SonyA1) ===\n");
    const std::vector<unsigned char> aux0(kAuxRealSonyHvrZ1j, kAuxRealSonyHvrZ1j + sizeof(kAuxRealSonyHvrZ1j));
    const std::vector<unsigned char> aux22(kAuxRealSonyHvrZ1jEscena, kAuxRealSonyHvrZ1jEscena + sizeof(kAuxRealSonyHvrZ1jEscena));
    std::vector<unsigned char> auxDespues = aux22;
    auxDespues[49] |= 0x20;   // bit 394 = 1 -> sceneStart = false (pulso ya terminado)

    // 1) Parser directo sobre un TS sintético con el payload real
    {
        GenTs g;
        g.pat(); g.pmt(); g.auxRaw(aux0); g.videoGop();
        tapecap::HdvTsParser parser;
        for (size_t i = 0; i + 188 <= g.datos.size(); i += 188)
            parser.Feed(g.datos.data() + i);
        tapecap::TapeMeta m;
        const bool ok = parser.Latest(&m);
        check(ok && m.haveDate && m.year == 2006 && m.month == 1 && m.day == 1 &&
              m.hour == 6 && m.minute == 22 && m.second == 41,
              "AUX real: fecha 2006-01-01 06:22:41");
        check(ok && m.haveTc && m.tcH == 0 && m.tcM == 6 && m.tcS == 25 && m.tcF == 18,
              "AUX real: timecode 00:06:25:18");
        check(ok && !m.sceneStart, "AUX real: sceneStart=false");
        check(parser.Stats().auxSonyA1 == 1 && parser.Stats().auxLegacy == 0,
              "AUX real: decodificado con SonyA1 (no con el formato antiguo 0x63)");

        tapecap::HdvTsParser parser2;
        GenTs g2;
        g2.pat(); g2.pmt(); g2.auxRaw(aux22); g2.videoGop();
        for (size_t i = 0; i + 188 <= g2.datos.size(); i += 188)
            parser2.Feed(g2.datos.data() + i);
        tapecap::TapeMeta m2;
        const bool ok2 = parser2.Latest(&m2);
        check(ok2 && m2.haveDate && m2.year == 2006 && m2.month == 1 && m2.day == 1 &&
              m2.hour == 6 && m2.minute == 23 && m2.second == 58,
              "AUX real 2: fecha 2006-01-01 06:23:58");
        check(ok2 && m2.haveTc && m2.tcH == 0 && m2.tcM == 6 && m2.tcS == 27 && m2.tcF == 24,
              "AUX real 2: timecode 00:06:27:24");
        check(ok2 && m2.sceneStart, "AUX real 2: sceneStart=true");
    }

    // 2) División: cambio de grabación con el timecode todavía continuo.
    //    GOP0 y GOP1 con metadata A; GOP2 trae el AUX real con fecha nueva y
    //    sceneStart T; GOP3 repite la fecha con sceneStart F.
    const std::string carpeta = base + "/hdv_real";
    tp::crearDirectorios(carpeta + "/maestro", nullptr);
    const std::string maestro = carpeta + "/maestro/MAESTRO_real.m2t";
    GenTs g;
    g.pat(); g.pmt(); g.auxRaw(aux0); g.videoGop();       // GOP0
    g.pat(); g.pmt(); g.auxRaw(aux0); g.videoGop();       // GOP1
    g.pat(); g.pmt(); g.auxRaw(aux22); g.videoGop();      // GOP2 (AUX nuevo antes del vídeo)
    g.pat(); g.pmt(); g.auxRaw(auxDespues); g.videoGop(); // GOP3
    escribirTodo(maestro, g.datos);

    tp::DatosCaptura cap;
    cap.etiqueta = "RealSony";
    tp::OpcionesDivision op;
    tp::ResultadoDivision res;
    const bool ok = tp::procesar_maestro(maestro, tp::FORMATO_HDV, carpeta, op, cap, &res);
    check(ok, "procesar_maestro HDV real SonyA1" + (ok ? std::string() : (": " + res.error)));
    if (!ok) return;
    check(res.maestro.fecha_inicio == "2006-01-01 06:22:41", "maestro fecha inicio real: " + res.maestro.fecha_inicio);
    check(res.maestro.timecode_inicio == "00:06:25:18", "maestro timecode inicio real: " + res.maestro.timecode_inicio);
    check(res.escenas.size() == 2, "2 escenas por cambio de fecha con TC continuo: " + std::to_string(res.escenas.size()));
    if (res.escenas.size() == 2)
    {
        check(res.escenas[0].archivo == "RealSony_escena-001_2006-01-01_06-22-41.m2t",
              "nombre escena 1 real: " + res.escenas[0].archivo);
        check(res.escenas[1].archivo == "RealSony_escena-002_2006-01-01_06-23-58.m2t",
              "nombre escena 2 real: " + res.escenas[1].archivo);
        // El TS sintético comprime 22 paquetes AUX en 2 GOPs, así que además del
        // cambio de fecha el timecode salta 66 fotogramas respecto a los cuadros
        // de vídeo sintéticos: se detectan ambas causas.
        check(res.escenas[1].causa_corte == "cambio_fecha_hora_y_salto_timecode",
              "causa del corte por fecha y salto de TC: " + res.escenas[1].causa_corte);
        check(res.escenas[1].timecode_inicio == "00:06:27:24",
              "timecode inicio escena 2: " + res.escenas[1].timecode_inicio);
        // El AUX nuevo está dentro del 3er GOP: se corta en el inicio de GOP anterior
        // (GOP1, paquete 7 -> offset 1316), siempre frontera de GOP.
        check(res.escenas[1].offset_maestro == 7ULL * 188ULL,
              "corte en inicio de GOP anterior al AUX: " + std::to_string(res.escenas[1].offset_maestro));
        check(res.escenas[1].offset_maestro % 188 == 0, "corte alineado a TS de 188 bytes");
    }
}

static void probarHdvFechaSinSaltoTc(const std::string &base)
{
    printf("\n=== PRUEBA HDV: cambio solo de fecha con timecode continuo ===\n");
    const std::string carpeta = base + "/hdv_fecha";
    tp::crearDirectorios(carpeta + "/maestro", nullptr);
    const std::string maestro = carpeta + "/maestro/MAESTRO_fecha.m2t";
    GenTs g;
    g.pat(); g.pmt(); g.aux(2006, 1, 1, 6, 22, 41, 0, 6, 25, 18); g.videoGop();
    g.pat(); g.pmt(); g.aux(2006, 1, 1, 6, 22, 41, 0, 6, 25, 20); g.videoGop();
    g.pat(); g.pmt(); g.aux(2006, 1, 1, 6, 23, 58, 0, 6, 25, 21); g.videoGop();
    escribirTodo(maestro, g.datos);
    tp::DatosCaptura cap; cap.etiqueta = "FechaSinSalto";
    tp::OpcionesDivision op; tp::ResultadoDivision res;
    const bool ok = tp::procesar_maestro(maestro, tp::FORMATO_HDV, carpeta, op, cap, &res);
    check(ok, "procesar_maestro HDV cambio de fecha sin salto de TC");
    if (!ok) return;
    check(res.escenas.size() == 2, "2 escenas: " + std::to_string(res.escenas.size()));
    if (res.escenas.size() == 2)
        check(res.escenas[1].causa_corte == "cambio_fecha_hora",
              "causa solo cambio_fecha_hora: " + res.escenas[1].causa_corte);
}

static void probarHdvInicioMitadGop(const std::string &base)
{
    printf("\n=== PRUEBA HDV: inicio a mitad de GOP (AUX antes del primer sequence_header) ===\n");
    const std::string carpeta = base + "/hdv_mitad";
    tp::crearDirectorios(carpeta + "/maestro", nullptr);
    const std::string maestro = carpeta + "/maestro/MAESTRO_mitad.m2t";
    GenTs g;
    g.pat(); g.pmt();
    // Dos AUX antes de cualquier sequence_header (mitad de GOP):
    // 00:08:41:27 -> 00:08:42:00 (+3 fotogramas).
    g.aux(2006, 1, 1, 6, 38, 25, 0, 8, 41, 27);
    g.aux(2006, 1, 1, 6, 38, 25, 0, 8, 42, 0);
    g.videoGop();
    g.aux(2006, 1, 1, 6, 38, 25, 0, 8, 42, 3);
    g.videoGop();
    escribirTodo(maestro, g.datos);
    tp::DatosCaptura cap; cap.etiqueta = "MitadGop";
    tp::OpcionesDivision op; tp::ResultadoDivision res;
    const bool ok = tp::procesar_maestro(maestro, tp::FORMATO_HDV, carpeta, op, cap, &res);
    check(ok, "procesar_maestro HDV inicio a mitad de GOP");
    if (!ok) return;
    check(res.escenas.size() == 1, "1 escena (sin falso corte al inicio): " + std::to_string(res.escenas.size()));
    if (!res.escenas.empty())
        check(res.escenas[0].archivo == "MitadGop_escena-001_2006-01-01_06-38-25.m2t",
              "nombre escena de inicio a mitad de GOP: " + res.escenas[0].archivo);
}

static void probarNombresAlternativos(const std::string &base)
{
    printf("\n=== PRUEBA DE NOMBRES: sin fecha con TC y sin metadatos ===\n");
    const std::string carpeta = base + "/sin_fecha";
    tp::crearDirectorios(carpeta + "/maestro", nullptr);

    // Fotograma DV con solo timecode (sin VAUX de fecha/hora)
    {
        const std::string maestro = carpeta + "/maestro/MAESTRO_tc.dv";
        std::vector<unsigned char> f(120000, 0);
        f[0] = 0x1f; f[1] = 0x07; f[2] = 0x00; f[3] = 0x00;
        size_t p = 1 * 80 + 6;
        f[p] = 0x13; f[p + 1] = 0x00; f[p + 2] = (unsigned char)bcd(5); f[p + 3] = 0; f[p + 4] = 0;
        escribirTodo(maestro, f);
        tp::DatosCaptura cap; cap.etiqueta = "SinFechaTC";
        tp::OpcionesDivision op; tp::ResultadoDivision res;
        const bool ok = tp::procesar_maestro(maestro, tp::FORMATO_DV, carpeta, op, cap, &res);
        check(ok, "procesar_maestro DV solo TC");
        if (ok && !res.escenas.empty())
            check(res.escenas[0].archivo == "SinFechaTC_escena-001_sin-fecha_TC-00-00-05-00.dv",
                  "respaldo de nombre sin fecha con TC: " + res.escenas[0].archivo);
    }

    // Fotograma DV sin ningún metadato
    {
        const std::string maestro = carpeta + "/maestro/MAESTRO_nada.dv";
        std::vector<unsigned char> f(120000, 0);
        f[0] = 0x1f; f[1] = 0x07; f[2] = 0x00; f[3] = 0x00;
        escribirTodo(maestro, f);
        tp::DatosCaptura cap; cap.etiqueta = "SinNada";
        tp::OpcionesDivision op; tp::ResultadoDivision res;
        const bool ok = tp::procesar_maestro(maestro, tp::FORMATO_DV, carpeta, op, cap, &res);
        check(ok, "procesar_maestro DV sin metadatos");
        if (ok && !res.escenas.empty())
            check(res.escenas[0].archivo == "SinNada_escena-001_sin-fecha.dv",
                  "respaldo de nombre sin fecha ni TC: " + res.escenas[0].archivo);
    }
}

int main(int argc, char **argv)
{
    std::string base = (argc > 1) ? argv[1] : "build_pruebas";
    tp::crearDirectorios(base, nullptr);
    probarDv(base);
    probarDvPal(base);
    probarHdv(base);
    probarHdvMarcaEscena(base);
    probarHdvRealSonyA1(base);
    probarHdvFechaSinSaltoTc(base);
    probarHdvInicioMitadGop(base);
    probarNombresAlternativos(base);
    check(tp::sanitizarEtiqueta("Cinta ñandú 2005 / A") == "Cinta-nandu-2005-A", "sanitizarEtiqueta con acentos y barra");
    check(tp::formatoPorExtension("x.dv") == tp::FORMATO_DV && tp::formatoPorExtension("x.M2T") == tp::FORMATO_HDV, "formatoPorExtension");

    // --- dvgrab: argumentos y lectura de salida ---
    {
        tp::dvgrab::Opciones o;
        o.puerto = 1; o.guid = 0x080046; o.hdv = true; o.base = "/tmp/maestro/MAESTRO_Cinta";
        std::vector<std::string> a = tp::dvgrab::construirArgumentos(o);
        std::vector<std::string> esperado = { "-interactive", "-card", "1", "-guid", "80046", "-format", "hdv", "-s", "0", "-F", "0", "/tmp/maestro/MAESTRO_Cinta-" };
        check(a == esperado, "dvgrab: argumentos HDV con -card 1 y -guid");
        o.puerto = -1; o.guid = 0; o.hdv = false;
        a = tp::dvgrab::construirArgumentos(o);
        std::vector<std::string> esperado2 = { "-interactive", "-format", "raw", "-s", "0", "-F", "0", "/tmp/maestro/MAESTRO_Cinta-" };
        check(a == esperado2, "dvgrab: argumentos DV sin -card ni -guid");
    }
    {
        tp::dvgrab::Linea l = tp::dvgrab::interpretarLinea("Warning: 3 dropped frames.");
        check(l.esAdvertenciaPerdidos && l.perdidos == 3, "dvgrab: Warning dropped frames");
        l = tp::dvgrab::interpretarLinea("Warning: 2 damaged frames.");
        check(l.esAdvertenciaDanados && l.danados == 2, "dvgrab: Warning damaged frames");
        l = tp::dvgrab::interpretarLinea("Error: no camera exists");
        check(l.esError, "dvgrab: Error no camera exists");
        l = tp::dvgrab::interpretarLinea("\"MAESTRO-001.dv\":    12.34 MiB   300 frames timecode 00:00:05.00 date 2005.07.14 18:32:05");
        check(l.esEstadoFinal && l.frames == 300 && l.timecode == "00:00:05:00" && l.fecha == "2005-07-14 18:32:05", "dvgrab: linea de estado final");
        l = tp::dvgrab::interpretarLinea("   \"Playing\" \"00:00:05.00\" \"x.dv\"   5.00 sec");
        check(!l.esEstadoFinal && !l.esError, "dvgrab: linea de estado interactivo se ignora");
    }
    printf("\n%s (%d fallo(s))\n", fallos == 0 ? "TODO OK" : "HAY FALLOS", fallos);
    return fallos == 0 ? 0 : 1;
}
