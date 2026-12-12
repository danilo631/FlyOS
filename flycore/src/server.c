/*
 * server.c — servidor Unix Domain Socket do FlyCore.
 *
 * Protocolo: uma mensagem JSON por linha, até 64 KiB. Versão 1.
 * Requisição:  {"v":1,"id":<id>,"cmd":"get|subscribe|ping|sway|audio|power|mind",...}
 * Resposta:    {"v":1,"id":<id>,"ok":true,"data":...}
 * Evento:      {"v":1,"event":"monitor|power|net|audio|sway|mind","data":...}
 */
#include "server.h"
#include "protocol.h"

#include <errno.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <glib-unix.h>

/* Um cliente que não drena a saída não pode consumir memória sem limite. */
#define CLIENT_MAX_PENDING_OUTPUT (1024 * 1024)

typedef struct Client {
    FlyServer *server;
    int fd;
    guint in_watch;
    guint out_watch;
    GByteArray *input;
    GString *output;
    gsize output_offset;
    guint32 subscriptions;
    gboolean closing;
} Client;

struct FlyServer {
    FlyBus *bus;
    char *path;
    int fd;
    guint watch;
    GList *clients;
};

static void client_close(Client *client);

static gboolean client_flush_watch(gint fd, GIOCondition condition, gpointer data);

static void client_queue_line(Client *client, const char *line)
{
    if (client->closing)
        return;

    g_string_append(client->output, line);
    if (client->output->len - client->output_offset > CLIENT_MAX_PENDING_OUTPUT) {
        /* Fecha no próximo ponto seguro (fim do request ou do broadcast). */
        g_warning("FlyCore: cliente lento descartado (buffer de saída excedido)");
        client->closing = TRUE;
        g_string_truncate(client->output, 0);
        client->output_offset = 0;
        return;
    }
    if (client->out_watch == 0) {
        client->out_watch = g_unix_fd_add(
            client->fd, G_IO_OUT | G_IO_HUP | G_IO_ERR,
            client_flush_watch, client);
    }
}

static gboolean client_flush_watch(gint fd, GIOCondition condition, gpointer data)
{
    Client *client = data;
    (void)fd;

    if (condition & (G_IO_HUP | G_IO_ERR | G_IO_NVAL)) {
        client->out_watch = 0;
        client_close(client);
        return G_SOURCE_REMOVE;
    }

    while (client->output_offset < client->output->len) {
        ssize_t n = send(client->fd,
                         client->output->str + client->output_offset,
                         client->output->len - client->output_offset,
                         MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                return G_SOURCE_CONTINUE;
            client->out_watch = 0;
            client_close(client);
            return G_SOURCE_REMOVE;
        }
        if (n == 0)
            break;
        client->output_offset += (gsize)n;
    }

    if (client->output_offset >= client->output->len) {
        g_string_truncate(client->output, 0);
        client->output_offset = 0;
        client->out_watch = 0;
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

static void client_reply(Client *client, struct json_object *id, gboolean ok,
                         struct json_object *data, const char *error)
{
    struct json_object *root = json_object_new_object();
    json_object_object_add(root, "v",
                           json_object_new_int(FLYCORE_PROTOCOL_VERSION));
    json_object_object_add(root, "id",
                           id ? json_object_get(id) : json_object_new_null());
    json_object_object_add(root, "ok", json_object_new_boolean(ok));
    if (ok)
        json_object_object_add(root, "data",
                               data ? json_object_get(data)
                                    : json_object_new_object());
    else
        json_object_object_add(root, "error",
                               json_object_new_string(error ? error : "erro"));

    char *line = fly_json_to_line(root);
    json_object_put(root);
    if (line) {
        client_queue_line(client, line);
        g_free(line);
    }
}

static void client_error(Client *client, struct json_object *id, const char *message)
{
    client_reply(client, id, FALSE, NULL, message);
}

static void send_event(Client *client, const char *event,
                       struct json_object *data)
{
    struct json_object *root = json_object_new_object();
    json_object_object_add(root, "v",
                           json_object_new_int(FLYCORE_PROTOCOL_VERSION));
    json_object_object_add(root, "event", json_object_new_string(event));
    json_object_object_add(root, "data",
                           data ? json_object_get(data) : json_object_new_object());
    char *line = fly_json_to_line(root);
    json_object_put(root);
    if (line) {
        client_queue_line(client, line);
        g_free(line);
    }
}

static gboolean valid_version(struct json_object *request)
{
    gint64 version = FLYCORE_PROTOCOL_VERSION;
    if (!fly_json_get_int64(request, "v", &version))
        return TRUE; /* compatível com clientes antigos sem campo v */
    return version == FLYCORE_PROTOCOL_VERSION;
}

static void handle_subscribe(FlyServer *server, Client *client,
                             struct json_object *request,
                             struct json_object *id)
{
    struct json_object *events = NULL;
    if (!json_object_object_get_ex(request, "events", &events) ||
        !json_object_is_type(events, json_type_array)) {
        client_error(client, id, "subscribe exige o campo events (array)");
        return;
    }

    guint32 mask = 0;
    size_t length = json_object_array_length(events);
    for (size_t i = 0; i < length; i++) {
        struct json_object *item = json_object_array_get_idx(events, i);
        if (!json_object_is_type(item, json_type_string))
            continue;
        const char *name = json_object_get_string(item);
        int index = fly_bus_index(server->bus, name);
        if (index >= 0)
            mask |= (guint32)(1u << index);
    }
    client->subscriptions = mask;

    struct json_object *ack = json_object_new_object();
    json_object_object_add(ack, "events", json_object_get(events));
    client_reply(client, id, TRUE, ack, NULL);
    json_object_put(ack);

    /* Snapshot inicial somente dos módulos assinados. */
    for (size_t i = 0; i < length; i++) {
        struct json_object *item = json_object_array_get_idx(events, i);
        if (!json_object_is_type(item, json_type_string))
            continue;
        const char *name = json_object_get_string(item);
        FlyModule *module = fly_bus_find(server->bus, name);
        if (!module)
            continue;
        struct json_object *snap = module->snapshot(module);
        send_event(client, name, snap);
        if (snap)
            json_object_put(snap);
    }
}

static void handle_get(FlyServer *server, Client *client,
                       struct json_object *request, struct json_object *id)
{
    const char *target = fly_json_get_string(request, "target");
    if (!target || g_strcmp0(target, "state") == 0) {
        struct json_object *state = fly_bus_snapshot(server->bus);
        client_reply(client, id, TRUE, state, NULL);
        json_object_put(state);
        return;
    }
    FlyModule *module = fly_bus_find(server->bus, target);
    if (!module) {
        client_error(client, id, "módulo desconhecido");
        return;
    }
    struct json_object *snap = module->snapshot(module);
    client_reply(client, id, TRUE, snap, NULL);
    if (snap)
        json_object_put(snap);
}

static void handle_command(FlyServer *server, Client *client,
                           const char *cmd, struct json_object *request,
                           struct json_object *id)
{
    FlyModule *module = fly_bus_find(server->bus, cmd);
    if (!module) {
        client_error(client, id, "módulo desconhecido");
        return;
    }
    if (!module->command) {
        client_error(client, id, "módulo não aceita comandos");
        return;
    }

    const char *action = fly_json_get_string(request, "action");
    if (!action) {
        client_error(client, id, "campo action obrigatório");
        return;
    }
    struct json_object *arg = NULL;
    json_object_object_get_ex(request, "arg", &arg);

    struct json_object *result = NULL;
    GError *error = NULL;
    if (!module->command(module, action, arg, &result, &error)) {
        client_error(client, id, error ? error->message : "comando falhou");
        g_clear_error(&error);
        return;
    }
    client_reply(client, id, TRUE, result, NULL);
    if (result)
        json_object_put(result);
}

static void handle_request(FlyServer *server, Client *client, const char *line)
{
    struct json_object *request = json_tokener_parse(line);
    if (!request || !json_object_is_type(request, json_type_object)) {
        if (request)
            json_object_put(request);
        client_error(client, NULL, "JSON inválido");
        return;
    }

    struct json_object *id = NULL;
    json_object_object_get_ex(request, "id", &id);
    if (!valid_version(request)) {
        client_error(client, id, "versão de protocolo não suportada");
        json_object_put(request);
        return;
    }

    const char *cmd = fly_json_get_string(request, "cmd");
    if (!cmd || !*cmd) {
        client_error(client, id, "campo cmd obrigatório");
        json_object_put(request);
        return;
    }

    if (g_strcmp0(cmd, "ping") == 0) {
        struct json_object *data = json_object_new_object();
        json_object_object_add(data, "pong", json_object_new_boolean(TRUE));
        json_object_object_add(data, "version",
                               json_object_new_int(FLYCORE_PROTOCOL_VERSION));
        json_object_object_add(data, "pid", json_object_new_int((gint)getpid()));
        client_reply(client, id, TRUE, data, NULL);
        json_object_put(data);
    } else if (g_strcmp0(cmd, "subscribe") == 0) {
        handle_subscribe(server, client, request, id);
    } else if (g_strcmp0(cmd, "get") == 0) {
        handle_get(server, client, request, id);
    } else {
        handle_command(server, client, cmd, request, id);
    }

    json_object_put(request);
}

static void client_close(Client *client)
{
    if (!client)
        return;
    if (client->server) {
        client->server->clients = g_list_remove(client->server->clients, client);
        client->server = NULL;
    }
    if (client->in_watch) {
        g_source_remove(client->in_watch);
        client->in_watch = 0;
    }
    if (client->out_watch) {
        g_source_remove(client->out_watch);
        client->out_watch = 0;
    }
    if (client->fd >= 0) {
        close(client->fd);
        client->fd = -1;
    }
    if (client->input) {
        g_byte_array_free(client->input, TRUE);
        client->input = NULL;
    }
    if (client->output) {
        g_string_free(client->output, TRUE);
        client->output = NULL;
    }
    g_free(client);
}

static gboolean on_client_input(gint fd, GIOCondition condition, gpointer data)
{
    Client *client = data;
    (void)fd;

    if (client->closing) {
        client->in_watch = 0;
        client_close(client);
        return G_SOURCE_REMOVE;
    }

    if (condition & (G_IO_HUP | G_IO_ERR | G_IO_NVAL)) {
        client->in_watch = 0;
        client_close(client);
        return G_SOURCE_REMOVE;
    }

    guint8 buffer[4096];
    for (;;) {
        ssize_t n = recv(client->fd, buffer, sizeof buffer, 0);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                break;
            client->in_watch = 0;
            client_close(client);
            return G_SOURCE_REMOVE;
        }
        if (n == 0) {
            client->in_watch = 0;
            client_close(client);
            return G_SOURCE_REMOVE;
        }
        g_byte_array_append(client->input, buffer, (guint)n);
        if (client->input->len > FLYCORE_MAX_MESSAGE * 2) {
            client->in_watch = 0;
            client_close(client);
            return G_SOURCE_REMOVE;
        }
    }

    for (;;) {
        guint8 *newline = memchr(client->input->data, '\n', client->input->len);
        if (!newline)
            break;
        gsize length = (gsize)(newline - client->input->data);
        if (length > FLYCORE_MAX_MESSAGE) {
            client->in_watch = 0;
            client_close(client);
            return G_SOURCE_REMOVE;
        }
        char *line = g_strndup((const char *)client->input->data, length);
        g_byte_array_remove_range(client->input, 0, (guint)(length + 1));
        g_strchomp(line);
        if (*line && client->server && !client->closing)
            handle_request(client->server, client, line);
        g_free(line);
        if (client->closing)
            break;
    }
    if (client->closing) {
        client->in_watch = 0;
        client_close(client);
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

static gboolean on_accept(gint fd, GIOCondition condition, gpointer data)
{
    FlyServer *server = data;
    (void)condition;

    for (;;) {
        int client_fd = accept4(fd, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);
        if (client_fd < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                break;
            g_warning("FlyCore: accept falhou: %s", g_strerror(errno));
            break;
        }

        struct ucred cred;
        socklen_t cred_len = sizeof cred;
        if (getsockopt(client_fd, SOL_SOCKET, SO_PEERCRED, &cred, &cred_len) < 0 ||
            (cred.uid != getuid() && cred.uid != 0)) {
            g_warning("FlyCore: conexão recusada (uid não autorizado)");
            close(client_fd);
            continue;
        }

        Client *client = g_new0(Client, 1);
        client->server = server;
        client->fd = client_fd;
        client->input = g_byte_array_new();
        client->output = g_string_new(NULL);
        client->in_watch = g_unix_fd_add(
            client_fd, G_IO_IN | G_IO_HUP | G_IO_ERR | G_IO_NVAL,
            on_client_input, client);
        server->clients = g_list_prepend(server->clients, client);
    }
    return G_SOURCE_CONTINUE;
}

FlyServer *fly_server_new(FlyBus *bus, const char *socket_path, GError **error)
{
    g_return_val_if_fail(bus != NULL, NULL);
    g_return_val_if_fail(socket_path != NULL && *socket_path, NULL);

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    if (strlen(socket_path) >= sizeof addr.sun_path) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "caminho de socket longo demais");
        return NULL;
    }
    g_strlcpy(addr.sun_path, socket_path, sizeof addr.sun_path);

    char *dir = g_path_get_dirname(socket_path);
    if (g_mkdir_with_parents(dir, 0700) < 0) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "não foi possível criar %s: %s", dir, g_strerror(errno));
        g_free(dir);
        return NULL;
    }
    g_free(dir);

    /* Evita duas instâncias: se alguém responde no socket, já está ativo. */
    int probe = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (probe >= 0) {
        if (connect(probe, (struct sockaddr *)&addr, sizeof addr) == 0) {
            close(probe);
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS,
                        "já existe um FlyCore ativo em %s", socket_path);
            return NULL;
        }
        close(probe);
    }
    unlink(socket_path);

    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "socket: %s", g_strerror(errno));
        return NULL;
    }
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) < 0) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "bind %s: %s", socket_path, g_strerror(errno));
        close(fd);
        return NULL;
    }
    chmod(socket_path, 0600);
    if (listen(fd, 16) < 0) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "listen: %s", g_strerror(errno));
        close(fd);
        unlink(socket_path);
        return NULL;
    }

    FlyServer *server = g_new0(FlyServer, 1);
    server->bus = bus;
    server->path = g_strdup(socket_path);
    server->fd = fd;
    server->watch = g_unix_fd_add(fd, G_IO_IN, on_accept, server);
    return server;
}

void fly_server_broadcast(FlyServer *server, const char *event,
                          struct json_object *data)
{
    if (!server || !event)
        return;

    struct json_object *root = json_object_new_object();
    json_object_object_add(root, "v",
                           json_object_new_int(FLYCORE_PROTOCOL_VERSION));
    json_object_object_add(root, "event", json_object_new_string(event));
    json_object_object_add(root, "data",
                           data ? json_object_get(data) : json_object_new_object());
    char *line = fly_json_to_line(root);
    json_object_put(root);
    if (!line)
        return;

    int index = fly_bus_index(server->bus, event);
    guint32 bit = index >= 0 ? (guint32)(1u << index) : 0;
    for (GList *item = server->clients; item; item = item->next) {
        Client *client = item->data;
        if (bit != 0 && (client->subscriptions & bit) != 0)
            client_queue_line(client, line);
    }
    g_free(line);

    /* client_close() altera a lista; guarde o próximo antes de remover. */
    GList *item = server->clients;
    while (item) {
        GList *next = item->next;
        Client *client = item->data;
        if (client->closing)
            client_close(client);
        item = next;
    }
}

void fly_server_free(FlyServer *server)
{
    if (!server)
        return;
    if (server->watch) {
        g_source_remove(server->watch);
        server->watch = 0;
    }
    if (server->fd >= 0) {
        close(server->fd);
        server->fd = -1;
    }
    while (server->clients)
        client_close(server->clients->data);
    if (server->path) {
        unlink(server->path);
        g_free(server->path);
    }
    g_free(server);
}
