//
//  sonda_linux.cpp — sonda de línea de comandos para Linux (sin GTK)
//
//  Usa el mismo Motor (libraw1394 + libiec61883 + libavc1394) que la interfaz
//  gráfica. Sirve para diagnosticar la cámara y para capturas de prueba.
//
//  Comandos:
//    sonda list
//    sonda info [--guid <hex>]
//    sonda transporte <play|stop|pausa|rebobinar|adelantar|atras> [--guid <hex>]
//    sonda capturar [--segundos N] [--formato auto|dv|hdv] [--etiqueta X]
//                     [--destino <carpeta>] [--puerto N] [--guid <hex>]
//
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>

#include "nucleo/motor.h"

static void uso()
{
    printf("TapePreserve · sonda para Linux\n\n"
           "USO:\n"
           "  sonda list\n"
           "  sonda info [--guid <hex>]\n"
           "  sonda analizar <archivo> [--formato auto|dv|hdv]\n"
           "  sonda transporte <play|stop|pausa|rebobinar|adelantar|atras> [--guid <hex>]\n"
           "  sonda capturar [--segundos N] [--formato auto|dv|hdv] [--etiqueta X]\n"
           "                   [--destino <carpeta>] [--puerto N] [--guid <hex>]\n\n"
           "La captura usa por defecto 60 segundos y guarda en ~/PruebasCintas.\n"
           "El maestro se escribe en .part y se renombra al cerrar correctamente.\n");
}

static uint64_t parseGuid(const char *s)
{
    return s ? (uint64_t)strtoull(s, nullptr, 16) : 0;
}

static int cmdList()
{
    tp::Motor motor;
    std::vector<tp::InfoDispositivo> lista = motor.listar_dispositivos();
    printf("======================================================================\n");
    printf("CÁMARAS / GRABADORAS FIREWIRE DETECTADAS: %d\n", (int)lista.size());
    printf("======================================================================\n");
    if (lista.empty())
    {
        printf("No se encontró ningún dispositivo AV/C por FireWire.\n");
        printf("Comprueba: cámara encendida y en modo VTR/PLAY, cable FireWire,\n");
        printf("módulo firewire-ohci y que tu usuario esté en el grupo video.\n");
        return 2;
    }
    for (size_t i = 0; i < lista.size(); i++)
    {
        const tp::InfoDispositivo &d = lista[i];
        printf("  [%d] %s\n", (int)i, d.nombre.c_str());
        printf("       Fabricante:      %s\n", d.fabricante.c_str());
        printf("       FireWire:        %s (tarjeta %d)\n", d.ruta_dispositivo.empty() ? "?" : d.ruta_dispositivo.c_str(), d.puerto_firewire);
        printf("       GUID:            0x%016llX\n", (unsigned long long)d.guid);
        printf("       Subunidad cinta: %s\n", d.subunidad_cinta ? "sí" : "no");
        printf("\n");
    }
    return 0;
}

static int cmdInfo(uint64_t guid)
{
    tp::Motor motor;
    tp::InfoDispositivo info;
    std::string err;
    if (!motor.consultar_dispositivo(guid, &info, &err))
    {
        fprintf(stderr, "No se pudo consultar la cámara: %s\n", err.c_str());
        return 2;
    }
    printf("======================================================================\n");
    printf("INFORMACIÓN DE LA CÁMARA / GRABADORA\n");
    printf("======================================================================\n");
    printf("  Dispositivo:     %s\n", info.nombre.c_str());
    printf("  Fabricante:      %s\n", info.fabricante.c_str());
    printf("  FireWire:        %s (tarjeta %d)\n", info.ruta_dispositivo.empty() ? "?" : info.ruta_dispositivo.c_str(), info.puerto_firewire);
    printf("  GUID:              0x%016llX\n", (unsigned long long)info.guid);
    printf("  Formato actual:  %s\n", tp::nombreFormato(info.formato_actual));
    printf("  Estado transporte: %s\n", info.estado_transporte.c_str());
    printf("  Timecode:         %s\n", info.timecode.c_str());
    if (!info.detalle.empty()) printf("  Nota:             %s\n", info.detalle.c_str());
    return info.info_ok ? 0 : 2;
}

static int cmdTransporte(const std::string &cmd, uint64_t guid)
{
    tp::Motor motor;
    std::string err;
    if (!motor.comando_transporte(cmd, guid, &err))
    {
        fprintf(stderr, "error: %s\n", err.c_str());
        return 1;
    }
    printf("Comando «%s» enviado.\n", cmd.c_str());
    return 0;
}

static int cmdCapturar(int argc, char **argv)
{
    tp::OpcionesMotor op;
    op.etiqueta = "Prueba";
    op.destino = std::string(getenv("HOME") ? getenv("HOME") : ".") + "/PruebasCintas";
    op.duracion_max_s = 60;
    op.eot_timeout_ms = 0;
    op.control = true;
    op.vista_previa = false;

    for (int i = 2; i < argc; i++)
    {
        std::string a = argv[i];
        auto valor = [&](const char *nombre) -> const char *
        {
            if (i + 1 >= argc) { fprintf(stderr, "error: %s requiere un valor\n", nombre); exit(2); }
            return argv[++i];
        };
        if (a == "--segundos" || a == "--duration") op.duracion_max_s = atoi(valor("--segundos"));
        else if (a == "--formato" || a == "--format")
        {
            std::string f = valor("--formato");
            if (f == "auto") op.formato = tp::FORMATO_AUTO;
            else if (f == "dv") op.formato = tp::FORMATO_DV;
            else if (f == "hdv") op.formato = tp::FORMATO_HDV;
            else { fprintf(stderr, "error: --formato debe ser auto, dv o hdv\n"); return 2; }
        }
        else if (a == "--etiqueta") op.etiqueta = valor("--etiqueta");
        else if (a == "--destino") op.destino = valor("--destino");
        else if (a == "--puerto") op.puerto_firewire = atoi(valor("--puerto"));
        else if (a == "--guid") op.guid = parseGuid(valor("--guid"));
        else { fprintf(stderr, "error: opción desconocida: %s\n", a.c_str()); return 2; }
    }
    if (op.duracion_max_s <= 0)
    {
        fprintf(stderr, "error: --segundos debe ser mayor que 0\n");
        return 2;
    }

    // Aviso previo de espacio libre.
    {
        unsigned long long libre = 0;
        if (tp::libreEnRuta(op.destino, &libre, nullptr))
        {
            printf("Espacio libre en destino: %s\n", tp::humanSize(libre).c_str());
            if (libre < (unsigned long long)(1024ULL * 1024 * 1024))
            {
                fprintf(stderr, "error: no hay espacio suficiente en '%s' (%s libres; mínimo 1 GB).\n",
                        op.destino.c_str(), tp::humanSize(libre).c_str());
                return 1;
            }
            if (libre < (unsigned long long)(15ULL * 1024 * 1024 * 1024))
                fprintf(stderr, "aviso: quedan menos de 15 GB libres; una cinta completa puede no caber.\n");
        }
    }

    tp::Motor motor;
    std::string err;
    if (!motor.iniciar_captura(op, &err))
    {
        fprintf(stderr, "error: no se pudo iniciar la captura: %s\n", err.c_str());
        return 1;
    }

    printf("Capturando %d s (Control+C para detener antes)…\n", op.duracion_max_s);
    std::string registroMostrado;
    while (true)
    {
        usleep(200 * 1000);
        tp::EstadoMotor e = motor.estado();
        if (e.registro.size() > registroMostrado.size())
        {
            std::string delta = e.registro.substr(registroMostrado.size());
            registroMostrado = e.registro;
            fputs(delta.c_str(), stdout);
            fflush(stdout);
        }
        if (!motor.ocupado())
        {
            // Una última lectura para mostrar el registro y el resultado completos.
            e = motor.estado();
            if (e.registro.size() > registroMostrado.size())
                fputs(e.registro.substr(registroMostrado.size()).c_str(), stdout);
            printf("\n======================================================================\n");
            printf("RESULTADO\n");
            printf("======================================================================\n");
            printf("  Fase:        %s\n", e.fase.c_str());
            printf("  Formato:     %s\n", tp::nombreFormato(e.formato));
            printf("  Maestro:     %s\n", e.ruta_maestro.c_str());
            printf("  Carpeta:     %s\n", e.carpeta_cinta.c_str());
            printf("  Duración:    %s\n", tp::duracionHMS(e.duracion_s).c_str());
            printf("  Tamaño:      %s (%llu bytes)\n", tp::humanSize(e.bytes).c_str(), (unsigned long long)e.bytes);
            printf("  Timecode:    %s\n", e.timecode.empty() ? "--:--:--:--" : e.timecode.c_str());
            printf("  Grabación:   %s\n", e.fecha_hora.empty() ? "—" : e.fecha_hora.c_str());
            printf("  Libre:       %s\n", e.libre_ok ? tp::humanSize(e.libre_bytes).c_str() : "—");
            printf("  Perdidos:    dvgrab=%llu  CC=%llu\n",
                   (unsigned long long)e.dropped, (unsigned long long)e.cc_errors);
            printf("  Escenas:     %d\n", (int)e.escenas.size());
            printf("  Informe TXT: %s\n", e.ruta_informe_txt.c_str());
            printf("  Manifiesto: %s\n", e.ruta_manifiesto.c_str());
            printf("  SHA256SUMS:  %s\n", e.ruta_sha256sums.c_str());
            if (e.con_error) printf("  ERROR:       %s\n", e.mensaje.c_str());
            else             printf("  Resumen:     %s\n", e.resumen.c_str());
            return e.con_error ? 1 : 0;
        }
    }
}

int main(int argc, char **argv)
{
    if (argc < 2)
    {
        uso();
        return 2;
    }
    std::string cmd = argv[1];
    if (cmd == "--help" || cmd == "-h" || cmd == "ayuda") { uso(); return 0; }
    if (cmd == "list" || cmd == "listar") return cmdList();
    if (cmd == "info" || cmd == "informacion")
    {
        uint64_t guid = 0;
        for (int i = 2; i < argc; i++)
        {
            if (std::string(argv[i]) == "--guid" && i + 1 < argc) guid = parseGuid(argv[++i]);
        }
        return cmdInfo(guid);
    }
    if (cmd == "analizar" || cmd == "analyze")
    {
        if (argc < 3) { fprintf(stderr, "error: falta el archivo a analizar\n"); return 2; }
        const std::string ruta = argv[2];
        tp::Formato formato = tp::FORMATO_AUTO;
        for (int i = 3; i < argc; i++)
        {
            std::string a = argv[i];
            if ((a == "--formato" || a == "--format") && i + 1 < argc)
            {
                std::string f = argv[++i];
                if (f == "dv") formato = tp::FORMATO_DV;
                else if (f == "hdv") formato = tp::FORMATO_HDV;
                else formato = tp::FORMATO_AUTO;
            }
        }
        std::string texto, err;
        if (!tp::analizar_maestro(ruta, formato, &texto, &err))
        {
            fprintf(stderr, "error: %s\n", err.c_str());
            return 1;
        }
        fputs(texto.c_str(), stdout);
        return 0;
    }

    if (cmd == "transporte" || cmd == "transport")
    {
        if (argc < 3) { fprintf(stderr, "error: falta el comando de transporte\n"); return 2; }
        uint64_t guid = 0;
        for (int i = 4; i < argc; i++)
        {
            if (std::string(argv[i]) == "--guid" && i + 1 < argc) guid = parseGuid(argv[++i]);
        }
        return cmdTransporte(argv[2], guid);
    }
    if (cmd == "capturar" || cmd == "capture") return cmdCapturar(argc, argv);
    fprintf(stderr, "error: comando desconocido '%s'\n", cmd.c_str());
    uso();
    return 2;
}
