/*
 * main.c — ponto de entrada do FlyCore.
 */
#include "flycore.h"
#include "protocol.h"
#include "server.h"

#include <glib-unix.h>
#include <locale.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    FlyBus *bus;
    FlyServer *server;
    GMainLoop *loop;
} App;

static gboolean on_quit_signal(gpointer data)
{
    App *app = data;
    g_message("encerrando FlyCore");
    if (app->loop)
        g_main_loop_quit(app->loop);
    return G_SOURCE_REMOVE;
}

static void on_bus_emit(FlyBus *bus, const char *module,
                        struct json_object *data, gpointer userdata)
{
    (void)bus;
    fly_server_broadcast((FlyServer *)userdata, module, data);
}

int main(int argc, char **argv)
{
    setlocale(LC_ALL, "");
    g_set_prgname("flycore");
    umask(0077);

    gchar *socket_override = NULL;
    gboolean verbose = FALSE;
    GOptionEntry options[] = {
        { "socket", 's', 0, G_OPTION_ARG_FILENAME, &socket_override,
          "Socket Unix alternativo", "CAMINHO" },
        { "verbose", 'v', 0, G_OPTION_ARG_NONE, &verbose,
          "Ativa logs de depuração", NULL },
        { NULL }
    };

    GError *error = NULL;
    GOptionContext *context = g_option_context_new("- daemon de sessão do FlyOS");
    g_option_context_add_main_entries(context, options, NULL);
    if (!g_option_context_parse(context, &argc, &argv, &error)) {
        g_printerr("flycore: %s\n", error->message);
        g_error_free(error);
        g_option_context_free(context);
        return 2;
    }
    g_option_context_free(context);

    if (verbose)
        g_setenv("G_MESSAGES_DEBUG", "all", TRUE);

    char *socket_path = fly_socket_path(socket_override);
    if (!socket_path) {
        g_printerr("flycore: não foi possível resolver o socket\n");
        return 2;
    }

    App app = {0};
    app.loop = g_main_loop_new(NULL, FALSE);
    app.bus = fly_bus_new();

    fly_bus_add(app.bus, fly_monitor_module_new());
    fly_bus_add(app.bus, fly_power_module_new());
    fly_bus_add(app.bus, fly_net_module_new());
    fly_bus_add(app.bus, fly_audio_module_new());
    fly_bus_add(app.bus, fly_sway_module_new());
    fly_bus_add(app.bus, fly_mind_module_new());

    if (!fly_bus_start(app.bus, &error)) {
        g_printerr("flycore: falha ao iniciar módulos: %s\n",
                   error ? error->message : "erro desconhecido");
        g_clear_error(&error);
        fly_bus_free(app.bus);
        g_main_loop_unref(app.loop);
        g_free(socket_path);
        g_free(socket_override);
        return 1;
    }

    app.server = fly_server_new(app.bus, socket_path, &error);
    if (!app.server) {
        g_printerr("flycore: %s\n", error ? error->message : "falha no servidor");
        g_clear_error(&error);
        fly_bus_free(app.bus);
        g_main_loop_unref(app.loop);
        g_free(socket_path);
        g_free(socket_override);
        return 1;
    }
    fly_bus_set_emit(app.bus, on_bus_emit, app.server);

    g_unix_signal_add(SIGINT, on_quit_signal, &app);
    g_unix_signal_add(SIGTERM, on_quit_signal, &app);

    g_message("FlyCore iniciado (pid %d, socket %s, protocolo v%d)",
              (int)getpid(), socket_path, FLYCORE_PROTOCOL_VERSION);
    g_main_loop_run(app.loop);

    fly_bus_stop(app.bus);
    fly_server_free(app.server);
    fly_bus_free(app.bus);
    g_main_loop_unref(app.loop);
    g_free(socket_path);
    g_free(socket_override);
    return 0;
}
