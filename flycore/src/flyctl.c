/*
 * flyctl.c — cliente de linha de comando do FlyCore.
 *
 * Exemplos:
 *   flyctl status
 *   flyctl watch monitor power
 *   flyctl sway workspace 2
 *   flyctl audio mute
 *   flyctl power profile performance
 *   flyctl mind status
 *   flyctl mind enable
 */
#include "protocol.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

static void usage(FILE *out)
{
    fprintf(out,
        "uso: flyctl [--socket CAMINHO] <comando>\n"
        "\n"
        "  status                 snapshot completo do sistema\n"
        "  ping                   verifica se o FlyCore responde\n"
        "  get <módulo>           monitor, power, net, audio, sway ou mind\n"
        "  watch [módulo...]      assina eventos até Ctrl+C\n"
        "  sway workspace <n|nome>\n"
        "  sway next|prev|reload|fullscreen\n"
        "  audio mute|up|down\n"
        "  audio volume <0-150>\n"
        "  power profile <nome>\n"
        "  mind status|enable|disable|apply|reset\n");
}

static int connect_socket(const char *path)
{
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        fprintf(stderr, "flyctl: socket: %s\n", g_strerror(errno));
        return -1;
    }

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof addr.sun_path) {
        fprintf(stderr, "flyctl: caminho de socket longo demais\n");
        close(fd);
        return -1;
    }
    g_strlcpy(addr.sun_path, path, sizeof addr.sun_path);

    if (connect(fd, (struct sockaddr *)&addr, sizeof addr) < 0) {
        fprintf(stderr, "flyctl: não foi possível conectar em %s: %s\n",
                path, g_strerror(errno));
        close(fd);
        return -1;
    }

    struct timeval timeout = { .tv_sec = 3, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
    return fd;
}

static gboolean send_all(int fd, const char *data, size_t size)
{
    size_t written = 0;
    while (written < size) {
        ssize_t n = send(fd, data + written, size - written, MSG_NOSIGNAL);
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

static int send_request(int fd, struct json_object *request)
{
    char *line = fly_json_to_line(request);
    if (!line)
        return -1;
    gboolean ok = send_all(fd, line, strlen(line));
    g_free(line);
    return ok ? 0 : -1;
}

static struct json_object *new_request(const char *cmd)
{
    struct json_object *root = json_object_new_object();
    json_object_object_add(root, "v",
                           json_object_new_int(FLYCORE_PROTOCOL_VERSION));
    json_object_object_add(root, "id", json_object_new_int(1));
    json_object_object_add(root, "cmd", json_object_new_string(cmd));
    return root;
}

static void print_json(const char *line)
{
    struct json_object *obj = json_tokener_parse(line);
    if (!obj) {
        fputs(line, stdout);
        return;
    }
    const char *pretty = json_object_to_json_string_ext(
        obj, JSON_C_TO_STRING_PRETTY | JSON_C_TO_STRING_NOSLASHESCAPE);
    printf("%s\n", pretty);
    json_object_put(obj);
}

static int response_ok(const char *line)
{
    struct json_object *obj = json_tokener_parse(line);
    if (!obj)
        return 0;
    int result = 0;
    struct json_object *ok = NULL;
    if (json_object_object_get_ex(obj, "ok", &ok) &&
        json_object_is_type(ok, json_type_boolean))
        result = json_object_get_boolean(ok) ? 0 : 1;
    json_object_put(obj);
    return result;
}

static int read_one(int fd)
{
    char *line = NULL;
    size_t capacity = 0;
    FILE *stream = fdopen(fd, "r");
    if (!stream) {
        fprintf(stderr, "flyctl: fdopen: %s\n", g_strerror(errno));
        close(fd);
        return 1;
    }
    ssize_t length = getline(&line, &capacity, stream);
    if (length < 0) {
        fprintf(stderr, "flyctl: sem resposta do FlyCore\n");
        free(line);
        fclose(stream);
        return 1;
    }
    print_json(line);
    int status = response_ok(line);
    free(line);
    fclose(stream);
    return status;
}

static struct json_object *parse_arg(const char *text)
{
    if (!text)
        return NULL;
    char *end = NULL;
    errno = 0;
    long long value = strtoll(text, &end, 10);
    if (errno == 0 && end != text && *end == '\0' && value >= G_MININT &&
        value <= G_MAXINT)
        return json_object_new_int((int)value);
    return json_object_new_string(text);
}

int main(int argc, char **argv)
{
    gchar *socket_override = NULL;
    gchar **command = NULL;
    GOptionEntry options[] = {
        { "socket", 's', 0, G_OPTION_ARG_FILENAME, &socket_override,
          "Socket alternativo do FlyCore", "CAMINHO" },
        { G_OPTION_REMAINING, 0, 0, G_OPTION_ARG_STRING_ARRAY, &command,
          "Comando", "COMANDO" },
        { NULL }
    };

    GError *error = NULL;
    GOptionContext *context = g_option_context_new("- controle do FlyCore");
    g_option_context_add_main_entries(context, options, NULL);
    if (!g_option_context_parse(context, &argc, &argv, &error)) {
        fprintf(stderr, "flyctl: %s\n", error->message);
        g_error_free(error);
        g_option_context_free(context);
        return 2;
    }
    g_option_context_free(context);

    if (!command || !command[0]) {
        usage(stderr);
        g_strfreev(command);
        g_free(socket_override);
        return 2;
    }

    char *path = fly_socket_path(socket_override);
    int fd = connect_socket(path);
    g_free(path);
    if (fd < 0) {
        g_strfreev(command);
        g_free(socket_override);
        return 1;
    }

    const char *verb = command[0];
    struct json_object *request = NULL;
    int status = 0;

    if (g_strcmp0(verb, "status") == 0 || g_strcmp0(verb, "state") == 0) {
        request = new_request("get");
        json_object_object_add(request, "target", json_object_new_string("state"));
    } else if (g_strcmp0(verb, "ping") == 0) {
        request = new_request("ping");
    } else if (g_strcmp0(verb, "get") == 0) {
        request = new_request("get");
        if (command[1])
            json_object_object_add(request, "target",
                                   json_object_new_string(command[1]));
    } else if (g_strcmp0(verb, "watch") == 0) {
        request = new_request("subscribe");
        struct json_object *events = json_object_new_array();
        if (command[1]) {
            for (int i = 1; command[i]; i++)
                json_object_array_add(events, json_object_new_string(command[i]));
        } else {
            const char *all[] = { "monitor", "power", "net", "audio", "sway",
                                  "mind", NULL };
            for (int i = 0; all[i]; i++)
                json_object_array_add(events, json_object_new_string(all[i]));
        }
        json_object_object_add(request, "events", events);
    } else if (g_strcmp0(verb, "sway") == 0) {
        if (!command[1]) {
            usage(stderr);
            status = 2;
            goto done;
        }
        request = new_request("sway");
        json_object_object_add(request, "action",
                               json_object_new_string(command[1]));
        if (g_strcmp0(command[1], "workspace") == 0) {
            if (!command[2]) {
                usage(stderr);
                status = 2;
                goto done;
            }
            json_object_object_add(request, "arg", parse_arg(command[2]));
        }
    } else if (g_strcmp0(verb, "audio") == 0) {
        if (!command[1]) {
            usage(stderr);
            status = 2;
            goto done;
        }
        request = new_request("audio");
        const char *action = command[1];
        if (g_strcmp0(action, "mute") == 0 || g_strcmp0(action, "toggle") == 0)
            action = "toggle-mute";
        else if (g_strcmp0(action, "up") == 0)
            action = "volume-up";
        else if (g_strcmp0(action, "down") == 0)
            action = "volume-down";
        else if (g_strcmp0(action, "volume") == 0)
            action = "set-volume";
        json_object_object_add(request, "action", json_object_new_string(action));
        if (g_strcmp0(command[1], "volume") == 0) {
            if (!command[2]) {
                usage(stderr);
                status = 2;
                goto done;
            }
            json_object_object_add(request, "arg", parse_arg(command[2]));
        }
    } else if (g_strcmp0(verb, "mind") == 0) {
        request = new_request("mind");
        const char *action = command[1] ? command[1] : "status";
        if (g_strcmp0(action, "on") == 0)
            action = "enable";
        else if (g_strcmp0(action, "off") == 0)
            action = "disable";
        json_object_object_add(request, "action", json_object_new_string(action));
    } else if (g_strcmp0(verb, "power") == 0) {
        if (!command[1] || !command[2] || g_strcmp0(command[1], "profile") != 0) {
            usage(stderr);
            status = 2;
            goto done;
        }
        request = new_request("power");
        json_object_object_add(request, "action",
                               json_object_new_string("set-profile"));
        json_object_object_add(request, "arg",
                               json_object_new_string(command[2]));
    } else {
        usage(stderr);
        status = 2;
        goto done;
    }

    if (send_request(fd, request) < 0) {
        fprintf(stderr, "flyctl: falha ao enviar comando\n");
        status = 1;
        goto done;
    }

    if (g_strcmp0(verb, "watch") == 0) {
        FILE *stream = fdopen(fd, "r");
        if (!stream) {
            fprintf(stderr, "flyctl: fdopen: %s\n", g_strerror(errno));
            status = 1;
            goto done;
        }
        char *line = NULL;
        size_t capacity = 0;
        while (getline(&line, &capacity, stream) >= 0) {
            print_json(line);
            fflush(stdout);
        }
        free(line);
        fclose(stream);
        fd = -1;
    } else {
        status = read_one(fd);
        fd = -1; /* read_one fecha o fd via fdopen */
    }

done:
    if (request)
        json_object_put(request);
    if (fd >= 0)
        close(fd);
    g_strfreev(command);
    g_free(socket_override);
    return status;
}
