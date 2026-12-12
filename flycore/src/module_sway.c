/*
 * module_sway.c — integração nativa com o Sway via i3 IPC.
 *
 * Mantém uma única conexão persistente, assina eventos de workspace/janela e
 * consulta o estado somente quando algo muda. A FlyUI nunca precisa executar
 * `swaymsg` em loop.
 */
#include "flycore.h"
#include "util.h"

#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <glib-unix.h>

#define I3_IPC_MAGIC "i3-ipc"
#define I3_IPC_HEADER_SIZE 14
#define I3_IPC_MAX_PAYLOAD (1024 * 1024)

enum {
    I3_IPC_COMMAND = 0,
    I3_IPC_GET_WORKSPACES = 1,
    I3_IPC_SUBSCRIBE = 2,
    I3_IPC_EVENT_WORKSPACE = 0,
    I3_IPC_EVENT_MODE = 2,
    I3_IPC_EVENT_WINDOW = 3,
    I3_IPC_EVENT_SHUTDOWN = 6
};
#define I3_IPC_EVENT_MASK (1u << 31)

typedef struct {
    FlyModule base;
    FlyBus *bus;
    struct json_object *snap;
    char *fingerprint;
    char socket_path[108];

    int fd;
    guint io_watch;
    guint retry_timer;
    guint refresh_timer;
    GByteArray *input;
} Sway;

static gboolean sway_refresh(gpointer data);
static gboolean sway_connect(gpointer data);
static void sway_schedule_retry(Sway *s);

static char *find_sway_socket(void)
{
    const char *env = g_getenv("SWAYSOCK");
    if (env && *env)
        return g_strdup(env);
    env = g_getenv("I3SOCK");
    if (env && *env)
        return g_strdup(env);

    const char *runtime = g_getenv("XDG_RUNTIME_DIR");
    if (!runtime || !*runtime)
        return NULL;

    char *pattern = g_strdup_printf("%s/sway-ipc.%u.*.sock", runtime,
                                    (unsigned)getuid());
    glob_t paths;
    memset(&paths, 0, sizeof paths);
    char *result = NULL;
    if (glob(pattern, GLOB_NOSORT, NULL, &paths) == 0 && paths.gl_pathc > 0)
        result = g_strdup(paths.gl_pathv[0]);
    globfree(&paths);
    g_free(pattern);
    return result;
}

static gboolean write_all(int fd, const void *data, size_t size)
{
    const guint8 *p = data;
    size_t written = 0;
    while (written < size) {
        ssize_t n = send(fd, p + written, size - written, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return FALSE;
        }
        if (n == 0)
            return FALSE;
        written += (size_t)n;
    }
    return TRUE;
}

static gboolean sway_send(Sway *s, guint32 type, const char *payload)
{
    if (s->fd < 0)
        return FALSE;
    size_t length = payload ? strlen(payload) : 0;
    guint8 header[I3_IPC_HEADER_SIZE];
    memcpy(header, I3_IPC_MAGIC, 6);
    guint32 le_length = GUINT32_TO_LE((guint32)length);
    guint32 le_type = GUINT32_TO_LE(type);
    memcpy(header + 6, &le_length, 4);
    memcpy(header + 10, &le_type, 4);
    if (!write_all(s->fd, header, sizeof header))
        return FALSE;
    return length == 0 || write_all(s->fd, payload, length);
}

static void sway_disconnect(Sway *s)
{
    if (s->io_watch) {
        g_source_remove(s->io_watch);
        s->io_watch = 0;
    }
    if (s->fd >= 0) {
        close(s->fd);
        s->fd = -1;
    }
    if (s->input) {
        g_byte_array_set_size(s->input, 0);
    }
    if (s->refresh_timer) {
        g_source_remove(s->refresh_timer);
        s->refresh_timer = 0;
    }
}

static void sway_schedule_retry(Sway *s)
{
    if (s->retry_timer == 0)
        s->retry_timer = g_timeout_add_seconds(2, sway_connect, s);
}

static void sway_publish_state(Sway *s, gboolean available,
                               struct json_object *workspaces)
{
    if (!workspaces || !json_object_is_type(workspaces, json_type_array)) {
        if (workspaces)
            json_object_put(workspaces);
        return;
    }

    struct json_object *snap = json_object_new_object();
    json_object_object_add(snap, "available", json_object_new_boolean(available));
    json_object_object_add(snap, "workspaces", workspaces);
    char *fingerprint = g_strdup(json_object_to_json_string_ext(
        snap, JSON_C_TO_STRING_PLAIN));
    if (g_strcmp0(fingerprint, s->fingerprint) != 0) {
        g_free(s->fingerprint);
        s->fingerprint = fingerprint;
        if (s->snap)
            json_object_put(s->snap);
        s->snap = snap;
        fly_bus_emit(s->bus, "sway", json_object_get(snap));
    } else {
        g_free(fingerprint);
        json_object_put(snap);
    }
}

static void sway_process_message(Sway *s, guint32 type, const char *payload,
                                 size_t length)
{
    char *text = g_strndup(payload, length);
    if ((type & I3_IPC_EVENT_MASK) != 0) {
        guint32 event = type & ~I3_IPC_EVENT_MASK;
        if (event == I3_IPC_EVENT_WORKSPACE || event == I3_IPC_EVENT_WINDOW ||
            event == I3_IPC_EVENT_MODE || event == I3_IPC_EVENT_SHUTDOWN) {
            if (s->refresh_timer == 0)
                s->refresh_timer = g_timeout_add(50, sway_refresh, s);
        }
        g_free(text);
        return;
    }

    if (type == I3_IPC_GET_WORKSPACES) {
        struct json_object *workspaces = json_tokener_parse(text);
        sway_publish_state(s, TRUE, workspaces);
    }
    g_free(text);
}

static gboolean on_sway_io(gint fd, GIOCondition condition, gpointer data)
{
    Sway *s = data;
    (void)fd;

    if (condition & (G_IO_HUP | G_IO_ERR | G_IO_NVAL)) {
        g_debug("FlySway: conexão encerrada");
        s->io_watch = 0;
        sway_publish_state(s, FALSE, json_object_new_array());
        sway_disconnect(s);
        sway_schedule_retry(s);
        return G_SOURCE_REMOVE;
    }

    guint8 buffer[8192];
    for (;;) {
        ssize_t n = recv(s->fd, buffer, sizeof buffer, 0);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                break;
            s->io_watch = 0;
            sway_publish_state(s, FALSE, json_object_new_array());
            sway_disconnect(s);
            sway_schedule_retry(s);
            return G_SOURCE_REMOVE;
        }
        if (n == 0) {
            s->io_watch = 0;
            sway_publish_state(s, FALSE, json_object_new_array());
            sway_disconnect(s);
            sway_schedule_retry(s);
            return G_SOURCE_REMOVE;
        }
        g_byte_array_append(s->input, buffer, (guint)n);
        if (s->input->len > I3_IPC_MAX_PAYLOAD + I3_IPC_HEADER_SIZE) {
            g_warning("FlySway: mensagem acima do limite; reconectando");
            s->io_watch = 0;
            sway_publish_state(s, FALSE, json_object_new_array());
            sway_disconnect(s);
            sway_schedule_retry(s);
            return G_SOURCE_REMOVE;
        }
    }

    for (;;) {
        if (s->input->len < I3_IPC_HEADER_SIZE)
            break;
        if (memcmp(s->input->data, I3_IPC_MAGIC, 6) != 0) {
            g_warning("FlySway: cabeçalho IPC inválido; reconectando");
            s->io_watch = 0;
            sway_publish_state(s, FALSE, json_object_new_array());
            sway_disconnect(s);
            sway_schedule_retry(s);
            return G_SOURCE_REMOVE;
        }
        guint32 le_length, le_type;
        memcpy(&le_length, s->input->data + 6, 4);
        memcpy(&le_type, s->input->data + 10, 4);
        guint32 payload_length = GUINT32_FROM_LE(le_length);
        guint32 type = GUINT32_FROM_LE(le_type);
        if (payload_length > I3_IPC_MAX_PAYLOAD) {
            g_warning("FlySway: payload IPC grande demais");
            s->io_watch = 0;
            sway_publish_state(s, FALSE, json_object_new_array());
            sway_disconnect(s);
            sway_schedule_retry(s);
            return G_SOURCE_REMOVE;
        }
        gsize total = I3_IPC_HEADER_SIZE + (gsize)payload_length;
        if (s->input->len < total)
            break;

        char *payload = g_strndup((const char *)s->input->data + I3_IPC_HEADER_SIZE,
                                  payload_length);
        sway_process_message(s, type, payload, payload_length);
        g_free(payload);
        g_byte_array_remove_range(s->input, 0, (guint)total);
    }
    return G_SOURCE_CONTINUE;
}

static gboolean sway_refresh(gpointer data)
{
    Sway *s = data;
    s->refresh_timer = 0;
    if (s->fd >= 0)
        sway_send(s, I3_IPC_GET_WORKSPACES, NULL);
    return G_SOURCE_REMOVE;
}

static gboolean sway_connect(gpointer data)
{
    Sway *s = data;
    s->retry_timer = 0;
    if (s->fd >= 0)
        return G_SOURCE_REMOVE;

    char *path = find_sway_socket();
    if (!path) {
        sway_schedule_retry(s);
        return G_SOURCE_REMOVE;
    }
    if (strlen(path) >= sizeof s->socket_path) {
        g_warning("FlySway: caminho de socket longo demais");
        g_free(path);
        sway_schedule_retry(s);
        return G_SOURCE_REMOVE;
    }
    g_strlcpy(s->socket_path, path, sizeof s->socket_path);
    g_free(path);

    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        sway_schedule_retry(s);
        return G_SOURCE_REMOVE;
    }

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    g_strlcpy(addr.sun_path, s->socket_path, sizeof addr.sun_path);
    if (connect(fd, (struct sockaddr *)&addr, sizeof addr) < 0) {
        close(fd);
        sway_schedule_retry(s);
        return G_SOURCE_REMOVE;
    }

    s->fd = fd;
    if (!sway_send(s, I3_IPC_SUBSCRIBE,
                   "[\"workspace\",\"window\",\"mode\",\"shutdown\"]") ||
        !sway_send(s, I3_IPC_GET_WORKSPACES, NULL)) {
        sway_disconnect(s);
        sway_schedule_retry(s);
        return G_SOURCE_REMOVE;
    }

    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0)
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    s->io_watch = g_unix_fd_add(fd, G_IO_IN | G_IO_HUP | G_IO_ERR | G_IO_NVAL,
                                on_sway_io, s);
    g_debug("FlySway: conectado em %s", s->socket_path);
    return G_SOURCE_REMOVE;
}

static const char *workspace_command(struct json_object *arg, char *buffer,
                                     size_t size)
{
    const char *name = NULL;
    gint64 number = 0;

    if (arg && json_object_is_type(arg, json_type_int)) {
        number = json_object_get_int64(arg);
    } else if (arg && json_object_is_type(arg, json_type_string)) {
        name = json_object_get_string(arg);
    } else if (arg && json_object_is_type(arg, json_type_object)) {
        const char *key = NULL;
        if (fly_json_get_int64(arg, "number", &number))
            key = "number";
        else if ((name = fly_json_get_string(arg, "name")) != NULL)
            key = "name";
        (void)key;
    }

    if (name && *name) {
        gboolean numeric = TRUE;
        for (const char *p = name; *p; p++) {
            if (*p < '0' || *p > '9') {
                numeric = FALSE;
                break;
            }
        }
        if (numeric)
            g_snprintf(buffer, size, "workspace number %s", name);
        else
            g_snprintf(buffer, size, "workspace %s", name);
        return buffer;
    }
    if (number > 0) {
        g_snprintf(buffer, size, "workspace number %" G_GINT64_FORMAT, number);
        return buffer;
    }
    return NULL;
}

static gboolean sway_command(FlyModule *self, const char *action,
                             struct json_object *arg,
                             struct json_object **result, GError **error)
{
    Sway *s = (Sway *)self;
    if (s->fd < 0) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_CONNECTED,
                    "Sway indisponível");
        return FALSE;
    }

    char command[256];
    const char *payload = NULL;

    if (g_strcmp0(action, "workspace") == 0) {
        payload = workspace_command(arg, command, sizeof command);
        if (!payload) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                        "workspace exige número ou nome");
            return FALSE;
        }
    } else if (g_strcmp0(action, "next") == 0) {
        payload = "workspace next";
    } else if (g_strcmp0(action, "prev") == 0) {
        payload = "workspace prev";
    } else if (g_strcmp0(action, "reload") == 0) {
        payload = "reload";
    } else if (g_strcmp0(action, "fullscreen") == 0) {
        payload = "fullscreen toggle";
    } else {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                    "sway não aceita o comando '%s'", action ? action : "");
        return FALSE;
    }

    if (!sway_send(s, I3_IPC_COMMAND, payload)) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_CONNECTION_CLOSED,
                    "falha ao enviar comando ao Sway");
        return FALSE;
    }
    if (result) {
        struct json_object *ok = json_object_new_object();
        json_object_object_add(ok, "command", json_object_new_string(payload));
        *result = ok;
    }
    return TRUE;
}

static gboolean sway_start(FlyModule *self, FlyBus *bus, GError **error)
{
    (void)error;
    Sway *s = (Sway *)self;
    s->bus = bus;
    s->fd = -1;
    s->input = g_byte_array_new();
    s->snap = json_object_new_object();
    json_object_object_add(s->snap, "available", json_object_new_boolean(FALSE));
    json_object_object_add(s->snap, "workspaces", json_object_new_array());
    s->fingerprint = g_strdup("");

    sway_connect(s);
    if (s->fd < 0)
        sway_schedule_retry(s);
    return TRUE;
}

static void sway_stop(FlyModule *self)
{
    Sway *s = (Sway *)self;
    if (s->retry_timer) {
        g_source_remove(s->retry_timer);
        s->retry_timer = 0;
    }
    sway_disconnect(s);
    if (s->input) {
        g_byte_array_free(s->input, TRUE);
        s->input = NULL;
    }
    if (s->snap) {
        json_object_put(s->snap);
        s->snap = NULL;
    }
    g_free(s->fingerprint);
    s->fingerprint = NULL;
}

static struct json_object *sway_snapshot(FlyModule *self)
{
    Sway *s = (Sway *)self;
    return s->snap ? json_object_get(s->snap) : json_object_new_object();
}

FlyModule *fly_sway_module_new(void)
{
    Sway *s = g_new0(Sway, 1);
    s->fd = -1;
    s->base.name = "sway";
    s->base.start = sway_start;
    s->base.stop = sway_stop;
    s->base.snapshot = sway_snapshot;
    s->base.command = sway_command;
    return &s->base;
}
