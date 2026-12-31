//
//  main_gtk.cpp — interfaz gráfica de TapePreserve para Linux Mint (GTK 3)
//
//  Equivalente a la interfaz AppKit de macOS, con el mismo diseño simplificado:
//  una ventana, dos columnas, colores de Video Lab / FAULT, sin animaciones.
//
//  Hilo principal: GTK.  La captura corre en Motor (hilo aparte) y la vista
//  previa en un proceso ffmpeg aparte.  La UI solo lee instantáneas de estado
//  cada 200 ms y atiende callbacks de vista previa por g_idle_add().
//
#include <gtk/gtk.h>
#include <gdk/gdk.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gio/gio.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

#include "nucleo/motor.h"
#include "nucleo/vista_previa.h"

// ---------------------------------------------------------------------------
// Estado de la aplicación
// ---------------------------------------------------------------------------
struct FrameVista
{
    std::vector<unsigned char> datos;
    int ancho = 0;
    int alto = 0;
};

struct App
{
    GtkWidget *ventana = nullptr;

    GtkWidget *lblCamara = nullptr;
    GtkWidget *lblFabricante = nullptr;
    GtkWidget *lblFormatoCam = nullptr;
    GtkWidget *lblEstadoCam = nullptr;

    GtkWidget *lblTimecode = nullptr;
    GtkWidget *lblFecha = nullptr;
    GtkWidget *lblDuracion = nullptr;
    GtkWidget *lblTamano = nullptr;
    GtkWidget *lblLibre = nullptr;
    GtkWidget *lblErrores = nullptr;

    GtkWidget *lblEstado = nullptr;

    GtkWidget *campoEtiqueta = nullptr;
    GtkWidget *lblCarpeta = nullptr;
    GtkWidget *btnFormato = nullptr;
    GtkWidget *btnCapturar = nullptr;
    GtkWidget *btnElegir = nullptr;
    GtkWidget *btnAbrir = nullptr;
    GtkWidget *btnRedividir = nullptr;

    GtkWidget *btnRebobinar = nullptr;
    GtkWidget *btnAtras = nullptr;
    GtkWidget *btnParar = nullptr;
    GtkWidget *btnPausa = nullptr;
    GtkWidget *btnPlay = nullptr;
    GtkWidget *btnAdelantar = nullptr;

    GtkWidget *vistaImagen = nullptr;
    GtkWidget *lblSinSenal = nullptr;
    GtkWidget *tvEscenas = nullptr;
    GtkWidget *tvRegistro = nullptr;

    std::string carpetaDestino;
    uint64_t guidSeleccionado = 0;   // GUID de la cámara encontrada (0 = primera)
    int formatoSeleccionado = 0;      // 0 Automático, 1 DV/Digital8, 2 HDV
    std::mutex vistaMtx;
    std::shared_ptr<FrameVista> vistaUltima;   // siempre se muestra el último fotograma recibido
    bool vistaIdleProgramado = false;
    std::string ultimoRegistro;
    std::string firmaEscenas;
    std::string ultimaFase;
    std::string claveBotones;
    gint64 estadoTemporalHasta = 0;
    std::string estadoTemporalFase;
    bool estadoCamEnCaptura = false;

    // Monitor en vivo (vista previa sin capturar, dvgrab pasivo -> ffmpeg).
    tp::Formato formatoCamara = tp::FORMATO_AUTO;
    tp::Formato monitorFormato = tp::FORMATO_AUTO;
    uint64_t monitorGuid = 0;
    bool monitorActivo = false;
    gint64 monitorReintentoHasta = 0;
};

static App *g_app = nullptr;
static tp::Motor *g_motor = nullptr;
static std::atomic<bool> g_consultando{false};

struct InfoResultado
{
    bool ok = false;
    tp::InfoDispositivo info;
    std::string error;
};

// ---------------------------------------------------------------------------
// Utilidades GTK
// ---------------------------------------------------------------------------
static void agregarClase(GtkWidget *w, const char *clase)
{
    gtk_style_context_add_class(gtk_widget_get_style_context(w), clase);
}

static void quitarClase(GtkWidget *w, const char *clase)
{
    gtk_style_context_remove_class(gtk_widget_get_style_context(w), clase);
}

static void ponerClase(GtkWidget *w, const char *clase, bool activa)
{
    if (activa) agregarClase(w, clase); else quitarClase(w, clase);
}

static void cambiarColorEstado(GtkWidget *w, const char *clase)
{
    quitarClase(w, "bueno");
    quitarClase(w, "aviso");
    quitarClase(w, "peligro");
    quitarClase(w, "acento");
    quitarClase(w, "atenuado");
    if (clase) agregarClase(w, clase);
}

static void ponerTexto(GtkWidget *lbl, const std::string &texto)
{
    gtk_label_set_text(GTK_LABEL(lbl), texto.c_str());
}

static void ponerTextoVista(GtkWidget *tv, const std::string &texto)
{
    GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
    gtk_text_buffer_set_text(b, texto.c_str(), -1);
}

static bool enSimulacion()
{
    const char *s = getenv("TAPEPRESERVE_SIMULAR");
    return s && *s && strcmp(s, "0") != 0;
}

static void limpiarVista(const std::string &texto)
{
    if (!g_app) return;
    {
        std::lock_guard<std::mutex> lk(g_app->vistaMtx);
        g_app->vistaUltima.reset();
        g_app->vistaIdleProgramado = false;
    }
    if (g_app->vistaImagen) gtk_image_clear(GTK_IMAGE(g_app->vistaImagen));
    if (g_app->lblSinSenal)
    {
        ponerTexto(g_app->lblSinSenal, texto);
        gtk_widget_show(g_app->lblSinSenal);
    }
}

static void anexarTextoVista(GtkWidget *tv, const std::string &texto)
{
    if (texto.empty()) return;
    GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
    GtkTextIter fin;
    gtk_text_buffer_get_end_iter(b, &fin);
    gtk_text_buffer_insert(b, &fin, texto.c_str(), -1);
    gtk_text_buffer_get_end_iter(b, &fin);
    gtk_text_buffer_place_cursor(b, &fin);
    gtk_text_view_scroll_mark_onscreen(GTK_TEXT_VIEW(tv), gtk_text_buffer_get_insert(b));
}

static GtkWidget *etiqueta(const char *texto, const char *clase)
{
    GtkWidget *l = gtk_label_new(texto ? texto : "");
    gtk_label_set_xalign(GTK_LABEL(l), 0.0f);
    if (clase) agregarClase(l, clase);
    return l;
}

static GtkWidget *micro(const char *texto)
{
    GtkWidget *l = gtk_label_new(texto);
    gtk_label_set_xalign(GTK_LABEL(l), 0.0f);
    agregarClase(l, "micro");
    return l;
}

static GtkWidget *panel(void)
{
    GtkWidget *b = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    agregarClase(b, "panel");
    return b;
}

static GtkWidget *boton(const char *texto, GCallback cb, gpointer datos)
{
    GtkWidget *b = gtk_button_new_with_label(texto);
    gtk_widget_set_can_focus(b, FALSE);
    if (cb) g_signal_connect(b, "clicked", cb, datos);
    return b;
}

static GtkWidget *crearTexto(GtkWidget **outTV, int altoMin)
{
    GtkWidget *sw = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_size_request(sw, -1, altoMin);

    GtkWidget *tv = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_NONE);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(tv), 6);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(tv), 6);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(tv), 4);
    gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(tv), 4);
    gtk_container_add(GTK_CONTAINER(sw), tv);
    *outTV = tv;
    return sw;
}

static void mostrarAlerta(const char *titulo, const std::string &mensaje)
{
    GtkWidget *d = gtk_message_dialog_new(g_app && g_app->ventana ? GTK_WINDOW(g_app->ventana) : nullptr,
                                           GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING,
                                           GTK_BUTTONS_OK, "%s", titulo);
    gtk_window_set_title(GTK_WINDOW(d), "TapePreserve");
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", mensaje.c_str());
    gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
}

static void establecerEstadoUI(const std::string &texto, const char *clase)
{
    if (!g_app || !g_app->lblEstado) return;
    ponerTexto(g_app->lblEstado, texto);
    cambiarColorEstado(g_app->lblEstado, clase);
}

// Mensaje que el temporizador no debe sobrescribir mientras siga en la misma fase.
static void establecerEstadoTemporal(const std::string &texto, const char *clase, int ms)
{
    establecerEstadoUI(texto, clase);
    if (!g_app) return;
    g_app->estadoTemporalHasta = g_get_monotonic_time() + (gint64)ms * 1000;
    g_app->estadoTemporalFase = g_motor ? g_motor->estado().fase : std::string();
}


// ---------------------------------------------------------------------------
// Vista previa: fotograma RGBA recibido en un hilo de ffmpeg
// ---------------------------------------------------------------------------
static gboolean mostrarFrameIdle(gpointer)
{
    if (!g_app) return G_SOURCE_REMOVE;
    std::shared_ptr<FrameVista> f;
    {
        std::lock_guard<std::mutex> lk(g_app->vistaMtx);
        f = g_app->vistaUltima;
        g_app->vistaUltima.reset();
        g_app->vistaIdleProgramado = false;
    }
    if (g_app->vistaImagen && f && f->ancho > 0 && f->alto > 0 &&
        f->datos.size() >= (size_t)f->ancho * (size_t)f->alto * 3)
    {
        GdkPixbuf *pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, f->ancho, f->alto);
        if (pb)
        {
            guchar *pix = gdk_pixbuf_get_pixels(pb);
            const int fila = gdk_pixbuf_get_rowstride(pb);
            const int anchoBytes = f->ancho * 3;
            for (int y = 0; y < f->alto; y++)
            {
                memcpy(pix + (size_t)y * (size_t)fila,
                       f->datos.data() + (size_t)y * (size_t)anchoBytes,
                       (size_t)anchoBytes);
            }
            gtk_image_set_from_pixbuf(GTK_IMAGE(g_app->vistaImagen), pb);
            g_object_unref(pb);
            gtk_widget_hide(g_app->lblSinSenal);
        }
    }
    return G_SOURCE_REMOVE;
}

// ---------------------------------------------------------------------------
// Escape de texto para descripción de escenas (misma tabla que en macOS)
// ---------------------------------------------------------------------------
static std::string tablaEscenas(const std::vector<tp::Escena> &escenas)
{
    if (escenas.empty()) return "Sin escenas todavía.";
    std::string t;
    t += " #  ARCHIVO                          FECHA/HORA GRABACIÓN   DURACIÓN   TAMAÑO        CAUSA DEL CORTE\n";
    t += "--- -------------------------------- ---------------------- ---------- ------------- ----------------------------\n";
    char buf[1024];
    for (size_t i = 0; i < escenas.size(); i++)
    {
        const tp::Escena &e = escenas[i];
        const std::string fecha = e.fecha_hora_grabacion.empty() ? "—" : e.fecha_hora_grabacion;
        snprintf(buf, sizeof(buf), "%2d %-32s %-22s %8.1f s %12s  %s\n",
                 e.numero, e.archivo.c_str(), fecha.c_str(), e.duracion_s,
                 tp::humanSize(e.bytes).c_str(), tp::causaCorteHumana(e.causa_corte).c_str());
        t += buf;
    }
    return t;
}

// ---------------------------------------------------------------------------
// Callbacks de red / redivisión / vista previa
// ---------------------------------------------------------------------------
static gboolean aplicarInfoIdle(gpointer p)
{
    InfoResultado *r = static_cast<InfoResultado *>(p);
    g_consultando.store(false);
    if (!g_app || !g_motor)
    {
        delete r;
        return G_SOURCE_REMOVE;
    }
    if (g_motor->ocupado())
    {
        delete r;
        return G_SOURCE_REMOVE;
    }

    if (!r->ok)
    {
        g_app->guidSeleccionado = 0;
        g_app->formatoCamara = tp::FORMATO_AUTO;
        ponerTexto(g_app->lblCamara, "Sin cámara");
        ponerTexto(g_app->lblFabricante, "Conecta la cámara FireWire y enciéndela en modo VTR/PLAY");
        ponerTexto(g_app->lblFormatoCam, "Formato: —");
        cambiarColorEstado(g_app->lblFormatoCam, "atenuado");
        ponerTexto(g_app->lblEstadoCam, "Desconectada");
        cambiarColorEstado(g_app->lblEstadoCam, "atenuado");
        delete r;
        return G_SOURCE_REMOVE;
    }

    const tp::InfoDispositivo &info = r->info;
    g_app->guidSeleccionado = info.guid;
    g_app->formatoCamara = info.formato_actual;
    ponerTexto(g_app->lblCamara, info.nombre);
    {
        std::string linea = info.fabricante;
        if (!info.ruta_dispositivo.empty()) linea += " · " + info.ruta_dispositivo;
        char b[96];
        snprintf(b, sizeof(b), " · 0x%016llX", (unsigned long long)info.guid);
        linea += b;
        ponerTexto(g_app->lblFabricante, linea);
    }
    if (info.formato_actual == tp::FORMATO_DV)
    {
        ponerTexto(g_app->lblFormatoCam, "Formato: DV / Digital8");
        cambiarColorEstado(g_app->lblFormatoCam, "acento");
    }
    else if (info.formato_actual == tp::FORMATO_HDV)
    {
        ponerTexto(g_app->lblFormatoCam, "Formato: HDV");
        cambiarColorEstado(g_app->lblFormatoCam, "acento");
    }
    else
    {
        std::string f = "Formato: sin detectar";
        if (!info.formato_capacidad.empty() && info.formato_capacidad != "DV/HDV")
            f = "Formato: " + info.formato_capacidad;
        ponerTexto(g_app->lblFormatoCam, f);
        cambiarColorEstado(g_app->lblFormatoCam, "atenuado");
    }

    if (info.info_ok)
    {
        std::string estadoCam = info.estado_transporte;
        if (!info.timecode.empty() && info.timecode != "--:--:--:--")
            estadoCam += " · TC " + info.timecode;
        ponerTexto(g_app->lblEstadoCam, estadoCam);
        cambiarColorEstado(g_app->lblEstadoCam, "bueno");
    }
    else
    {
        ponerTexto(g_app->lblEstadoCam, info.detalle.empty() ? "Cámara ocupada" : info.detalle);
        cambiarColorEstado(g_app->lblEstadoCam, "aviso");
    }
    delete r;
    return G_SOURCE_REMOVE;
}

static void consultarDispositivoAsync()
{
    if (!g_motor || g_motor->ocupado() || g_consultando.load()) return;
    g_consultando.store(true);
    std::thread([]()
    {
        InfoResultado *r = new InfoResultado();
        r->ok = g_motor->consultar_dispositivo(0, &r->info, &r->error);
        g_idle_add(aplicarInfoIdle, r);
    }).detach();
}

static gboolean consultaInicial(gpointer) { consultarDispositivoAsync(); return G_SOURCE_REMOVE; }
static gboolean consultaDiferida(gpointer) { consultarDispositivoAsync(); return G_SOURCE_REMOVE; }

// Mantiene activo el monitor en vivo (dvgrab pasivo -> ffmpeg) cuando no hay
// captura en curso. No envía órdenes AV/C: en modo cámara se ve el directo y
// en modo VTR se ve la cinta cuando el usuario pulsa Reproducir o rebobina.
static void asegurarMonitor()
{
    if (!g_motor || !g_app) return;
    if (enSimulacion()) return;
    if (g_motor->ocupado() || g_consultando.load()) return;

    if (g_app->guidSeleccionado == 0)
    {
        if (g_motor->monitor_activo()) g_motor->detener_monitor_en_vivo();
        g_app->monitorActivo = false;
        return;
    }

    tp::Formato formato = tp::FORMATO_AUTO;
    if (g_app->formatoSeleccionado == 1) formato = tp::FORMATO_DV;
    else if (g_app->formatoSeleccionado == 2) formato = tp::FORMATO_HDV;
    else formato = g_app->formatoCamara;
    if (formato == tp::FORMATO_AUTO)
    {
        if (g_motor->monitor_activo()) g_motor->detener_monitor_en_vivo();
        g_app->monitorActivo = false;
        return;
    }

    const bool activo = g_motor->monitor_activo();
    if (activo && g_app->monitorActivo &&
        g_app->monitorGuid == g_app->guidSeleccionado &&
        g_app->monitorFormato == formato)
        return;

    const gint64 ahora = g_get_monotonic_time();
    if (!activo && g_app->monitorActivo)
    {
        // El monitor terminó por su cuenta (cámara desconectada o error).
        g_app->monitorActivo = false;
        g_app->monitorReintentoHasta = ahora + 3 * G_USEC_PER_SEC;
        limpiarVista("SIN SEÑAL\nReconecta la cámara o pulsa Reproducir.");
        return;
    }
    if (!activo && ahora < g_app->monitorReintentoHasta) return;

    if (activo) g_motor->detener_monitor_en_vivo();
    limpiarVista("SIN SEÑAL\nEn directo: pulsa Reproducir o usa el modo cámara.");

    std::string err;
    if (g_motor->iniciar_monitor_en_vivo(g_app->guidSeleccionado, formato,
                                          tp::VistaPrevia::buscarFfmpeg(), &err))
    {
        g_app->monitorActivo = true;
        g_app->monitorGuid = g_app->guidSeleccionado;
        g_app->monitorFormato = formato;
        g_app->monitorReintentoHasta = 0;
    }
    else
    {
        g_app->monitorActivo = false;
        g_app->monitorReintentoHasta = ahora + 3 * G_USEC_PER_SEC;
        establecerEstadoTemporal("Monitor en vivo no disponible: " + err, "aviso", 3000);
    }
}

static gboolean temporizadorDispositivo(gpointer)
{
    if (g_motor && !g_motor->ocupado() && !g_consultando.load())
        consultarDispositivoAsync();
    return G_SOURCE_CONTINUE;
}

static void onTransporte(GtkButton *b, gpointer datos)
{
    (void)b;
    if (!g_motor) return;
    if (g_consultando.load())
    {
        establecerEstadoTemporal("Detectando cámara… espera un momento.", "aviso", 1500);
        return;
    }
    const int tag = GPOINTER_TO_INT(datos);

    tp::EstadoMotor e = g_motor->estado();
    if (e.fase == "capturando")
    {
        if (tag == 3)
        {
            if (e.pausado) g_motor->reanudar(); else g_motor->pausar();
        }
        else
        {
            establecerEstadoTemporal("Durante la captura usa Pausa o Detener.", "aviso", 1500);
        }
        return;
    }
    if (g_motor->ocupado()) return;

    const char *comandos[] = { "rebobinar", "atras", "parar", "pausa", "play", "adelantar" };
    const char *nombres[]  = { "Rebobinar", "Atrás", "Parar", "Pausa", "Reproducir", "Adelantar" };
    if (tag < 0 || tag > 5) return;

    std::string err;
    if (g_motor->comando_transporte(comandos[tag], g_app->guidSeleccionado, &err))
    {
        std::string msg = std::string("Comando «") + nombres[tag] + "» enviado.";
        establecerEstadoTemporal(msg, "atenuado", 1500);
        g_timeout_add(1200, consultaDiferida, nullptr);
    }
    else
    {
        establecerEstadoTemporal("No se pudo: " + err, "peligro", 4000);
    }
}

static void onElegirCarpeta(GtkButton *, gpointer)
{
    if (g_motor && g_motor->ocupado()) return;
    GtkWidget *d = gtk_file_chooser_dialog_new("Elegir carpeta de destino",
                                                GTK_WINDOW(g_app->ventana),
                                                GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER,
                                                "Cancelar", GTK_RESPONSE_CANCEL,
                                                "Elegir", GTK_RESPONSE_ACCEPT,
                                                NULL);
    gtk_window_set_modal(GTK_WINDOW(d), TRUE);
    if (tp::existeDirectorio(g_app->carpetaDestino))
        gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(d), g_app->carpetaDestino.c_str());
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT)
    {
        gchar *fn = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d));
        if (fn)
        {
            g_app->carpetaDestino = fn;
            g_free(fn);
            ponerTexto(g_app->lblCarpeta, g_app->carpetaDestino);
            gtk_widget_set_tooltip_text(g_app->lblCarpeta, g_app->carpetaDestino.c_str());
        }
    }
    gtk_widget_destroy(d);
}

static void onCambiarFormato(GtkButton *, gpointer)
{
    if (g_motor && g_motor->ocupado()) return;
    g_app->formatoSeleccionado = (g_app->formatoSeleccionado + 1) % 3;
    const char *t = g_app->formatoSeleccionado == 0 ? "Formato: Automático"
                   : g_app->formatoSeleccionado == 1 ? "Formato: DV / Digital8"
                   : "Formato: HDV";
    gtk_button_set_label(GTK_BUTTON(g_app->btnFormato), t);
    // Reiniciar el monitor con el formato elegido en el siguiente ciclo de UI.
    if (g_motor && g_motor->monitor_activo()) g_motor->detener_monitor_en_vivo();
    g_app->monitorActivo = false;
    g_app->monitorReintentoHasta = 0;
    limpiarVista("SIN SEÑAL\nEn directo: pulsa Reproducir o usa el modo cámara.");
}

static void onAbrirCarpeta(GtkButton *, gpointer)
{
    std::string ruta = g_app->carpetaDestino;
    if (g_motor)
    {
        tp::EstadoMotor e = g_motor->estado();
        if (!e.carpeta_cinta.empty()) ruta = e.carpeta_cinta;
    }
    if (!tp::existeDirectorio(ruta))
    {
        establecerEstadoTemporal("La carpeta todavía no existe.", "aviso", 2500);
        return;
    }
    // Se abre con xdg-open y con stdout/stderr a /dev/null para que los mensajes
    // de Nemo/Samba no ensucien la terminal desde la que se lanzó la app.
    gchar *argv[] = { (gchar *)"xdg-open", (gchar *)ruta.c_str(), nullptr };
    GError *err = nullptr;
    if (!g_spawn_async(nullptr, argv, nullptr,
                        (GSpawnFlags)(G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL | G_SPAWN_SEARCH_PATH),
                        nullptr, nullptr, nullptr, &err))
    {
        if (err) g_error_free(err);
        gchar *uri = g_filename_to_uri(ruta.c_str(), nullptr, nullptr);
        if (uri)
        {
            g_app_info_launch_default_for_uri(uri, nullptr, nullptr);
            g_free(uri);
        }
    }
}

static void onRedividir(GtkButton *, gpointer)
{
    if (!g_motor || g_motor->ocupado()) return;
    if (g_consultando.load())
    {
        establecerEstadoTemporal("Detectando cámara… espera un momento.", "aviso", 1500);
        return;
    }

    tp::EstadoMotor e = g_motor->estado();
    std::string maestro = e.ruta_maestro;
    std::string carpeta = e.carpeta_cinta;
    tp::Formato formato = e.formato;

    if (maestro.empty() || !tp::existeArchivo(maestro))
    {
        GtkWidget *d = gtk_file_chooser_dialog_new("Elegir maestro (.dv, .m2t o .ts)",
                                                    GTK_WINDOW(g_app->ventana),
                                                    GTK_FILE_CHOOSER_ACTION_OPEN,
                                                    "Cancelar", GTK_RESPONSE_CANCEL,
                                                    "Elegir maestro", GTK_RESPONSE_ACCEPT,
                                                    NULL);
        gtk_window_set_modal(GTK_WINDOW(d), TRUE);
        GtkFileFilter *filtro = gtk_file_filter_new();
        gtk_file_filter_set_name(filtro, "Maestros de vídeo (*.dv, *.m2t, *.ts)");
        gtk_file_filter_add_pattern(filtro, "*.dv");
        gtk_file_filter_add_pattern(filtro, "*.m2t");
        gtk_file_filter_add_pattern(filtro, "*.ts");
        gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(d), filtro);

        int resp = gtk_dialog_run(GTK_DIALOG(d));
        gchar *fn = (resp == GTK_RESPONSE_ACCEPT) ? gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d)) : nullptr;
        gtk_widget_destroy(d);
        if (!fn) return;
        maestro = fn;
        g_free(fn);

        formato = tp::formatoPorExtension(maestro);
        if (formato == tp::FORMATO_AUTO)
        {
            mostrarAlerta("Formato no reconocido", "El archivo debe terminar en .dv, .m2t o .ts para saber si es DV o HDV.");
            return;
        }
        std::string dir = tp::dirnameDe(maestro);
        carpeta = (tp::basenameDe(dir) == "maestro") ? tp::dirnameDe(dir) : dir;
    }
    if (carpeta.empty()) carpeta = tp::dirnameDe(maestro);

    std::string err;
    if (!g_motor->iniciar_redivision(maestro, formato, carpeta, tp::OpcionesDivision(), &err))
    {
        mostrarAlerta("No se pudo volver a dividir", err);
        return;
    }
    g_app->ultimoRegistro.clear();
    g_app->firmaEscenas.clear();
    ponerTextoVista(g_app->tvRegistro, "");
    ponerTextoVista(g_app->tvEscenas, "Procesando…");
    g_app->monitorActivo = false;
    establecerEstadoTemporal("Procesando escenas e informe…", "aviso", 1000);
}

static void onCapturar(GtkButton *, gpointer)
{
    if (!g_motor) return;
    if (g_motor->ocupado())
    {
        tp::EstadoMotor e = g_motor->estado();
        if (e.fase == "capturando")
        {
            g_motor->detener_captura();
            establecerEstadoTemporal("Deteniendo captura y cerrando archivo…", "aviso", 20000);
        }
        return;
    }
    if (g_consultando.load())
    {
        establecerEstadoTemporal("Detectando cámara… espera un momento.", "aviso", 1500);
        return;
    }

    std::string etiqueta = gtk_entry_get_text(GTK_ENTRY(g_app->campoEtiqueta));
    while (!etiqueta.empty() && (etiqueta.front() == ' ' || etiqueta.front() == '\t')) etiqueta.erase(etiqueta.begin());
    while (!etiqueta.empty() && (etiqueta.back() == ' ' || etiqueta.back() == '\t')) etiqueta.pop_back();
    if (etiqueta.empty()) etiqueta = "Cinta";

    // Aviso previo de espacio libre antes de empezar.
    {
        unsigned long long libre = 0;
        if (tp::libreEnRuta(g_app->carpetaDestino, &libre, nullptr))
        {
            if (libre < (unsigned long long)(1024ULL * 1024 * 1024))
            {
                mostrarAlerta("Sin espacio suficiente",
                               "Solo hay " + tp::humanSize(libre) + " libres en la carpeta de destino. Se necesita al menos 1 GB.");
                return;
            }
            // Entre 1 GB y 15 GB se avisa en el registro (lo hace el motor) pero no se
            // bloquea la interfaz con un diálogo modal antes de capturar.
        }
    }

    std::string errDir;
    if (!tp::crearDirectorios(g_app->carpetaDestino, &errDir))
    {
        mostrarAlerta("No se pudo crear la carpeta", errDir);
        return;
    }

    tp::OpcionesMotor op;
    op.guid = g_app->guidSeleccionado;
    op.puerto_firewire = -1;   // detectar la cámara en cualquier /dev/fw*
    op.formato = (tp::Formato)g_app->formatoSeleccionado;
    op.etiqueta = etiqueta;
    op.destino = g_app->carpetaDestino;
    op.duracion_max_s = 0;
    op.eot_timeout_ms = 0;
    op.control = true;
    op.vista_previa = true;
    op.ruta_ffmpeg = tp::VistaPrevia::buscarFfmpeg();
    op.division = tp::OpcionesDivision();

    g_app->ultimoRegistro.clear();
    g_app->firmaEscenas.clear();
    ponerTextoVista(g_app->tvRegistro, "");
    ponerTextoVista(g_app->tvEscenas, "Capturando…");
    limpiarVista("SIN SEÑAL\nEsperando señal de vídeo…");
    g_app->monitorActivo = false;

    std::string err;
    if (!g_motor->iniciar_captura(op, &err))
    {
        mostrarAlerta("No se pudo iniciar la captura", err);
        return;
    }
    establecerEstadoUI("Capturando…", "acento");
}

static gboolean onCerrarVentana(GtkWidget *, GdkEvent *, gpointer)
{
    if (g_motor && g_motor->ocupado())
    {
        mostrarAlerta("Captura en curso", "Detén la captura antes de cerrar TapePreserve. El archivo maestro se cerrará de forma segura cuando la detengas.");
        return TRUE;
    }
    return FALSE;
}

// ---------------------------------------------------------------------------
// Bucle de actualización de la UI (200 ms)
// ---------------------------------------------------------------------------
static void ponerSensible(GtkWidget *w, bool activo)
{
    if (w) gtk_widget_set_sensitive(w, activo ? TRUE : FALSE);
}

static gboolean timerUI(gpointer)
{
    if (!g_motor || !g_app) return G_SOURCE_CONTINUE;
    tp::EstadoMotor e = g_motor->estado();

    // Registro incremental
    if (e.registro.size() < g_app->ultimoRegistro.size() ||
        e.registro.compare(0, g_app->ultimoRegistro.size(), g_app->ultimoRegistro) != 0)
    {
        g_app->ultimoRegistro.clear();
        ponerTextoVista(g_app->tvRegistro, "");
    }
    if (e.registro.size() > g_app->ultimoRegistro.size())
    {
        std::string delta = e.registro.substr(g_app->ultimoRegistro.size());
        g_app->ultimoRegistro = e.registro;
        anexarTextoVista(g_app->tvRegistro, delta);
    }

    const bool capturando = (e.fase == "capturando");
    const bool procesando = (e.fase == "procesando");

    // Tira LCD. En modo monitor (sin capturar) el flujo TS que se ve en vivo no
    // se escribe en disco: se muestra «EN VIVO» en lugar de un tamaño creciente.
    // Durante la captura se muestra el tamaño legible y los bytes exactos.
    ponerTexto(g_app->lblTimecode, e.timecode.empty() ? "--:--:--:--" : e.timecode);
    ponerTexto(g_app->lblFecha, e.fecha_hora.empty() ? "—" : e.fecha_hora);
    ponerTexto(g_app->lblDuracion, tp::duracionHMS(e.duracion_s));
    if (capturando || procesando || (!g_app->monitorActivo && e.bytes > 0))
    {
        const std::string tam = tp::humanSize(e.bytes) + "\n" +
                                 std::to_string((unsigned long long)e.bytes) + " bytes";
        ponerTexto(g_app->lblTamano, tam);
    }
    else if (g_app->monitorActivo)
    {
        ponerTexto(g_app->lblTamano, "EN VIVO");
    }
    else
    {
        ponerTexto(g_app->lblTamano, "—");
    }
    ponerTexto(g_app->lblLibre, e.libre_ok ? tp::humanSize(e.libre_bytes) : "—");
    {
        unsigned long long errs = e.cc_errors + e.dropped + e.wrong_mode;
        char b[32];
        snprintf(b, sizeof(b), "%llu", errs);
        ponerTexto(g_app->lblErrores, b);
        cambiarColorEstado(g_app->lblErrores, errs > 0 ? "aviso" : "bueno");
    }

    // Panel CÁMARA: durante la captura muestra el estado y el timecode en vivo en
    // lugar de la última consulta AV/C en reposo.
    if (capturando)
    {
        const std::string tc = e.timecode.empty() ? "--:--:--:--" : e.timecode;
        ponerTexto(g_app->lblEstadoCam, std::string(e.pausado ? "En pausa" : "Capturando") + " · TC " + tc);
        cambiarColorEstado(g_app->lblEstadoCam, e.pausado ? "aviso" : "bueno");
        g_app->estadoCamEnCaptura = true;
    }
    else if (procesando)
    {
        ponerTexto(g_app->lblEstadoCam, "Procesando captura…");
        cambiarColorEstado(g_app->lblEstadoCam, "aviso");
        g_app->estadoCamEnCaptura = true;
    }
    else if (g_app->estadoCamEnCaptura)
    {
        g_app->estadoCamEnCaptura = false;
        ponerTexto(g_app->lblEstadoCam, "Detenida");
        cambiarColorEstado(g_app->lblEstadoCam, "atenuado");
    }

    // Solo se re-estilizan los botones cuando cambia el estado, para no cargar la CPU.
    const std::string claveBotones = e.fase + "|" + (e.pausado ? "1" : "0");
    if (claveBotones != g_app->claveBotones)
    {
        g_app->claveBotones = claveBotones;
        if (capturando)
        {
            gtk_button_set_label(GTK_BUTTON(g_app->btnCapturar), "■ DETENER CAPTURA");
            ponerClase(g_app->btnCapturar, "btn-primario", false);
            ponerClase(g_app->btnCapturar, "btn-peligro", true);
            ponerSensible(g_app->btnCapturar, true);
            gtk_button_set_label(GTK_BUTTON(g_app->btnPausa), e.pausado ? "Reanudar" : "Pausa");
            ponerSensible(g_app->btnPausa, true);
            ponerSensible(g_app->btnRebobinar, false);
            ponerSensible(g_app->btnAtras, false);
            ponerSensible(g_app->btnParar, false);
            ponerSensible(g_app->btnPlay, false);
            ponerSensible(g_app->btnAdelantar, false);
            ponerSensible(g_app->btnElegir, false);
            ponerSensible(g_app->btnFormato, false);
            ponerSensible(g_app->btnRedividir, false);
            ponerSensible(g_app->campoEtiqueta, false);
            ponerSensible(g_app->btnAbrir, false);
        }
        else if (procesando)
        {
            gtk_button_set_label(GTK_BUTTON(g_app->btnCapturar), "PROCESANDO…");
            ponerClase(g_app->btnCapturar, "btn-primario", false);
            ponerClase(g_app->btnCapturar, "btn-peligro", false);
            ponerSensible(g_app->btnCapturar, false);
            ponerSensible(g_app->btnPausa, false);
            ponerSensible(g_app->btnRebobinar, false);
            ponerSensible(g_app->btnAtras, false);
            ponerSensible(g_app->btnParar, false);
            ponerSensible(g_app->btnPlay, false);
            ponerSensible(g_app->btnAdelantar, false);
            ponerSensible(g_app->btnElegir, false);
            ponerSensible(g_app->btnFormato, false);
            ponerSensible(g_app->btnRedividir, false);
            ponerSensible(g_app->campoEtiqueta, false);
            ponerSensible(g_app->btnAbrir, false);
        }
        else
        {
            gtk_button_set_label(GTK_BUTTON(g_app->btnCapturar), "● CAPTURAR CINTA");
            ponerClase(g_app->btnCapturar, "btn-primario", true);
            ponerClase(g_app->btnCapturar, "btn-peligro", false);
            ponerSensible(g_app->btnCapturar, true);
            gtk_button_set_label(GTK_BUTTON(g_app->btnPausa), "Pausa");
            ponerSensible(g_app->btnPausa, true);
            ponerSensible(g_app->btnRebobinar, true);
            ponerSensible(g_app->btnAtras, true);
            ponerSensible(g_app->btnParar, true);
            ponerSensible(g_app->btnPlay, true);
            ponerSensible(g_app->btnAdelantar, true);
            ponerSensible(g_app->btnElegir, true);
            ponerSensible(g_app->btnFormato, true);
            ponerSensible(g_app->btnRedividir, true);
            ponerSensible(g_app->campoEtiqueta, true);
            ponerSensible(g_app->btnAbrir, true);
        }

    }

    // Estado de la cabecera. Los mensajes temporales (p. ej. «Deteniendo captura…»)
    // no se sobrescriben hasta que caducan o cambia la fase.
    const bool estadoTemporalVigente =
        g_get_monotonic_time() < g_app->estadoTemporalHasta && e.fase == g_app->estadoTemporalFase;
    if (!estadoTemporalVigente)
    {
        if (capturando)
        {
            if (e.pausado) establecerEstadoUI("Captura en pausa", "aviso");
            else
            {
                char b[96];
                snprintf(b, sizeof(b), "Capturando… %.1f MB/s", e.velocidad_mb_s);
                establecerEstadoUI(b, "acento");
            }
        }
        else if (procesando)
        {
            establecerEstadoUI("Procesando escenas e informe…", "aviso");
        }
        else if (e.fase == "error")
        {
            establecerEstadoUI("ERROR: " + e.mensaje, "peligro");
        }
        else if (e.fase == "terminado")
        {
            establecerEstadoUI("Listo: captura y división terminadas.", "bueno");
        }
        else
        {
            establecerEstadoUI("Listo.", "atenuado");
        }
    }

    // Los errores asíncronos se muestran en la cabecera y en el registro, nunca con
    // un diálogo modal desde el temporizador: así la ventana y el botón Detener
    // siguen respondiendo siempre.
    g_app->ultimaFase = e.fase;

    // Escenas
    std::string firma = std::to_string(e.escenas.size()) + "|" + e.ruta_informe_txt + "|" + e.resumen;
    if (firma != g_app->firmaEscenas)
    {
        g_app->firmaEscenas = firma;
        ponerTextoVista(g_app->tvEscenas, tablaEscenas(e.escenas));
    }

    // Si no hay captura en curso, mantener la vista previa en vivo (modo cámara
    // o reproducción de cinta) como un segundo monitor.
    asegurarMonitor();

    return G_SOURCE_CONTINUE;
}

// ---------------------------------------------------------------------------
// Construcción de la interfaz
// ---------------------------------------------------------------------------
static GtkWidget *crearFilaLcd(const char *titulo, GtkWidget **outValor, bool esTimecode)
{
    GtkWidget *caja = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(caja, TRUE);
    GtkWidget *t = gtk_label_new(titulo);
    gtk_label_set_xalign(GTK_LABEL(t), 0.0f);
    agregarClase(t, "lcd-titulo");
    GtkWidget *v = gtk_label_new(esTimecode ? "--:--:--:--" : "—");
    gtk_label_set_xalign(GTK_LABEL(v), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(v), PANGO_ELLIPSIZE_END);
    agregarClase(v, esTimecode ? "lcd-tc" : "lcd-valor");
    gtk_box_pack_start(GTK_BOX(caja), t, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(caja), v, FALSE, FALSE, 0);
    *outValor = v;
    return caja;
}

static const char *kCss = R"CSS(
window { background-color: #111214; }
label { color: #e8e9e6; }
.micro { color: #b5b6be; font-family: "Menlo", "DejaVu Sans Mono", monospace; font-size: 9px; }
.titulo { color: #39ff88; font-size: 19px; font-weight: 700; }
.subtitulo { color: #b5b6be; font-family: "Menlo", "DejaVu Sans Mono", monospace; font-size: 9px; }
.estado { color: #b5b6be; font-size: 11px; }
.valor { color: #e8e9e6; font-size: 12px; font-weight: 500; }
.atenuado { color: #b5b6be; font-size: 10px; }
.tenue { color: #b5b6be; font-size: 11px; }
.acento { color: #39ff88; font-family: "Menlo", "DejaVu Sans Mono", monospace; font-size: 10px; }
.bueno { color: #39ff88; }
.aviso { color: #ffbf68; }
.peligro { color: #ff7887; }
.violeta { color: #b49aff; }
.panel { background-color: #191a1d; border: 1px solid #303236; border-radius: 8px; padding: 10px; }
.pocillo { background-color: #0b0b0c; border: 1px solid #303236; border-radius: 8px; padding: 8px; }
.lcd { background-color: #0b0b0c; border: 1px solid #303236; border-radius: 8px; padding: 6px 10px; }
.lcd-titulo { color: #b5b6be; font-family: "Menlo", "DejaVu Sans Mono", monospace; font-size: 8px; }
.lcd-valor { color: #e8e9e6; font-family: "Menlo", "DejaVu Sans Mono", monospace; font-size: 11px; }
.lcd-tc { color: #39ff88; font-family: "Menlo", "DejaVu Sans Mono", monospace; font-size: 14px; font-weight: 700; }
button { background-image: none; box-shadow: none; text-shadow: none; background-color: #24262a; color: #e8e9e6; border: 1px solid #303236; border-radius: 6px; padding: 5px 8px; font-size: 11px; font-weight: 500; }
button:hover { background-color: #33363b; }
button:disabled { color: #6b6c72; background-color: #1b1c1f; border-color: #24262a; }
.btn-primario { background-color: #39ff88; color: #111214; border-color: #39ff88; font-weight: 700; }
.btn-primario:hover { background-color: #39ff88; }
.btn-peligro { background-color: #ff7887; color: #111214; border-color: #ff7887; font-weight: 700; }
.btn-peligro:hover { background-color: #ff7887; }
entry { background-color: #24262a; color: #e8e9e6; border: 1px solid #303236; border-radius: 6px; padding: 4px 6px; }
textview, textview text { background-color: #191a1d; color: #b5b6be; font-family: "Menlo", "DejaVu Sans Mono", monospace; font-size: 10px; }
scrolledwindow { border: none; }
)CSS";

static void crearInterfaz()
{
    g_app->carpetaDestino = std::string(g_get_home_dir()) + "/TapePreserve";

    g_app->ventana = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(g_app->ventana), "TapePreserve");
    gtk_window_set_default_size(GTK_WINDOW(g_app->ventana), 1180, 760);
    gtk_widget_set_size_request(g_app->ventana, 1000, 680);
    gtk_window_set_position(GTK_WINDOW(g_app->ventana), GTK_WIN_POS_CENTER);
    g_signal_connect(g_app->ventana, "delete-event", G_CALLBACK(onCerrarVentana), nullptr);
    g_signal_connect(g_app->ventana, "destroy", G_CALLBACK(gtk_main_quit), nullptr);

    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, kCss, -1, nullptr);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *raiz = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_container_set_border_width(GTK_CONTAINER(raiz), 16);
    gtk_container_add(GTK_CONTAINER(g_app->ventana), raiz);

    // ---- Cabecera ----
    GtkWidget *cab = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
    GtkWidget *titulo = gtk_label_new("TAPEPRESERVE");
    gtk_label_set_xalign(GTK_LABEL(titulo), 0.0f);
    agregarClase(titulo, "titulo");
    GtkWidget *sub = gtk_label_new("CAPTURA Y PRESERVACIÓN · DV / DIGITAL8 / HDV");
    gtk_label_set_xalign(GTK_LABEL(sub), 0.0f);
    agregarClase(sub, "subtitulo");
    g_app->lblEstado = gtk_label_new("Listo.");
    gtk_label_set_xalign(GTK_LABEL(g_app->lblEstado), 1.0f);
    gtk_label_set_ellipsize(GTK_LABEL(g_app->lblEstado), PANGO_ELLIPSIZE_END);
    agregarClase(g_app->lblEstado, "estado");
    gtk_box_pack_start(GTK_BOX(cab), titulo, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(cab), sub, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(cab), g_app->lblEstado, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(raiz), cab, FALSE, FALSE, 0);

    // ---- Cuerpo: dos columnas ----
    GtkWidget *cuerpo = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_box_pack_start(GTK_BOX(raiz), cuerpo, TRUE, TRUE, 0);

    GtkWidget *izq = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_size_request(izq, 300, -1);
    gtk_box_pack_start(GTK_BOX(cuerpo), izq, FALSE, FALSE, 0);

    // ---- Panel CÁMARA ----
    GtkWidget *pcam = panel();
    gtk_box_pack_start(GTK_BOX(pcam), micro("CÁMARA"), FALSE, FALSE, 0);
    g_app->lblCamara = etiqueta("Buscando cámara…", "valor");
    g_app->lblFabricante = etiqueta("—", "atenuado");
    gtk_label_set_ellipsize(GTK_LABEL(g_app->lblFabricante), PANGO_ELLIPSIZE_END);
    g_app->lblFormatoCam = etiqueta("Formato: —", "acento");
    g_app->lblEstadoCam = etiqueta("Desconectada", "tenue");
    gtk_label_set_ellipsize(GTK_LABEL(g_app->lblEstadoCam), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(pcam), g_app->lblCamara, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(pcam), g_app->lblFabricante, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(pcam), g_app->lblFormatoCam, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(pcam), g_app->lblEstadoCam, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(izq), pcam, FALSE, FALSE, 0);

    // ---- Panel TRANSPORTE ----
    GtkWidget *ptrans = panel();
    gtk_box_pack_start(GTK_BOX(ptrans), micro("TRANSPORTE"), FALSE, FALSE, 0);
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 6);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    const char *tTrans[] = { "Rebobinar", "Atrás", "Parar", "Pausa", "Reproducir", "Adelantar" };
    GtkWidget *bTrans[6];
    for (int i = 0; i < 6; i++)
    {
        bTrans[i] = boton(tTrans[i], G_CALLBACK(onTransporte), GINT_TO_POINTER(i));
        gtk_widget_set_size_request(bTrans[i], 80, 28);
        gtk_grid_attach(GTK_GRID(grid), bTrans[i], i % 3, i / 3, 1, 1);
    }
    g_app->btnRebobinar = bTrans[0];
    g_app->btnAtras = bTrans[1];
    g_app->btnParar = bTrans[2];
    g_app->btnPausa = bTrans[3];
    g_app->btnPlay = bTrans[4];
    g_app->btnAdelantar = bTrans[5];
    gtk_box_pack_start(GTK_BOX(ptrans), grid, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(izq), ptrans, FALSE, FALSE, 0);

    // ---- Panel CINTA ----
    GtkWidget *pcinta = panel();
    gtk_box_pack_start(GTK_BOX(pcinta), micro("CINTA"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(pcinta), micro("ETIQUETA DE LA CINTA"), FALSE, FALSE, 0);
    g_app->campoEtiqueta = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(g_app->campoEtiqueta), "Cinta");
    gtk_entry_set_max_length(GTK_ENTRY(g_app->campoEtiqueta), 60);
    gtk_box_pack_start(GTK_BOX(pcinta), g_app->campoEtiqueta, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(pcinta), micro("CARPETA DE DESTINO"), FALSE, FALSE, 0);
    GtkWidget *filaDest = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    g_app->lblCarpeta = etiqueta(g_app->carpetaDestino.c_str(), "atenuado");
    gtk_label_set_ellipsize(GTK_LABEL(g_app->lblCarpeta), PANGO_ELLIPSIZE_MIDDLE);
    gtk_widget_set_hexpand(g_app->lblCarpeta, TRUE);
    gtk_widget_set_tooltip_text(g_app->lblCarpeta, g_app->carpetaDestino.c_str());
    g_app->btnElegir = boton("Elegir…", G_CALLBACK(onElegirCarpeta), nullptr);
    gtk_box_pack_start(GTK_BOX(filaDest), g_app->lblCarpeta, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(filaDest), g_app->btnElegir, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(pcinta), filaDest, FALSE, FALSE, 0);

    g_app->btnFormato = boton("Formato: Automático", G_CALLBACK(onCambiarFormato), nullptr);
    gtk_box_pack_start(GTK_BOX(pcinta), g_app->btnFormato, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(pcinta), gtk_label_new(""), TRUE, TRUE, 0);

    GtkWidget *filaInferior = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    g_app->btnAbrir = boton("Abrir carpeta", G_CALLBACK(onAbrirCarpeta), nullptr);
    g_app->btnRedividir = boton("Volver a dividir", G_CALLBACK(onRedividir), nullptr);
    gtk_box_pack_start(GTK_BOX(filaInferior), g_app->btnAbrir, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(filaInferior), g_app->btnRedividir, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(pcinta), filaInferior, FALSE, FALSE, 0);

    g_app->btnCapturar = boton("● CAPTURAR CINTA", G_CALLBACK(onCapturar), nullptr);
    gtk_widget_set_size_request(g_app->btnCapturar, -1, 42);
    agregarClase(g_app->btnCapturar, "btn-primario");
    gtk_box_pack_start(GTK_BOX(pcinta), g_app->btnCapturar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(izq), pcinta, TRUE, TRUE, 0);

    // ---- Columna derecha ----
    GtkWidget *der = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_box_pack_start(GTK_BOX(cuerpo), der, TRUE, TRUE, 0);

    // Monitor de vista previa
    GtkWidget *pPrev = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    agregarClase(pPrev, "pocillo");
    gtk_widget_set_size_request(pPrev, -1, 220);
    GtkWidget *overlay = gtk_overlay_new();
    g_app->vistaImagen = gtk_image_new();
    gtk_widget_set_halign(g_app->vistaImagen, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(g_app->vistaImagen, GTK_ALIGN_CENTER);
    gtk_widget_set_hexpand(g_app->vistaImagen, TRUE);
    gtk_widget_set_vexpand(g_app->vistaImagen, TRUE);
    g_app->lblSinSenal = gtk_label_new("SIN SEÑAL\nLa vista previa en vivo aparece al reproducir la cinta, en modo cámara o al pulsar «CAPTURAR CINTA».");
    gtk_label_set_justify(GTK_LABEL(g_app->lblSinSenal), GTK_JUSTIFY_CENTER);
    agregarClase(g_app->lblSinSenal, "tenue");
    gtk_widget_set_halign(g_app->lblSinSenal, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(g_app->lblSinSenal, GTK_ALIGN_CENTER);
    gtk_container_add(GTK_CONTAINER(overlay), g_app->vistaImagen);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), g_app->lblSinSenal);
    gtk_box_pack_start(GTK_BOX(pPrev), overlay, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(der), pPrev, TRUE, TRUE, 0);

    // Tira LCD
    GtkWidget *plcd = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    agregarClase(plcd, "lcd");
    const char *tLcd[] = { "TIMECODE", "GRABACIÓN", "DURACIÓN", "TAMAÑO", "LIBRE EN DISCO", "ERRORES" };
    GtkWidget *vLcd[6];
    for (int i = 0; i < 6; i++)
    {
        GtkWidget *bloque = crearFilaLcd(tLcd[i], &vLcd[i], i == 0);
        gtk_box_pack_start(GTK_BOX(plcd), bloque, TRUE, TRUE, 0);
    }
    g_app->lblTimecode = vLcd[0];
    g_app->lblFecha = vLcd[1];
    g_app->lblDuracion = vLcd[2];
    g_app->lblTamano = vLcd[3];
    g_app->lblLibre = vLcd[4];
    g_app->lblErrores = vLcd[5];
    // El tamaño en captura ocupa dos líneas (tamaño legible + bytes exactos).
    gtk_label_set_ellipsize(GTK_LABEL(g_app->lblTamano), PANGO_ELLIPSIZE_NONE);
    gtk_box_pack_start(GTK_BOX(der), plcd, FALSE, FALSE, 0);

    // Escenas
    GtkWidget *pesc = panel();
    gtk_box_pack_start(GTK_BOX(pesc), micro("ESCENAS"), FALSE, FALSE, 0);
    GtkWidget *swEsc = crearTexto(&g_app->tvEscenas, 120);
    gtk_box_pack_start(GTK_BOX(pesc), swEsc, TRUE, TRUE, 0);
    gtk_widget_set_size_request(pesc, -1, 165);
    gtk_box_pack_start(GTK_BOX(der), pesc, FALSE, FALSE, 0);
    ponerTextoVista(g_app->tvEscenas, "Sin escenas todavía.");

    // Registro
    GtkWidget *preg = panel();
    gtk_box_pack_start(GTK_BOX(preg), micro("REGISTRO"), FALSE, FALSE, 0);
    GtkWidget *swReg = crearTexto(&g_app->tvRegistro, 60);
    gtk_box_pack_start(GTK_BOX(preg), swReg, TRUE, TRUE, 0);
    gtk_widget_set_size_request(preg, -1, 100);
    gtk_box_pack_start(GTK_BOX(der), preg, FALSE, FALSE, 0);
    ponerTextoVista(g_app->tvRegistro, "Listo.\n");
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main(int argc, char **argv)
{
    gtk_init(&argc, &argv);

    g_app = new App();
    g_motor = new tp::Motor();
    crearInterfaz();

    // Callback de vista previa: llega desde el hilo lector de ffmpeg.
    // Se guarda solo el último fotograma recibido; el callback idle lo pinta.
    App *app = g_app;
    g_motor->set_callback_vista([app](const unsigned char *datos, size_t n)
    {
        std::shared_ptr<FrameVista> f = std::make_shared<FrameVista>();
        f->datos.assign(datos, datos + n);
        f->ancho = tp::VistaPrevia::kAncho;
        f->alto = tp::VistaPrevia::kAlto;
        bool programar = false;
        {
            std::lock_guard<std::mutex> lk(app->vistaMtx);
            app->vistaUltima = f;
            if (!app->vistaIdleProgramado)
            {
                app->vistaIdleProgramado = true;
                programar = true;
            }
        }
        if (programar) g_idle_add(mostrarFrameIdle, nullptr);
    });

    gtk_widget_show_all(g_app->ventana);

    g_timeout_add(200, timerUI, nullptr);
    g_timeout_add(3000, temporizadorDispositivo, nullptr);
    g_timeout_add(300, consultaInicial, nullptr);

    gtk_main();

    // El proceso termina ahora. No se destruyen g_motor/g_app para no invalidar
    // una consulta de cámara que pudiera estar terminando en segundo plano.
    g_motor->detener_captura();
    g_motor->detener_monitor_en_vivo();
    return 0;
}
