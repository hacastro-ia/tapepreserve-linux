//
//  vista_previa.cpp — ffmpeg en proceso aparte + cola acotada sin bloqueo
//
#include "nucleo/vista_previa.h"

#include <algorithm>
#include <cerrno>
#include <condition_variable>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <sys/types.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace tp {

const int VistaPrevia::kAncho;
const int VistaPrevia::kAlto;

struct VistaPrevia::Impl
{
    enum
    {
        // Cola acotada: en HDV un GOP pesa ~1,5-1,7 MB, así que 4 MB son
        // ~2 GOPs (poca latencia) y en DV ~1 s de vídeo.
        kCapacidad = 4 * 1024 * 1024,
        kBytesFotograma = VistaPrevia::kAncho * VistaPrevia::kAlto * 3   // RGB24
    };

    std::vector<unsigned char> buf;
    size_t head = 0;
    size_t count = 0;
    mutable std::mutex mtx;
    std::condition_variable cv;
    bool cerrada = true;
    std::atomic<unsigned long long> descartados{0};
    std::atomic<bool> activa{false};
    std::atomic<bool> fallo{false};

    std::thread hiloEscritura;
    std::thread hiloLectura;
    pid_t pid = -1;
    int fdEntrada = -1;   // extremo de escritura hacia stdin de ffmpeg
    int fdSalida = -1;    // extremo de lectura de stdout de ffmpeg
    std::function<void(const unsigned char *, size_t)> cb;

    Impl() : buf(kCapacidad) {}
};

static void marcarCloexec(int fd)
{
    if (fd < 0) return;
    const int fl = fcntl(fd, F_GETFD);
    if (fl >= 0) fcntl(fd, F_SETFD, fl | FD_CLOEXEC);
}

VistaPrevia::VistaPrevia() : impl_(new Impl()) {}

VistaPrevia::~VistaPrevia()
{
    detener();
    delete impl_;
    impl_ = nullptr;
}

std::string VistaPrevia::buscarFfmpeg(const std::string &preferida)
{
    auto ejecutable = [](const std::string &r) -> bool
    {
        return !r.empty() && access(r.c_str(), X_OK) == 0;
    };
    if (ejecutable(preferida)) return preferida;

    const char *env = getenv("TAPEPRESERVE_FFMPEG");
    if (env && ejecutable(env)) return env;

    const char *candidatos[] = {
        "/usr/local/bin/ffmpeg",
        "/opt/local/bin/ffmpeg",
        "/opt/homebrew/bin/ffmpeg",
        "/usr/bin/ffmpeg",
        nullptr
    };
    for (int i = 0; candidatos[i]; i++)
        if (ejecutable(candidatos[i])) return candidatos[i];

    const char *path = getenv("PATH");
    if (path)
    {
        std::string lista(path);
        size_t i = 0;
        while (i <= lista.size())
        {
            size_t d = lista.find(':', i);
            std::string dir = lista.substr(i, d == std::string::npos ? std::string::npos : d - i);
            if (!dir.empty())
            {
                std::string r = dir + "/ffmpeg";
                if (ejecutable(r)) return r;
            }
            if (d == std::string::npos) break;
            i = d + 1;
        }
    }
    return "";
}

bool VistaPrevia::iniciar(const std::string &ruta_ffmpeg, bool hdv,
                           std::function<void(const unsigned char *, size_t)> onFrame,
                           std::string *error)
{
    detener();
    Impl &x = *impl_;

    std::string ff = ruta_ffmpeg;
    if (ff.empty()) ff = buscarFfmpeg();
    if (ff.empty() || access(ff.c_str(), X_OK) != 0)
    {
        if (error) *error = "No se encontró ffmpeg (la captura continúa sin vista previa).";
        return false;
    }

    int pipeIn[2] = { -1, -1 };
    int pipeOut[2] = { -1, -1 };
    if (pipe(pipeIn) != 0)
    {
        if (error) *error = "No se pudo crear la tubería de entrada de la vista previa.";
        return false;
    }
    if (pipe(pipeOut) != 0)
    {
        close(pipeIn[0]); close(pipeIn[1]);
        if (error) *error = "No se pudo crear la tubería de salida de la vista previa.";
        return false;
    }

    // Los descriptores de la vista previa no deben heredarse en dvgrab ni en
    // ningún otro proceso que se lance después (dup2() limpia CLOEXEC en 0/1/2).
    marcarCloexec(pipeIn[0]);
    marcarCloexec(pipeIn[1]);
    marcarCloexec(pipeOut[0]);
    marcarCloexec(pipeOut[1]);

    std::vector<std::string> args;
    args.push_back(ff);
    args.push_back("-hide_banner");
    args.push_back("-loglevel");
    args.push_back("quiet");
    args.push_back("-probesize");
    args.push_back("1048576");
    args.push_back("-analyzeduration");
    args.push_back("0");
    args.push_back("-f");
    args.push_back(hdv ? "mpegts" : "dv");
    args.push_back("-i");
    args.push_back("pipe:0");
    args.push_back("-an");
    args.push_back("-vf");
    char filtro[512];
    // Se conserva la cadencia nativa del flujo (25/29,97 fps) para que la
    // imagen sea fluida. En HDV el flujo almacenado es 1440x1080 (4:3) con SQ
    // pixel 4:3, es decir, 16:9: un solo escalado a 560x315 da el aspecto
    // correcto y gasta bastante menos CPU. En DV se respeta el SAR y se
    // encaja en 560x315 con bandas negras si el flujo es 4:3.
    if (hdv)
    {
        snprintf(filtro, sizeof(filtro),
                 "scale=%d:%d:flags=fast_bilinear,setsar=1",
                 VistaPrevia::kAncho, VistaPrevia::kAlto);
    }
    else
    {
        snprintf(filtro, sizeof(filtro),
                 "scale=iw*sar:ih:flags=fast_bilinear,"
                 "scale=%d:%d:force_original_aspect_ratio=decrease:flags=fast_bilinear,"
                 "pad=%d:%d:(ow-iw)/2:(oh-ih)/2:color=black,setsar=1",
                 VistaPrevia::kAncho, VistaPrevia::kAlto, VistaPrevia::kAncho, VistaPrevia::kAlto);
    }
    args.push_back(filtro);
    args.push_back("-pix_fmt");
    args.push_back("rgb24");
    args.push_back("-f");
    args.push_back("rawvideo");
    args.push_back("pipe:1");

    std::vector<char *> argv;
    for (size_t i = 0; i < args.size(); i++) argv.push_back(const_cast<char *>(args[i].c_str()));
    argv.push_back(nullptr);

    signal(SIGPIPE, SIG_IGN);

    pid_t pid = fork();
    if (pid < 0)
    {
        close(pipeIn[0]); close(pipeIn[1]);
        close(pipeOut[0]); close(pipeOut[1]);
        if (error) *error = "No se pudo crear el proceso ffmpeg.";
        return false;
    }
    if (pid == 0)
    {
        // Hijo: stdin = tubería de entrada, stdout = tubería de salida, stderr = /dev/null
        dup2(pipeIn[0], STDIN_FILENO);
        dup2(pipeOut[1], STDOUT_FILENO);
        int dn = open("/dev/null", O_WRONLY);
        if (dn >= 0) dup2(dn, STDERR_FILENO);
        close(pipeIn[0]); close(pipeIn[1]);
        close(pipeOut[0]); close(pipeOut[1]);
        if (dn >= 0) close(dn);
        execv(ff.c_str(), argv.data());
        _exit(127);
    }

    // Padre
    close(pipeIn[0]);
    close(pipeOut[1]);

    x.fdEntrada = pipeIn[1];
    x.fdSalida = pipeOut[0];
    x.pid = pid;
    x.cb = onFrame;
    {
        std::lock_guard<std::mutex> lk(x.mtx);
        x.head = 0;
        x.count = 0;
        x.cerrada = false;
    }
    x.descartados.store(0);
    x.fallo.store(false);
    x.activa.store(true);

    x.hiloLectura = std::thread([this]()
    {
        Impl &y = *impl_;
        std::vector<unsigned char> frame((size_t)Impl::kBytesFotograma);
        size_t got = 0;
        while (true)
        {
            ssize_t r = read(y.fdSalida, frame.data() + got, Impl::kBytesFotograma - got);
            if (r > 0)
            {
                got += (size_t)r;
                if (got == (size_t)Impl::kBytesFotograma)
                {
                    if (y.cb) y.cb(frame.data(), frame.size());
                    got = 0;
                }
            }
            else if (r < 0 && errno == EINTR)
            {
                continue;
            }
            else
            {
                // EOF/error en stdout de ffmpeg: el decodificador terminó.
                y.fallo.store(true);
                break;
            }
        }
    });

    x.hiloEscritura = std::thread([this]()
    {
        Impl &y = *impl_;
        std::vector<unsigned char> tmp(65536);
        while (true)
        {
            size_t n = 0;
            {
                std::unique_lock<std::mutex> lk(y.mtx);
                y.cv.wait(lk, [&y]() { return y.count > 0 || y.cerrada; });
                if (y.count == 0 && y.cerrada) break;
                n = std::min(y.count, tmp.size());
                size_t derecha = std::min(n, y.buf.size() - y.head);
                memcpy(tmp.data(), y.buf.data() + y.head, derecha);
                if (n > derecha)
                    memcpy(tmp.data() + derecha, y.buf.data(), n - derecha);
                y.head = (y.head + n) % y.buf.size();
                y.count -= n;
            }
            size_t hecho = 0;
            while (hecho < n)
            {
                ssize_t w = write(y.fdEntrada, tmp.data() + hecho, n - hecho);
                if (w > 0) hecho += (size_t)w;
                else if (w < 0 && errno == EINTR) continue;
                else
                {
                    // ffmpeg cerró la tubería: la vista previa se queda sin datos
                    // y el motor podrá reiniciarla sin afectar a la captura.
                    y.fallo.store(true);
                    return;
                }
            }
        }
    });

    return true;
}

void VistaPrevia::detener()
{
    if (!impl_) return;
    Impl &x = *impl_;
    if (x.pid < 0 && !x.hiloLectura.joinable() && !x.hiloEscritura.joinable()) return;

    // 1. Terminar ffmpeg. SIGTERM puede quedarse pendiente si ffmpeg está bloqueado
    //    leyendo stdin; se espera 200 ms y, si no termina, se usa SIGKILL.
    if (x.pid > 0)
    {
        const pid_t pid = x.pid;
        kill(pid, SIGTERM);
        int estado = 0;
        bool recogido = false;
        for (int i = 0; i < 20 && !recogido; i++)
        {
            const pid_t r = waitpid(pid, &estado, WNOHANG);
            if (r == pid || (r < 0 && errno == ECHILD)) { recogido = true; break; }
            usleep(10000);   // 10 ms × 20 = 200 ms como máximo
        }
        if (!recogido)
        {
            kill(pid, SIGKILL);
            while (true)
            {
                const pid_t r = waitpid(pid, &estado, 0);
                if (r == pid || (r < 0 && errno != EINTR)) break;
            }
        }
        x.pid = -1;
    }
    // 2. Cerrar la cola.
    {
        std::lock_guard<std::mutex> lk(x.mtx);
        x.cerrada = true;
    }
    x.cv.notify_all();
    // 3. Unir los hilos: al haber desaparecido ffmpeg, read/write se desbloquean.
    if (x.hiloEscritura.joinable()) x.hiloEscritura.join();
    if (x.hiloLectura.joinable()) x.hiloLectura.join();
    // 4. Cerrar descriptores.
    if (x.fdEntrada >= 0) { close(x.fdEntrada); x.fdEntrada = -1; }
    if (x.fdSalida >= 0) { close(x.fdSalida); x.fdSalida = -1; }
    x.activa.store(false);
}

bool VistaPrevia::activa() const
{
    return impl_ && impl_->activa.load() && !impl_->fallo.load();
}

bool VistaPrevia::empujar(const unsigned char *datos, size_t n)
{
    if (!impl_) return false;
    Impl &x = *impl_;
    if (!datos || n == 0) return false;
    {
        std::lock_guard<std::mutex> lk(x.mtx);
        if (x.cerrada || n > x.buf.size() - x.count) return false;
        size_t cola = x.buf.size() - ((x.head + x.count) % x.buf.size());
        size_t primera = std::min(n, cola);
        memcpy(x.buf.data() + ((x.head + x.count) % x.buf.size()), datos, primera);
        if (n > primera)
            memcpy(x.buf.data(), datos + primera, n - primera);
        x.count += n;
    }
    x.cv.notify_one();
    return true;
}

size_t VistaPrevia::espacioLibre() const
{
    if (!impl_) return 0;
    const Impl &x = *impl_;
    std::lock_guard<std::mutex> lk(x.mtx);
    if (x.cerrada) return 0;
    return x.buf.size() - x.count;
}

void VistaPrevia::registrarDescarte()
{
    if (impl_) impl_->descartados.fetch_add(1);
}

unsigned long long VistaPrevia::descartados() const
{
    return impl_ ? impl_->descartados.load() : 0;
}

} // namespace tp
